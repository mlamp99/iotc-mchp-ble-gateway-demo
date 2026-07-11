/*******************************************************************************
  MikroE Click sensor registry for the mikroBUS I2C bus.

  Ported from the Avnet iotc-zephyr-demos click-telemetry demo (MIT).
  Clicks are auto-detected at boot by an I2C address probe; each present
  Click is read every reporting cycle into a snapshot of scaled int16 records
  that map 1:1 onto the BLE TLV notification format.

  click_id (registry index; 0x0F = onboard sensors):
    0 temp_hum_14, 1 altitude_2, 2 altitude_4, 3 ultra_low_press,
    4 vav_press, 5 air_quality_7, 6 t6713, 7 t9602, 8 pht, 15 board

  metric_id and scale (value = int16 / scale):
    0 temperature_c x100, 1 humidity_pct x100, 2 pressure_mbar x10,
    3 pressure_pa x10, 4 pressure_hpa x10, 5 altitude_m x10,
    6 co2eq_ppm x1, 7 tvoc_ppb x1, 8 co2_ppm x1, 9 led_state x1
*******************************************************************************/
#ifndef CLICK_SENSORS_H
#define CLICK_SENSORS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CLICK_ID_BOARD          0x0FU
#define CLICK_COUNT             9U

#define METRIC_TEMPERATURE_C    0U
#define METRIC_HUMIDITY_PCT     1U
#define METRIC_PRESSURE_MBAR    2U
#define METRIC_PRESSURE_PA      3U
#define METRIC_PRESSURE_HPA     4U
#define METRIC_ALTITUDE_M       5U
#define METRIC_CO2EQ_PPM        6U
#define METRIC_TVOC_PPB         7U
#define METRIC_CO2_PPM          8U
#define METRIC_LED_STATE        9U

typedef struct
{
    uint8_t clickId;
    uint8_t metricId;
    int16_t value;      /* scaled per metric table above */
} SensorRecord_T;

#define SNAPSHOT_MAX_RECORDS    32U

typedef struct
{
    SensorRecord_T records[SNAPSHOT_MAX_RECORDS];
    uint8_t count;
} SensorSnapshot_T;

/* Probe all registry entries; returns bitmap of detected clicks (bit N = click_id N). */
uint16_t click_detect_all(void);

/* Read every detected click into snap (does not clear snap first). */
void click_read_all(SensorSnapshot_T *snap);

/* Registry introspection for the CLI. */
const char *click_name(uint8_t clickId);
bool click_is_present(uint8_t clickId);
uint16_t click_presence_bitmap(void);

/* Helper for building snapshots (bounds-checked append). */
void snapshot_add(SensorSnapshot_T *snap, uint8_t clickId, uint8_t metricId, double value, double scale);

#ifdef __cplusplus
}
#endif

#endif /* CLICK_SENSORS_H */
