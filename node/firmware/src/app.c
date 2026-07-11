/*******************************************************************************
  Generic BLE sensor node - main application.

  Based on the Microchip MPLAB Harmony application template (thruster demo).
  Provides:
    - UART CLI on SERCOM0 (provisioning + diagnostics)
    - Periodic sensor snapshots (Click sensors + onboard MCP9700A) delivered
      as chunked TLV notifications over the custom GATT sensor service
    - PDS-persisted node serial and reporting interval
 *******************************************************************************/

#include <string.h>
#include "app.h"
#include "definitions.h"
#include "app_ble.h"
#include "app_sensor.h"
#include "clicks/click_sensors.h"
#include "config/default/ble/service_ble/ble_cms/ble_sens_svc.h"
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

APP_DATA appData;

#define INVALID_ADDRESS 255
#define DEFAULT_INTERVAL_SEC 5

APP_PdsData_T s_appPdsData = {INVALID_ADDRESS, 0, DEFAULT_INTERVAL_SEC};

PDS_DECLARE_FILE(PDS_APP_ITEM_ID_1, sizeof(s_appPdsData), &s_appPdsData, FILE_INTEGRITY_CONTROL_MARK);

void APP_Initialize ( void )
{
    appData.state = APP_STATE_INIT;
    appData.appQueue = xQueueCreate( 64, sizeof(APP_Msg_T) );
}

#define MAX_CMD_LEN 100

void uart_write(void* msg, size_t len)
{
    while (SERCOM0_USART_WriteIsBusy())
    {
        __WFI();
    }
    SERCOM0_USART_Write((void *)msg, len);
}

void uart_write_line(const char* msg) {
    uart_write((void*)msg, strlen(msg));
    uart_write((void*)"\r\n", 2);
}

void header()
{
    uart_write((void*)"\r\n\r\n", 4);
    uart_write_line("+========================================+");
    uart_write_line("| Generic BLE sensor node  /IOTCONNECT   |");
    uart_write_line("+========================================+");
    uart_write((void*)"\r\n", 2);
 }
void help()
{
    uart_write_line("<< Command list, not case sensitive>> ");
    uart_write_line("SET ADDRESS=NN    : Set node serial (0-254; 255 decommissions)");
    uart_write_line("GET ADDRESS       : Display node serial");
    uart_write_line("SET INTERVAL=N    : Set reporting interval seconds (1-3600)");
    uart_write_line("GET INTERVAL      : Display reporting interval");
    uart_write_line("GET SENSORS       : Probe results + latest readings");
    uart_write_line("SET LED=R,G,B     : Drive RGB LED (0/1 each)");
    uart_write_line("REBOOT            : Reboot device");
    uart_write_line("---------------------------------------");
    uart_write_line("help              : display help");
}
void prompt()
{
    uart_write((void*)"CMD>", 4);
}

void SystemReset(void)
{
    uint32_t temp;
    CFG_REGS->CFG_SYSKEY = 0x00000000; // Write junk to lock it if it is already unlocked
    CFG_REGS->CFG_SYSKEY = 0xAA996655U;
    CFG_REGS->CFG_SYSKEY = 0x556699AA;
    // Trigger Software Reset
    RCON_REGS->RCON_RSWRST = 0x1;
    // The read will trigger the reset to occur
    temp = RCON_REGS->RCON_RSWRST;
    (void)temp;
    __NOP();
    __NOP();
    __NOP();
    __NOP();
}

void remove_extra_spaces(char *str) {
    char *src = str;
    char *dst = str;

    while (isspace((unsigned char)*src)) src++;

    while (*src != '\0') {
        if (!isspace((unsigned char)*src)) {
            *dst++ = *src++;
        } else {
            *dst++ = ' ';
            src++;
            while (isspace((unsigned char)*src)) src++;
        }
    }

    if (dst > str && isspace((unsigned char)*(dst - 1))) {
        dst--;
    }

    *dst = '\0';
}

/* Latest complete snapshot, kept for GET SENSORS. */
static SensorSnapshot_T s_lastSnapshot;

static const char *metric_name(uint8_t metricId)
{
    switch (metricId)
    {
        case METRIC_TEMPERATURE_C: return "temperature_c(x100)";
        case METRIC_HUMIDITY_PCT:  return "humidity_pct(x100)";
        case METRIC_PRESSURE_MBAR: return "pressure_mbar(x10)";
        case METRIC_PRESSURE_PA:   return "pressure_pa(x10)";
        case METRIC_PRESSURE_HPA:  return "pressure_hpa(x10)";
        case METRIC_ALTITUDE_M:    return "altitude_m(x10)";
        case METRIC_CO2EQ_PPM:     return "co2eq_ppm";
        case METRIC_TVOC_PPB:      return "tvoc_ppb";
        case METRIC_CO2_PPM:       return "co2_ppm";
        case METRIC_LED_STATE:     return "led_state";
        default:                   return "?";
    }
}

static void print_sensors(void)
{
    char line[80];

    for (uint8_t i = 0; i < CLICK_COUNT; i++)
    {
        snprintf(line, sizeof(line), "Click %u %-16s : %s", i, click_name(i),
                 click_is_present(i) ? "RECOGNIZED" : "absent");
        uart_write_line(line);
    }
    snprintf(line, sizeof(line), "Latest snapshot (%u records):", s_lastSnapshot.count);
    uart_write_line(line);
    for (uint8_t i = 0; i < s_lastSnapshot.count; i++)
    {
        SensorRecord_T *r = &s_lastSnapshot.records[i];
        const char *src = (r->clickId == CLICK_ID_BOARD) ? "board" : click_name(r->clickId);

        snprintf(line, sizeof(line), "  %-16s %-20s = %d", src, metric_name(r->metricId), r->value);
        uart_write_line(line);
    }
}

void process_command(const char* input) {
    char cmd[MAX_CMD_LEN];
    strncpy(cmd, input, MAX_CMD_LEN - 1);
    cmd[MAX_CMD_LEN - 1] = '\0';
    remove_extra_spaces(cmd);
    char* token = strtok(cmd, " ");
    if (token && strcmp(token, "SET") == 0) {
        char* param = strtok(NULL, "=");
        char* value_str = strtok(NULL, "");

        if (param && value_str) {
            remove_extra_spaces(param);
            remove_extra_spaces(value_str);
            if (strcmp(param, "ADDRESS") == 0) {
                char *endptr;
                long value = strtol(value_str, &endptr, 10);
                if (endptr != value_str)
                {
                    if (value>=0 && value <256)
                    {
                        s_appPdsData.serial = (uint8_t)value;
                        PDS_Store(PDS_APP_ITEM_ID_1);
                        if (s_appPdsData.serial == INVALID_ADDRESS)
                        {
                            uart_write_line("ADDRESS DECOMISSIONED. REBOOT needed!!");
                        }
                        else
                        {
                            uart_write_line("ADDRESS set, REBOOT needed!!");
                        }
                    }
                    else
                    {
                        uart_write_line("Error: Value not in range 0-255");
                    }
                }
                else
                {
                    uart_write_line("Error: Invalid number format. Use set PARAM=VALUE, where VALUE is decimal number");
                }
            }
            else if (strcmp(param, "INTERVAL") == 0) {
                int value = atoi(value_str);
                if (value >= 1 && value <= 3600)
                {
                    APP_SensorSetInterval((uint16_t)value);
                    BLE_SENS_SetCfgValue((uint16_t)value);
                    s_appPdsData.intervalSec = (uint16_t)value;
                    PDS_Store(PDS_APP_ITEM_ID_1);
                    uart_write_line("INTERVAL set");
                }
                else
                {
                    uart_write_line("Error: Value not in range 1-3600");
                }
            }
            else if (strcmp(param, "LED") == 0) {
                int r = 0, g = 0, b = 0;
                if (sscanf(value_str, "%d,%d,%d", &r, &g, &b) == 3)
                {
                    APP_SetLeds((uint8_t)r, (uint8_t)g, (uint8_t)b);
                    uart_write_line("LED set");
                }
                else
                {
                    uart_write_line("Error: Use SET LED=R,G,B");
                }
            }
            else {
                uart_write_line("Error: Unknown parameter");
            }
        } else {
            uart_write_line("Error: Invalid syntax. Use set PARAM=VALUE");
        }
    }
    else if (token && strcmp(token, "GET") == 0) {
        char* param = strtok(NULL, " ");
        if (param == NULL || strcmp(param, "ADDRESS") == 0)
        {
            char serial[30];
            sprintf(serial,"ADDRESS=%d\r\n", s_appPdsData.serial);
            uart_write_line(serial);
        }
        else if (strcmp(param, "INTERVAL") == 0)
        {
            char line[30];
            sprintf(line,"INTERVAL=%u", APP_SensorGetInterval());
            uart_write_line(line);
        }
        else if (strcmp(param, "SENSORS") == 0)
        {
            print_sensors();
        }
        else
        {
            uart_write_line("Error: Unknown GET parameter");
        }
    }
    else if (token && strcmp(token, "REBOOT") == 0) {
        SystemReset();
    }
    else if (token && strcmp(token, "HELP") == 0) {
        help();
    }
    else {
        uart_write_line("Error: Unknown command");
    }
}

uint8_t lineBuffer[64] = {0};
uint8_t bufferIndex = 0;
uint8_t character;
void ReadByteCallback(uintptr_t context )
{
    APP_Msg_T   appMsg;
    APP_Msg_T   *p_appMsg;

    appMsg.msgId=APP_MSG_UART_CHAR;
    appMsg.msgData[0] = character;
    p_appMsg = &appMsg;
    OSAL_QUEUE_SendISR(&appData.appQueue, p_appMsg);
}

bool led_on = false;
uint32_t last_blink_time = 0;
extern volatile bool remoteConnected;

void update_led() {
    uint32_t interval = 0;
    static uint32_t now_ms = 0;
    now_ms+=10;
    if (s_appPdsData.serial != INVALID_ADDRESS)
    {
        if (remoteConnected)
        {
            interval = 500;
        }
        else
        {
            interval = led_on ? 10 : 90;
        }

        if (now_ms - last_blink_time >= interval) {
            led_on = !led_on;
            if (led_on) GPIO_RB7_Clear(); else GPIO_RB7_Set();
            last_blink_time = now_ms;
        }
    }
}

void timer0Handler(TC_TIMER_STATUS status, uintptr_t context)
{
    update_led();
}

/* ---- Sensor snapshot -> chunked TLV notifications ------------------------ *
 * Chunk: byte0 seq, byte1 flags (bit0 = last, bit1 = first), then up to 4
 * records of (click_id u8, metric_id u8, int16 LE). 18 bytes max fits the
 * default ATT MTU of 23.                                                      */
#define TLV_RECORDS_PER_CHUNK 4U

static uint8_t s_tlvSeq = 0;

static void send_snapshot_notifications(const SensorSnapshot_T *snap)
{
    uint8_t total = snap->count;
    uint8_t sent = 0;
    bool first = true;

    if (total == 0U)
    {
        return;
    }

    while (sent < total)
    {
        GATTS_HandleValueParams_T hv;
        uint8_t n = (uint8_t)((total - sent) > TLV_RECORDS_PER_CHUNK ? TLV_RECORDS_PER_CHUNK : (total - sent));
        uint8_t flags = 0;
        uint8_t buf[2U + (TLV_RECORDS_PER_CHUNK * 4U)];
        uint8_t idx = 2;

        if (first) { flags |= 0x02U; }
        if ((sent + n) >= total) { flags |= 0x01U; }

        buf[0] = s_tlvSeq++;
        buf[1] = flags;
        for (uint8_t i = 0; i < n; i++)
        {
            const SensorRecord_T *r = &snap->records[sent + i];

            buf[idx++] = r->clickId;
            buf[idx++] = r->metricId;
            buf[idx++] = (uint8_t)(((uint16_t)r->value) & 0xFFU);
            buf[idx++] = (uint8_t)(((uint16_t)r->value) >> 8);
        }

        /* Keep the latest chunk readable via GATT read as well. */
        BLE_SENS_SetDataValue(buf, idx);

        if (APP_BleIsNotifyEnabled())
        {
            (void)memset(&hv, 0, sizeof(hv));
            hv.charHandle = SENS_HDL_CHARVAL_DATA;
            hv.charLength = idx;
            (void)memcpy(hv.charValue, buf, idx);
            hv.sendType = ATT_HANDLE_VALUE_NTF;
            (void)GATTS_SendHandleValue(APP_BleGetConnHandle(), &hv);
        }

        sent = (uint8_t)(sent + n);
        first = false;
    }
}

void APP_Tasks ( void )
{
    APP_Msg_T    appMsg;
    APP_Msg_T   *p_appMsg;
    p_appMsg = &appMsg;

    switch ( appData.state )
    {
        case APP_STATE_INIT:
        {
            bool appInitialized = true;
            if (appInitialized)
            {

                appData.state = APP_STATE_SERVICE_TASKS;
            }
            if (PDS_IsAbleToRestore(PDS_APP_ITEM_ID_1) == true)
            {
                if (PDS_Restore(PDS_APP_ITEM_ID_1) == false)
                {
                }
            }
            if ((s_appPdsData.intervalSec < 1U) || (s_appPdsData.intervalSec > 3600U))
            {
                s_appPdsData.intervalSec = DEFAULT_INTERVAL_SEC;
            }
            APP_SensorSetInterval(s_appPdsData.intervalSec);
            BLE_SENS_SetCfgValue(s_appPdsData.intervalSec);

            // status LED blink timer
            TC0_TimerCallbackRegister(timer0Handler, (uintptr_t)0);
            TC0_TimerStart();

            // set up serial for CLI
            SERCOM0_USART_Enable();
            SERCOM0_USART_ReceiverEnable();
            SERCOM0_USART_TransmitterEnable();
            SERCOM0_USART_ReadCallbackRegister(ReadByteCallback, (uintptr_t)0);
            header();
            prompt();
            memset((void*)lineBuffer, 0, sizeof(lineBuffer));

            // initiate a read for first char
            SERCOM0_USART_Read( (void*)&character, 1 );

            APP_SetLeds(0, 0, 0);
            GPIO_RB7_Set(); // turn off BLUE status led

            /* Start the BLE stack and open advertising; the node is
             * discoverable even when unprovisioned (serial in mfg data). */
            APP_BleStackInit();
            BLE_GAP_SetAdvEnable(0x01, 0x00);

            /* Sensor sampling task (probes Clicks after a settle delay). */
            APP_SensorTaskCreate();

            break;
        }

        case APP_STATE_SERVICE_TASKS:
        {
            if (OSAL_QUEUE_Receive(&appData.appQueue, &appMsg, OSAL_WAIT_FOREVER))
            {
                if(p_appMsg->msgId==APP_MSG_BLE_STACK_EVT)
                {
                    // Pass BLE Stack Event Message to User Application for handling
                    APP_BleStackEvtHandler((STACK_Event_T *)p_appMsg->msgData);
                }
                else if(p_appMsg->msgId==APP_MSG_BLE_STACK_LOG)
                {
                    // Pass BLE LOG Event Message to User Application for handling
                    APP_BleStackLogHandler((BT_SYS_LogEvent_T *)p_appMsg->msgData);
                }
                else if (p_appMsg->msgId==APP_MSG_UART_CHAR)
                {
                    uint8_t data = p_appMsg->msgData[0];
                    if (data == 0x08) // backspace
                    {
                        if (bufferIndex > 0)
                        {
                            uart_write(&data,1);
                            bufferIndex-=1;
                        }
                    }
                    else if (data == 0x0D || data == 0x0A)
                    {
                        uart_write((void *)"\r\n",2);
                        process_command((const char* )lineBuffer);
                        memset((void*)lineBuffer, 0, sizeof(lineBuffer));
                        bufferIndex = 0;
                        prompt();
                   }
                   else
                   {
                        uart_write(&data,1);
                        lineBuffer[bufferIndex] = toupper((char)data);
                        bufferIndex++;
                   }
                   SERCOM0_USART_Read((void*)&character, 1);

                }
                else if (p_appMsg->msgId == APP_MSG_SENSOR_SNAPSHOT)
                {
                    SensorSnapshot_T *snap = (SensorSnapshot_T *)p_appMsg->msgData;

                    (void)memcpy(&s_lastSnapshot, snap, sizeof(SensorSnapshot_T));
                    send_snapshot_notifications(snap);
                    /* Refresh adv payload (presence bitmap) when not connected. */
                    if (!remoteConnected)
                    {
                        APP_BleUpdateAdvSensorInfo(s_appPdsData.serial, click_presence_bitmap());
                    }
                }
            }
            break;
        }

        default:
        {
            break;
        }
    }
}

/*******************************************************************************
 End of File
 */
