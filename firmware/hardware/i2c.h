#ifndef FES_I2C_H
#define FES_I2C_H

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"

bool i2c_add_device(
    uint8_t address,
    uint32_t frequency_hz,
    i2c_master_dev_handle_t *out_device
);

bool i2c_init(gpio_num_t sda_gpio, gpio_num_t scl_gpio);
bool i2c_lock(uint32_t timeout_ms);
void i2c_unlock(void);

#endif