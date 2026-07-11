/*******************************************************************************
  Sensor task header: periodic Click + onboard sensor sampling.

  File Name:
    app_sensor.h
*******************************************************************************/
#ifndef APP_SENSOR_H
#define APP_SENSOR_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Create the FreeRTOS sensor task (call once at init). */
void APP_SensorTaskCreate(void);

/* Reporting interval control (seconds, clamped 1-3600). */
void APP_SensorSetInterval(uint16_t seconds);
uint16_t APP_SensorGetInterval(void);

/* LED state tracked for telemetry (bit0=R, bit1=G, bit2=B). */
void APP_SetLeds(uint8_t r, uint8_t g, uint8_t b);
uint8_t APP_GetLedState(void);

/* Onboard MCP9700A temperature (deg C); NAN-free: returns scaled ok flag. */
bool APP_ReadBoardTempC(double *tempC);

#ifdef __cplusplus
}
#endif

#endif /* APP_SENSOR_H */
