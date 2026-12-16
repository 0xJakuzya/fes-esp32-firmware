#ifndef TCA9548A_H
#define TCA9548A_H

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"

#define TCA9548A_CHANNEL_COUNT 8
#define TCA9548A_I2C_ADDRESS   0x70

typedef struct {
    i2c_master_dev_handle_t device;
} tca9548a_t;

bool tca9548a_init(tca9548a_t *mux);
bool tca9548a_select_locked(tca9548a_t *mux, uint8_t channel);
bool tca9548a_disable_all_locked(tca9548a_t *mux);

#endif
