/*******************************************************************************
  Blocking I2C helper over the ISR-driven SERCOM1 I2C master plib.

  The SERCOM1 plib is interrupt driven; these wrappers start a transfer and
  poll IsBusy with a FreeRTOS delay so the sensor task blocks without spinning
  the CPU. A 100 ms timeout aborts a hung transfer and reports failure.
*******************************************************************************/
#include "definitions.h"
#include "FreeRTOS.h"
#include "task.h"
#include "iotc_i2c.h"

#define IOTC_I2C_TIMEOUT_TICKS  pdMS_TO_TICKS(100)

/* Diagnostic: reason of the most recent failure. */
volatile int iotc_i2c_last_status = 0; /* 0=ok 1=start-rejected 2=timeout 100+n=plib error n */

static int iotc_i2c_wait(void)
{
    TickType_t start = xTaskGetTickCount();

    while (SERCOM1_I2C_IsBusy())
    {
        if ((xTaskGetTickCount() - start) > IOTC_I2C_TIMEOUT_TICKS)
        {
            SERCOM1_I2C_TransferAbort();
            iotc_i2c_last_status = 2;
            return -1;
        }
        vTaskDelay(1);
    }
    {
        SERCOM_I2C_ERROR err = SERCOM1_I2C_ErrorGet();

        iotc_i2c_last_status = (err == SERCOM_I2C_ERROR_NONE) ? 0 : (100 + (int)err);
        return (err == SERCOM_I2C_ERROR_NONE) ? 0 : -1;
    }
}

int iotc_i2c_write(uint16_t addr, const uint8_t *data, size_t len)
{
    if (!SERCOM1_I2C_Write(addr, (uint8_t *)data, (uint32_t)len))
    {
        iotc_i2c_last_status = 1;
        return -1;
    }
    return iotc_i2c_wait();
}

int iotc_i2c_read(uint16_t addr, uint8_t *data, size_t len)
{
    if (!SERCOM1_I2C_Read(addr, data, (uint32_t)len))
    {
        iotc_i2c_last_status = 1;
        return -1;
    }
    return iotc_i2c_wait();
}

int iotc_i2c_write_read(uint16_t addr, const uint8_t *wr, size_t wrLen,
                        uint8_t *rd, size_t rdLen)
{
    if (!SERCOM1_I2C_WriteRead(addr, (uint8_t *)wr, (uint32_t)wrLen, rd, (uint32_t)rdLen))
    {
        return -1;
    }
    return iotc_i2c_wait();
}

bool iotc_i2c_probe(uint16_t addr)
{
    uint8_t b;

    return iotc_i2c_read(addr, &b, 1) == 0;
}
