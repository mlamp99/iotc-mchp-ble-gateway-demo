/*******************************************************************************
  MikroE Click sensor readers, ported from iotc-zephyr-demos click-telemetry.

  Addresses and conversion math come from the proven Microchip WFI32-IoT
  reference via the Zephyr demo. Every Click is read directly over I2C --
  no external sensor drivers.
*******************************************************************************/
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "FreeRTOS.h"
#include "task.h"
#include "iotc_i2c.h"
#include "click_sensors.h"

#define msleep(ms) vTaskDelay(pdMS_TO_TICKS(ms))

void snapshot_add(SensorSnapshot_T *snap, uint8_t clickId, uint8_t metricId, double value, double scale)
{
    double scaled;

    if (snap->count >= SNAPSHOT_MAX_RECORDS)
    {
        return;
    }
    scaled = value * scale;
    if (scaled > 32767.0)  scaled = 32767.0;
    if (scaled < -32768.0) scaled = -32768.0;
    snap->records[snap->count].clickId = clickId;
    snap->records[snap->count].metricId = metricId;
    snap->records[snap->count].value = (int16_t)scaled;
    snap->count++;
}

typedef bool (*click_read_fn)(uint16_t addr, uint8_t clickId, SensorSnapshot_T *snap);

/* ---------------- Temp&Hum 14 @0x40 (TE HTU31D) --------------------------- */
static bool th14_init;
static bool read_temphum14(uint16_t addr, uint8_t id, SensorSnapshot_T *snap)
{
    uint8_t cmd, r[6] = {0};

    if (!th14_init)
    {
        cmd = 0x1E; /* reset */
        if (iotc_i2c_write(addr, &cmd, 1) != 0) return false;
        msleep(20);
        th14_init = true;
    }
    cmd = 0x40; /* trigger conversion (lowest OSR) */
    if (iotc_i2c_write(addr, &cmd, 1) != 0) return false;
    msleep(10);
    cmd = 0x00; /* READ_T_AND_RH */
    if (iotc_i2c_write_read(addr, &cmd, 1, r, sizeof(r)) != 0) return false;

    double rt = (r[0] << 8) | r[1];
    double rh = (r[3] << 8) | r[4];

    snapshot_add(snap, id, METRIC_TEMPERATURE_C, rt / 65535.0 * 165.0 - 40.0, 100.0);
    snapshot_add(snap, id, METRIC_HUMIDITY_PCT, rh / 65535.0 * 100.0, 100.0);
    return true;
}

/* ---------------- Altitude 2 @0x76 (TE MS5607) ---------------------------- */
static bool alt2_init;
static uint32_t alt2_c[7];
static uint32_t ms5607_adc(uint16_t addr, uint8_t conv)
{
    uint8_t z = 0x00, b[3] = {0};

    (void)iotc_i2c_write(addr, &conv, 1);
    msleep(10);
    if (iotc_i2c_write_read(addr, &z, 1, b, sizeof(b)) != 0) return 0;
    msleep(10);
    return ((uint32_t)b[0] << 16) | ((uint32_t)b[1] << 8) | b[2];
}
static bool ms5607_read_cal(uint16_t addr, uint32_t *c)
{
    uint8_t rst = 0x1E;

    if (iotc_i2c_write(addr, &rst, 1) != 0) return false;
    msleep(10);
    for (int i = 1; i <= 6; i++)
    {
        uint8_t prom = (uint8_t)(0xA0 + i * 2), b[2] = {0};

        if (iotc_i2c_write_read(addr, &prom, 1, b, 2) != 0) return false;
        c[i] = ((uint32_t)b[0] << 8) | b[1];
        msleep(5);
    }
    return true;
}
static void ms5607_publish(const uint32_t *c, uint32_t d1, uint32_t d2, uint8_t id,
                           bool withAltitude, SensorSnapshot_T *snap)
{
    double dT = (double)d2 - (double)c[5] * 256.0;
    double temp = (2000.0 + dT * (double)c[6] / 8388608.0) / 100.0;
    double off = (double)c[2] * 131072.0 + ((double)c[4] * dT) / 64.0;
    double sens = (double)c[1] * 65536.0 + ((double)c[3] * dT) / 128.0;
    double press = ((((double)d1 * sens / 2097152.0) - off) / 32768.0) / 100.0; /* mbar */

    snapshot_add(snap, id, METRIC_PRESSURE_MBAR, press, 10.0);
    snapshot_add(snap, id, METRIC_TEMPERATURE_C, temp, 100.0);
    if (withAltitude)
    {
        double alt = ((pow(1013.25 / press, 0.19022256) - 1.0) * (temp + 273.15)) / 0.0065;

        snapshot_add(snap, id, METRIC_ALTITUDE_M, alt, 10.0);
    }
}
static bool read_altitude2(uint16_t addr, uint8_t id, SensorSnapshot_T *snap)
{
    if (!alt2_init)
    {
        if (!ms5607_read_cal(addr, alt2_c)) return false;
        alt2_init = true;
    }

    uint32_t d1 = ms5607_adc(addr, 0x46); /* pressure */
    uint32_t d2 = ms5607_adc(addr, 0x56); /* temperature */

    if (d1 == 0 || d2 == 0) return false;
    ms5607_publish(alt2_c, d1, d2, id, true, snap);
    return true;
}

/* ---------------- Altitude 4 @0x27 --------------------------------------- */
static bool read_altitude4(uint16_t addr, uint8_t id, SensorSnapshot_T *snap)
{
    uint8_t cmd = 0xAC, r[5] = {0};

    if (iotc_i2c_write(addr, &cmd, 1) != 0) return false;
    msleep(20);
    if (iotc_i2c_read(addr, r, sizeof(r)) != 0) return false;

    double rp = (r[1] << 8) | r[2];
    double rt = (r[3] << 8) | r[4];
    double press = rp / 65.535 + 260.0; /* hPa */
    double temp = rt / 524.28 - 40.0;
    double alt = ((pow(1013.25 / press, 0.19022256) - 1.0) * (temp + 273.15)) / 0.0065;

    snapshot_add(snap, id, METRIC_PRESSURE_HPA, press, 10.0);
    snapshot_add(snap, id, METRIC_TEMPERATURE_C, temp, 100.0);
    snapshot_add(snap, id, METRIC_ALTITUDE_M, alt, 10.0);
    return true;
}

/* ---------------- Ultra-Low Press @0x6C ---------------------------------- */
static bool read_ultralowpress(uint16_t addr, uint8_t id, SensorSnapshot_T *snap)
{
    uint8_t clr[3] = {0x36, 0xFF, 0xFF};
    uint8_t reg, w[2] = {0};

    if (iotc_i2c_write(addr, clr, sizeof(clr)) != 0) return false;
    msleep(10);
    for (int i = 0; i < 20; i++)
    {
        uint8_t sreg = 0x36, st[2] = {0};

        if (iotc_i2c_write_read(addr, &sreg, 1, st, 2) == 0)
        {
            uint16_t status = (uint16_t)((st[0] << 8) | st[1]);

            if (((status & 0x0010U) != 0U) && ((status & 0x0008U) != 0U)) break;
        }
        msleep(5);
    }
    reg = 0x2E;
    if (iotc_i2c_write_read(addr, &reg, 1, w, 2) != 0) return false;
    int16_t traw = (int16_t)((w[0] << 8) | w[1]);

    reg = 0x30;
    (void)iotc_i2c_write_read(addr, &reg, 1, w, 2);
    int16_t praw = (int16_t)((w[0] << 8) | w[1]);

    snapshot_add(snap, id, METRIC_PRESSURE_PA,
                 -20.0 + (((double)praw + 26215.0) / 52429.0) * 520.0, 10.0);
    snapshot_add(snap, id, METRIC_TEMPERATURE_C, ((double)traw - (-16881.0)) / 397.2, 100.0);
    return true;
}

/* ---------------- VAV Press @0x5C ---------------------------------------- */
static bool vav_init;
static bool read_vavpress(uint16_t addr, uint8_t id, SensorSnapshot_T *snap)
{
    uint8_t r[4] = {0};

    if (!vav_init)
    {
        uint8_t cmd = 0x11; /* reset firmware */

        if (iotc_i2c_write(addr, &cmd, 1) != 0) return false;
        msleep(10);
        cmd = 0x20; /* start pressure conversion */
        (void)iotc_i2c_write(addr, &cmd, 1);
        msleep(10);
        vav_init = true;
    }
    if (iotc_i2c_read(addr, r, sizeof(r)) != 0) return false;

    int16_t praw = (int16_t)((r[1] << 8) | r[0]);
    int16_t traw = (int16_t)((r[3] << 8) | r[2]);

    snapshot_add(snap, id, METRIC_PRESSURE_PA, (double)praw / 1200.0, 10.0);
    snapshot_add(snap, id, METRIC_TEMPERATURE_C, ((double)traw - 105.0) / 72.0 + 23.1, 100.0);
    return true;
}

/* ---------------- Air quality 7 @0x70 (Amphenol MiCS-VZ-89TE) ------------- */
static bool read_airquality7(uint16_t addr, uint8_t id, SensorSnapshot_T *snap)
{
    uint8_t cmd[6] = {0x0C, 0x00, 0x00, 0x00, 0x00, 0xF3};
    uint8_t r[7] = {0};

    if (iotc_i2c_write(addr, cmd, sizeof(cmd)) != 0) return false;
    msleep(100);
    if (iotc_i2c_read(addr, r, sizeof(r)) != 0) return false;

    snapshot_add(snap, id, METRIC_CO2EQ_PPM, (r[0] - 13) * (1600.0 / 229.0) + 400.0, 1.0);
    snapshot_add(snap, id, METRIC_TVOC_PPB, (r[1] - 13) * (1000.0 / 229.0), 1.0);
    return true;
}

/* ---------------- T6713 CO2 @0x15 ---------------------------------------- */
static bool read_t6713(uint16_t addr, uint8_t id, SensorSnapshot_T *snap)
{
    uint8_t cmd[5] = {0x04, 0x13, 0x8B, 0x00, 0x01};
    uint8_t r[4] = {0};

    if (iotc_i2c_write(addr, cmd, sizeof(cmd)) != 0) return false;
    msleep(100);
    if (iotc_i2c_read(addr, r, sizeof(r)) != 0) return false;

    snapshot_add(snap, id, METRIC_CO2_PPM, (double)((r[2] << 8) | r[3]), 1.0);
    return true;
}

/* ---------------- T9602 Temp/Hum @0x28 ----------------------------------- */
static bool read_t9602(uint16_t addr, uint8_t id, SensorSnapshot_T *snap)
{
    uint8_t r[4] = {0};

    if (iotc_i2c_read(addr, r, sizeof(r)) != 0) return false;

    double rh = ((r[0] & 63) * 256 + r[1]) / 16384.0 * 100.0;
    double t = (r[2] * 64 + (r[3] >> 2)) / 16384.0 * 165.0 - 40.0;

    snapshot_add(snap, id, METRIC_HUMIDITY_PCT, rh, 100.0);
    snapshot_add(snap, id, METRIC_TEMPERATURE_C, t, 100.0);
    return true;
}

/* ---------------- PHT @0x40(RH) + 0x76(P&T) (TE MS8607) ------------------- */
static bool pht_init;
static uint32_t pht_c[7];
static bool read_pht(uint16_t addr, uint8_t id, SensorSnapshot_T *snap)
{
    (void)addr;
    const uint16_t pt = 0x76, rha = 0x40;

    if (!pht_init)
    {
        if (!ms5607_read_cal(pt, pht_c)) return false;
        pht_init = true;
    }

    uint32_t d1 = ms5607_adc(pt, 0x46);
    uint32_t d2 = ms5607_adc(pt, 0x56);

    if ((d1 != 0U) && (d2 != 0U))
    {
        ms5607_publish(pht_c, d1, d2, id, false, snap);
    }

    uint8_t rcmd = 0xE5, rb[2] = {0}; /* measure RH, hold */

    if (iotc_i2c_write_read(rha, &rcmd, 1, rb, 2) == 0)
    {
        double raw = (rb[0] << 8) | rb[1];

        snapshot_add(snap, id, METRIC_HUMIDITY_PCT, (raw * 12500.0 / 65536.0 - 600.0) / 100.0, 100.0);
    }
    return true;
}

/* --- Registry ------------------------------------------------------------- */
typedef struct
{
    const char *name;
    uint16_t addr;      /* primary I2C probe address */
    click_read_fn read;
    bool enabled;       /* included in auto-detect */
    bool present;
} Click_T;

static Click_T s_clicks[CLICK_COUNT] = {
    { "Temp&Hum 14",     0x40, read_temphum14,     true,  false },
    { "Altitude 2",      0x76, read_altitude2,     true,  false },
    { "Altitude 4",      0x27, read_altitude4,     true,  false },
    { "Ultra-Low Press", 0x6C, read_ultralowpress, true,  false },
    { "VAV Press",       0x5C, read_vavpress,      true,  false },
    { "Air quality 7",   0x70, read_airquality7,   true,  false },
    { "T6713 CO2",       0x15, read_t6713,         true,  false },
    { "T9602",           0x28, read_t9602,         true,  false },
    /* PHT clashes with Temp&Hum 14 (0x40) and Altitude 2 (0x76); disabled in auto-detect */
    { "PHT",             0x40, read_pht,           false, false },
};

extern volatile int iotc_i2c_last_status;
extern void uart_write_line(const char* msg);

uint16_t click_detect_all(void)
{
    char dbg[48];

    for (size_t i = 0; i < CLICK_COUNT; i++)
    {
        if (!s_clicks[i].enabled)
        {
            s_clicks[i].present = false;
            continue;
        }
        iotc_i2c_last_status = 0;
        s_clicks[i].present = iotc_i2c_probe(s_clicks[i].addr);
        snprintf(dbg, sizeof(dbg), "  probe 0x%02X -> %s (status %d)",
                 s_clicks[i].addr, s_clicks[i].present ? "ACK" : "fail", iotc_i2c_last_status);
        uart_write_line(dbg);
    }
    return click_presence_bitmap();
}

void click_read_all(SensorSnapshot_T *snap)
{
    for (size_t i = 0; i < CLICK_COUNT; i++)
    {
        if (s_clicks[i].present)
        {
            (void)s_clicks[i].read(s_clicks[i].addr, (uint8_t)i, snap);
        }
    }
}

const char *click_name(uint8_t clickId)
{
    return (clickId < CLICK_COUNT) ? s_clicks[clickId].name : "?";
}

bool click_is_present(uint8_t clickId)
{
    return (clickId < CLICK_COUNT) ? s_clicks[clickId].present : false;
}

uint16_t click_presence_bitmap(void)
{
    uint16_t bm = 0;

    for (size_t i = 0; i < CLICK_COUNT; i++)
    {
        if (s_clicks[i].present)
        {
            bm |= (uint16_t)(1U << i);
        }
    }
    return bm;
}
