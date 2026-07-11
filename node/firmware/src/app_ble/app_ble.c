/*******************************************************************************
* Copyright (C) 2022 Microchip Technology Inc. and its subsidiaries.
*
* Subject to your compliance with these terms, you may use Microchip software
* and any derivatives exclusively with Microchip products. It is your
* responsibility to comply with third party license terms applicable to your
* use of third party software (including open source software) that may
* accompany Microchip software.
*
* THIS SOFTWARE IS SUPPLIED BY MICROCHIP "AS IS". NO WARRANTIES, WHETHER
* EXPRESS, IMPLIED OR STATUTORY, APPLY TO THIS SOFTWARE, INCLUDING ANY IMPLIED
* WARRANTIES OF NON-INFRINGEMENT, MERCHANTABILITY, AND FITNESS FOR A
* PARTICULAR PURPOSE.
*
* IN NO EVENT WILL MICROCHIP BE LIABLE FOR ANY INDIRECT, SPECIAL, PUNITIVE,
* INCIDENTAL OR CONSEQUENTIAL LOSS, DAMAGE, COST OR EXPENSE OF ANY KIND
* WHATSOEVER RELATED TO THE SOFTWARE, HOWEVER CAUSED, EVEN IF MICROCHIP HAS
* BEEN ADVISED OF THE POSSIBILITY OR THE DAMAGES ARE FORESEEABLE. TO THE
* FULLEST EXTENT ALLOWED BY LAW, MICROCHIP'S TOTAL LIABILITY ON ALL CLAIMS IN
* ANY WAY RELATED TO THIS SOFTWARE WILL NOT EXCEED THE AMOUNT OF FEES, IF ANY,
* THAT YOU HAVE PAID DIRECTLY TO MICROCHIP FOR THIS SOFTWARE.
*******************************************************************************/


/*******************************************************************************
  Application BLE Source File

  Company:
    Microchip Technology Inc.

  File Name:
    app_ble.c

  Summary:
    This file contains the Application BLE implementation for this project.

  Description:
    This file contains the Application BLE implementation for this project.
 *******************************************************************************/


#include "app.h"
#include "osal/osal_freertos_extend.h"
#include "app_ble.h"
#include "app_ble_handler.h"
#include "config/default//ble/service_ble/ble_cms/ble_sens_svc.h"


#include "app_ble_hpa_handler.h"












// *****************************************************************************
// *****************************************************************************
// Section: Macros
// *****************************************************************************
// *****************************************************************************

#define GAP_DEV_NAME_VALUE          "iotcnode"

// *****************************************************************************
// *****************************************************************************
// Section: Global Variables
// *****************************************************************************
// *****************************************************************************

// *****************************************************************************
// *****************************************************************************
// Section: Function Prototypes
// *****************************************************************************
// *****************************************************************************


// *****************************************************************************
// *****************************************************************************
// Section: Functions
// *****************************************************************************
// *****************************************************************************

static void APP_BleStackCb(STACK_Event_T *p_stack)
{
    STACK_Event_T stackEvent;
    APP_Msg_T   appMsg;
    APP_Msg_T   *p_appMsg;

    (void)memcpy((uint8_t *)&stackEvent, (uint8_t *)p_stack, sizeof(STACK_Event_T));
    stackEvent.p_event=OSAL_Malloc(p_stack->evtLen);
    if(stackEvent.p_event==NULL)
    {
        return;
    }
    (void)memcpy(stackEvent.p_event, p_stack->p_event, p_stack->evtLen);
    stackEvent.p_event=stackEvent.p_event;

    if (p_stack->groupId==STACK_GRP_GATT)
    {
        GATT_Event_T *p_evtGatt = (GATT_Event_T *)stackEvent.p_event;

        if (p_evtGatt->eventId == GATTS_EVT_CLIENT_CCCDLIST_CHANGE)
        {
            uint8_t *p_payload;

            p_payload = (uint8_t *)OSAL_Malloc((p_evtGatt->eventField.onClientCccdListChange.numOfCccd*4));
            if (p_payload != NULL)
            {
                (void)memcpy(p_payload, (uint8_t *)p_evtGatt->eventField.onClientCccdListChange.p_cccdList, (p_evtGatt->eventField.onClientCccdListChange.numOfCccd*4));
                p_evtGatt->eventField.onClientCccdListChange.p_cccdList = (GATTS_CccdList_T *)p_payload;
            }
        }
    }

    appMsg.msgId=APP_MSG_BLE_STACK_EVT;

    ((STACK_Event_T *)appMsg.msgData)->groupId=p_stack->groupId;
    ((STACK_Event_T *)appMsg.msgData)->evtLen=p_stack->evtLen;
    ((STACK_Event_T *)appMsg.msgData)->p_event=stackEvent.p_event;

    p_appMsg = &appMsg;
    OSAL_QUEUE_Send(&appData.appQueue, p_appMsg, 0);
}

void APP_BleStackEvtHandler(STACK_Event_T *p_stackEvt)
{
    switch(p_stackEvt->groupId)
    {
        case STACK_GRP_BLE_GAP:
        {
            APP_BleGapEvtHandler((BLE_GAP_Event_T *)p_stackEvt->p_event);
        }
        break;
        
        case STACK_GRP_BLE_L2CAP:
        {
            APP_BleL2capEvtHandler((BLE_L2CAP_Event_T *)p_stackEvt->p_event);
         }
        break;
        case STACK_GRP_BLE_SMP:
        {
            APP_BleSmpEvtHandler((BLE_SMP_Event_T *)p_stackEvt->p_event);
         }
        break;

        case STACK_GRP_GATT:
        {
            APP_GattEvtHandler((GATT_Event_T *)p_stackEvt->p_event);
        }
        break;

        default:
        break;

    } 

    //Direct event to BLE middleware
    BLE_DM_BleEventHandler(p_stackEvt);

    
    //Direct event to BLE profiles

    









    OSAL_Free(p_stackEvt->p_event);
}


void APP_BleStackLogHandler(BT_SYS_LogEvent_T *p_logEvt)
{
}


extern APP_PdsData_T s_appPdsData; 
extern volatile bool remoteConnected;

static bool g_bleStackConfigured = false;
static bool g_advPayloadInitialized = false;
static uint8_t g_lastAdvSerial = 0U;
static uint16_t g_lastBitmap = 0U;

/* Adv payload: flags + name "iotcnode" + 16-bit svc UUID 0xCE01 +
 * mfr data (company 0xFFFF): serial u8, click presence bitmap u16 LE. */
static void APP_BleSetAdvPayload(uint8_t advSerial, uint16_t clickBitmap)
{
    uint8_t advData[] = {
        0x02, 0x01, 0x06,
        0x09, 0x09, 0x69, 0x6F, 0x74, 0x63, 0x6E, 0x6F, 0x64, 0x65, /* "iotcnode" */
        0x03, 0x03, 0x01, 0xCE,
        0x06, 0xFF, 0xFF, 0xFF,
        advSerial,
        (uint8_t)(clickBitmap & 0xFFU),
        (uint8_t)(clickBitmap >> 8)
    };
    BLE_GAP_AdvDataParams_T appAdvData;

    if (g_advPayloadInitialized &&
        (g_lastAdvSerial == advSerial) &&
        (g_lastBitmap == clickBitmap))
    {
        return;
    }

    appAdvData.advLen = sizeof(advData);
    (void)memcpy(appAdvData.advData, advData, appAdvData.advLen);
    BLE_GAP_SetAdvData(&appAdvData);

    g_advPayloadInitialized = true;
    g_lastAdvSerial = advSerial;
    g_lastBitmap = clickBitmap;
}

void APP_BleUpdateAdvSensorInfo(uint8_t serial, uint16_t clickBitmap)
{
    if (g_bleStackConfigured)
    {
        APP_BleSetAdvPayload(serial, clickBitmap);
    }
}

static void APP_BleConfigBasic(void)
{
    int8_t                          connTxPower;
    int8_t                          advTxPower;
    BLE_GAP_AdvParams_T             advParam;
    uint8_t scanRspData[]={0x09, 0x09, 0x69, 0x6F, 0x74, 0x63, 0x6E, 0x6F, 0x64, 0x65}; /* "iotcnode" */
    BLE_GAP_AdvDataParams_T         appScanRspData;
    
    BLE_GAP_Addr_T devAddr;
    devAddr.addrType = BLE_GAP_ADDR_TYPE_PUBLIC;
    devAddr.addr[5] = 0xA6;
    devAddr.addr[4] = 0xB5;
    devAddr.addr[3] = 0xC4;
    devAddr.addr[2] = 0xD3;
    devAddr.addr[1] = 0xBB; // BB is for thrusters
    devAddr.addr[0] = s_appPdsData.serial; // use unique matched serial
            
	// Configure device address
    BLE_GAP_SetDeviceAddr(&devAddr);
    // Configure advertising parameters
    if (BLE_GAP_SetAdvTxPowerLevel(16,&advTxPower) != MBA_RES_SUCCESS)      /* Advertising TX Power */
    {
        uart_write_line("POwer set failed\r\n");
    }
    
    (void)memset(&advParam, 0, sizeof(BLE_GAP_AdvParams_T));
    advParam.intervalMin = 32;     /* Advertising Interval Min */
    advParam.intervalMax = 32;     /* Advertising Interval Max */
    advParam.type = BLE_GAP_ADV_TYPE_ADV_IND;        /* Advertising Type */
    advParam.advChannelMap = BLE_GAP_ADV_CHANNEL_ALL;        /* Advertising Channel Map */
    advParam.filterPolicy = BLE_GAP_ADV_FILTER_DEFAULT;     /* Open: any central may scan/connect */
    BLE_GAP_SetAdvParams(&advParam);

    g_advPayloadInitialized = false;

    // Configure advertising data
    APP_BleSetAdvPayload(s_appPdsData.serial, 0U);
    g_bleStackConfigured = true;

    //Configure advertising scan response data
    appScanRspData.advLen=sizeof(scanRspData);
    (void)memcpy(appScanRspData.advData, scanRspData, appScanRspData.advLen);     /* Scan Response Data */
    BLE_GAP_SetScanRspData(&appScanRspData);

    BLE_GAP_SetConnTxPowerLevel(15, &connTxPower);      /* Connection TX Power */
}
static void APP_BleConfigAdvance(void)
{
    uint8_t devName[]={GAP_DEV_NAME_VALUE};

    BLE_SMP_Config_T                smpParam;
    
    BLE_DM_Config_T                 dmConfig;
    BLE_GAP_ServiceOption_T         gapServiceOptions;
    

    // Configure Device Name
    BLE_GAP_SetDeviceName(sizeof(devName), devName);    /* Device Name */
    

    // GAP Service option
    gapServiceOptions.charDeviceName.enableWriteProperty = false;             /* Enable Device Name Write Property */
    gapServiceOptions.charAppearance.appearance = 0x0;                          /* Appearance */
    gapServiceOptions.charPeriPreferConnParam.enable = false;                    /* Enable Peripheral Preferred Connection Parameters */

    BLE_GAP_ConfigureBuildInService(&gapServiceOptions);
    


    // Configure SMP parameters
    (void)memset(&smpParam, 0, sizeof(BLE_SMP_Config_T));
    smpParam.ioCapability = BLE_SMP_IO_NOINPUTNOOUTPUT;                  /* IO Capability */
    BLE_SMP_Config(&smpParam);

    // Configure BLE_DM middleware parameters
    dmConfig.secAutoAccept = false;                         /* Auto Accept Security Request */
    dmConfig.connConfig.autoReplyUpdateRequest = false;     /* Auto Accept Connection Parameter Update Request */
    BLE_DM_Config(&dmConfig);


}

void APP_BleStackInitBasic(void)
{
    BLE_GAP_Init();

    BLE_GAP_AdvInit();  /* Advertising */

    BLE_GAP_ConnPeripheralInit();   /* Peripheral */
}

void APP_BleStackInitAdvance(void)
{
    uint16_t gattsInitParam=GATTS_CONFIG_NONE;
    

    STACK_EventRegister(APP_BleStackCb);
    



    
    BLE_L2CAP_Init();
    
    GATTS_Init(gattsInitParam);


    BLE_SMP_Init();
    

    //Initialize BLE middleware
    BLE_DM_Init();
    BLE_DM_EventRegister(APP_DmEvtHandler);



    //Initialize BLE services
    BLE_SENS_Add();

    //Initialize BLE profiles












    APP_HpaInit();

    APP_BleConfigAdvance();
}

void APP_BleStackInit(void)
{
    APP_BleStackInitBasic();
    APP_BleConfigBasic();
    APP_BleStackInitAdvance();
}
