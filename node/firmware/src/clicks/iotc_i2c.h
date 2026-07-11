/*******************************************************************************
  Blocking I2C helper over the ISR-driven SERCOM2 I2C master plib.

  Company:
    Avnet /IOTCONNECT demo

  File Name:
    iotc_i2c.h

  Summary:
    Simple blocking write / read / write-read primitives for the mikroBUS I2C
    bus (SERCOM2, PA7=SDA / PA8=SCL) used by the Click sensor layer.
*******************************************************************************/
#ifndef IOTC_I2C_H
#define IOTC_I2C_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* All return 0 on success (ACKed, no bus error), nonzero on failure. */
int iotc_i2c_write(uint16_t addr, const uint8_t *data, size_t len);
int iotc_i2c_read(uint16_t addr, uint8_t *data, size_t len);
int iotc_i2c_write_read(uint16_t addr, const uint8_t *wr, size_t wrLen,
                        uint8_t *rd, size_t rdLen);
bool iotc_i2c_probe(uint16_t addr);

#ifdef __cplusplus
}
#endif

#endif /* IOTC_I2C_H */
