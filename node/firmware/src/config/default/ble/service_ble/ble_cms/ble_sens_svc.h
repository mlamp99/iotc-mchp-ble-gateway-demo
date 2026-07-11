/*******************************************************************************
  BLE Sensor Service Header File

  File Name:
    ble_sens_svc.h

  Summary:
    Custom GATT sensor service for the generic BLE node:
      0xCE01 primary service
      0xCE02 sensor data   (READ | NOTIFY, + CCCD) - chunked TLV snapshots
      0xCE03 LED control   (WRITE_REQ | WRITE_CMD) - 3 bytes r,g,b
      0xCE04 config        (READ | WRITE_REQ | WRITE_CMD) - u16 LE interval sec
*******************************************************************************/
#ifndef BLE_SENS_SVC_H
#define BLE_SENS_SVC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SENS_START_HDL      (0x8000U)

typedef enum BLE_SENS_AttributeHandle_T
{
    SENS_HDL_SVC = SENS_START_HDL,      /* Service declaration */
    SENS_HDL_CHAR_DATA,                 /* Sensor data characteristic declaration */
    SENS_HDL_CHARVAL_DATA,              /* Sensor data value */
    SENS_HDL_CCCD_DATA,                 /* Sensor data CCCD */
    SENS_HDL_CHAR_LED,                  /* LED characteristic declaration */
    SENS_HDL_CHARVAL_LED,               /* LED value */
    SENS_HDL_CHAR_CFG,                  /* Config characteristic declaration */
    SENS_HDL_CHARVAL_CFG,               /* Config value */
} BLE_SENS_AttributeHandle_T;

#define SENS_END_HDL        (SENS_HDL_CHARVAL_CFG)

uint16_t BLE_SENS_Add(void);

/* Update the readable copies of the char values (for GATT reads). */
void BLE_SENS_SetDataValue(const uint8_t *data, uint16_t len);
void BLE_SENS_SetCfgValue(uint16_t intervalSec);

#ifdef __cplusplus
}
#endif

#endif /* BLE_SENS_SVC_H */
