/*******************************************************************************
  BLE Sensor Service Source File

  File Name:
    ble_sens_svc.c

  Summary:
    Custom GATT sensor service (see ble_sens_svc.h). Layout follows the
    MCC-generated custom-service pattern, extended with this project's first
    CCCD so the sensor data characteristic supports notifications.
*******************************************************************************/
#include <stddef.h>
#include <string.h>
#include "gatt.h"
#include "ble_util/byte_stream.h"
#include "ble_cms/ble_sens_svc.h"

/* Little Endian UUIDs. */
#define UUID_SENS_PRIMARY_SVC_LE    0x01, 0xCE
#define UUID_SENS_CHAR_DATA_LE      0x02, 0xCE
#define UUID_SENS_CHAR_LED_LE       0x03, 0xCE
#define UUID_SENS_CHAR_CFG_LE       0x04, 0xCE

/* Primary Service Declaration */
static const uint8_t s_sensSvcUuid[] = {UUID_SENS_PRIMARY_SVC_LE};
static const uint16_t s_sensSvcUuidLen = sizeof(s_sensSvcUuid);

/* Sensor Data Characteristic Declaration */
static const uint8_t s_sensCharData[] = {ATT_PROP_READ | ATT_PROP_NOTIFY, UINT16_TO_BYTES(SENS_HDL_CHARVAL_DATA), UUID_SENS_CHAR_DATA_LE};
static const uint16_t s_sensCharDataLen = sizeof(s_sensCharData);

/* Sensor Data Characteristic Value (latest TLV chunk, readable) */
static const uint8_t s_sensUuidCharData[] = {UUID_SENS_CHAR_DATA_LE};
static uint8_t s_sensCharDataVal[20] = {0};
static uint16_t s_sensCharDataValLen = 0;

/* Sensor Data CCCD */
static uint8_t s_sensCccdData[2] = {0, 0};
static uint16_t s_sensCccdDataLen = sizeof(s_sensCccdData);

/* LED Characteristic Declaration */
static const uint8_t s_sensCharLed[] = {ATT_PROP_WRITE_REQ | ATT_PROP_WRITE_CMD, UINT16_TO_BYTES(SENS_HDL_CHARVAL_LED), UUID_SENS_CHAR_LED_LE};
static const uint16_t s_sensCharLedLen = sizeof(s_sensCharLed);

/* LED Characteristic Value: r,g,b (nonzero = on) */
static const uint8_t s_sensUuidCharLed[] = {UUID_SENS_CHAR_LED_LE};
static uint8_t s_sensCharLedVal[3] = {0};
static uint16_t s_sensCharLedValLen = sizeof(s_sensCharLedVal);

/* Config Characteristic Declaration */
static const uint8_t s_sensCharCfg[] = {ATT_PROP_READ | ATT_PROP_WRITE_REQ | ATT_PROP_WRITE_CMD, UINT16_TO_BYTES(SENS_HDL_CHARVAL_CFG), UUID_SENS_CHAR_CFG_LE};
static const uint16_t s_sensCharCfgLen = sizeof(s_sensCharCfg);

/* Config Characteristic Value: u16 LE reporting interval in seconds */
static const uint8_t s_sensUuidCharCfg[] = {UUID_SENS_CHAR_CFG_LE};
static uint8_t s_sensCharCfgVal[2] = {5, 0};
static uint16_t s_sensCharCfgValLen = sizeof(s_sensCharCfgVal);

/* Attribute list */
static GATTS_Attribute_T s_sensList[] = {
    /* Service Declaration */
    {
        (uint8_t *) g_gattUuidPrimSvc,
        (uint8_t *) s_sensSvcUuid,
        (uint16_t *) & s_sensSvcUuidLen,
        sizeof (s_sensSvcUuid),
        0,
        PERMISSION_READ
    },
    /* Sensor Data Characteristic Declaration */
    {
        (uint8_t *) g_gattUuidChar,
        (uint8_t *) s_sensCharData,
        (uint16_t *) & s_sensCharDataLen,
        sizeof (s_sensCharData),
        0,
        PERMISSION_READ
    },
    /* Sensor Data Characteristic Value */
    {
        (uint8_t *) s_sensUuidCharData,
        (uint8_t *) s_sensCharDataVal,
        (uint16_t *) & s_sensCharDataValLen,
        sizeof(s_sensCharDataVal),
        SETTING_VARIABLE_LEN,
        PERMISSION_READ
    },
    /* Sensor Data CCCD */
    {
        (uint8_t *) g_descUuidCcc,
        (uint8_t *) s_sensCccdData,
        (uint16_t *) & s_sensCccdDataLen,
        sizeof(s_sensCccdData),
        SETTING_CCCD,
        PERMISSION_READ | PERMISSION_WRITE
    },
    /* LED Characteristic Declaration */
    {
        (uint8_t *) g_gattUuidChar,
        (uint8_t *) s_sensCharLed,
        (uint16_t *) & s_sensCharLedLen,
        sizeof (s_sensCharLed),
        0,
        PERMISSION_READ
    },
    /* LED Characteristic Value */
    {
        (uint8_t *) s_sensUuidCharLed,
        (uint8_t *) s_sensCharLedVal,
        (uint16_t *) & s_sensCharLedValLen,
        sizeof(s_sensCharLedVal),
        SETTING_VARIABLE_LEN,
        PERMISSION_WRITE
    },
    /* Config Characteristic Declaration */
    {
        (uint8_t *) g_gattUuidChar,
        (uint8_t *) s_sensCharCfg,
        (uint16_t *) & s_sensCharCfgLen,
        sizeof (s_sensCharCfg),
        0,
        PERMISSION_READ
    },
    /* Config Characteristic Value */
    {
        (uint8_t *) s_sensUuidCharCfg,
        (uint8_t *) s_sensCharCfgVal,
        (uint16_t *) & s_sensCharCfgValLen,
        sizeof(s_sensCharCfgVal),
        SETTING_VARIABLE_LEN,
        PERMISSION_READ | PERMISSION_WRITE
    },
};

/* CCCD settings: notifications only (bit 0). */
static const GATTS_CccdSetting_T s_sensCccdSetting[] = {
    {SENS_HDL_CCCD_DATA, 0x0001U},
};

/* Sensor Service structure */
static GATTS_Service_T s_sensSvc =
{
    NULL,
    (GATTS_Attribute_T *) s_sensList,
    (GATTS_CccdSetting_T const *) s_sensCccdSetting,
    SENS_START_HDL,
    SENS_END_HDL,
    1
};

uint16_t BLE_SENS_Add(void)
{
    return GATTS_AddService(&s_sensSvc, (SENS_END_HDL - SENS_START_HDL + 1));
}

void BLE_SENS_SetDataValue(const uint8_t *data, uint16_t len)
{
    if (len > sizeof(s_sensCharDataVal))
    {
        len = sizeof(s_sensCharDataVal);
    }
    (void)memcpy(s_sensCharDataVal, data, len);
    s_sensCharDataValLen = len;
}

void BLE_SENS_SetCfgValue(uint16_t intervalSec)
{
    s_sensCharCfgVal[0] = (uint8_t)(intervalSec & 0xFFU);
    s_sensCharCfgVal[1] = (uint8_t)(intervalSec >> 8);
    s_sensCharCfgValLen = 2;
}
