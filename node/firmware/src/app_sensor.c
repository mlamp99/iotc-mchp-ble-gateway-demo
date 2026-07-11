/*******************************************************************************
  Sensor task: probes Clicks at boot, then samples all present Clicks plus the
  onboard MCP9700A every reporting interval and posts the snapshot to the main
  app queue (APP_MSG_SENSOR_SNAPSHOT). Keeps slow I2C work off the BLE path.

  File Name:
    app_sensor.c
*******************************************************************************/
#include <string.h>
#include "definitions.h"
#include "FreeRTOS.h"
#include "task.h"
#include "app.h"
#include "app_sensor.h"
#include "clicks/iotc_i2c.h"
#include "clicks/click_sensors.h"

static volatile uint16_t s_intervalSec = 5;
static volatile uint8_t s_ledState = 0;

extern void uart_write_line(const char* msg);

void APP_SensorSetInterval(uint16_t seconds)
{
    if (seconds < 1U)    seconds = 1U;
    if (seconds > 3600U) seconds = 3600U;
    s_intervalSec = seconds;
}

uint16_t APP_SensorGetInterval(void)
{
    return s_intervalSec;
}

void APP_SetLeds(uint8_t r, uint8_t g, uint8_t b)
{
    if (r != 0U) { USER_LedR_Set(); } else { USER_LedR_Clear(); }
    if (g != 0U) { USER_LedG_Set(); } else { USER_LedG_Clear(); }
    if (b != 0U) { USER_LedB_Set(); } else { USER_LedB_Clear(); }
    s_ledState = (uint8_t)(((r != 0U) ? 1U : 0U) |
                           ((g != 0U) ? 2U : 0U) |
                           ((b != 0U) ? 4U : 0U));
}

uint8_t APP_GetLedState(void)
{
    return s_ledState;
}

bool APP_ReadBoardTempC(double *tempC)
{
    uint32_t timeout = 100000U;

    ADCHS_GlobalEdgeConversionStart();
    while (!ADCHS_ChannelResultIsReady(ADCHS_CH2))
    {
        if (--timeout == 0U)
        {
            return false;
        }
    }

    uint16_t raw = ADCHS_ChannelResultGet(ADCHS_CH2);
    double mv = ((double)raw * 3300.0) / 4096.0;

    *tempC = (mv - 500.0) / 10.0;
    return true;
}

static void APP_SensorTask(void *pv)
{
    (void)pv;
    char line[64];

    /* Let power rails / clicks settle, then probe the bus. */
    vTaskDelay(pdMS_TO_TICKS(500));
    uint16_t bm = click_detect_all();

    for (uint8_t i = 0; i < CLICK_COUNT; i++)
    {
        snprintf(line, sizeof(line), "Click %u %-16s : %s", i, click_name(i),
                 click_is_present(i) ? "RECOGNIZED" : "absent");
        uart_write_line(line);
    }
    snprintf(line, sizeof(line), "Click presence bitmap: 0x%04X", bm);
    uart_write_line(line);

    for (;;)
    {
        APP_Msg_T appMsg;
        SensorSnapshot_T *snap = (SensorSnapshot_T *)appMsg.msgData;

        snap->count = 0;

        /* Onboard sensors first (click_id 0x0F). */
        double tempC;

        if (APP_ReadBoardTempC(&tempC))
        {
            snapshot_add(snap, CLICK_ID_BOARD, METRIC_TEMPERATURE_C, tempC, 100.0);
        }
        snapshot_add(snap, CLICK_ID_BOARD, METRIC_LED_STATE, (double)s_ledState, 1.0);

        /* All detected Clicks. */
        click_read_all(snap);

        appMsg.msgId = APP_MSG_SENSOR_SNAPSHOT;
        (void)OSAL_QUEUE_Send(&appData.appQueue, &appMsg, 0);

        vTaskDelay(pdMS_TO_TICKS((uint32_t)s_intervalSec * 1000U));
    }
}

void APP_SensorTaskCreate(void)
{
    (void)xTaskCreate(APP_SensorTask, "SENS", 1024, NULL, 1, NULL);
}
