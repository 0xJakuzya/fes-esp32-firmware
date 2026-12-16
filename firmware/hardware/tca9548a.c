#include "tca9548a.h"

#include <stddef.h>
#include "i2c.h"

#define TCA9548A_I2C_HZ       400000
#define TCA9548A_TIMEOUT_MS   20

static bool tca9548a_write_mask_locked(i2c_master_dev_handle_t device, uint8_t mask) {
    if (i2c_master_transmit(device, &mask, 1, TCA9548A_TIMEOUT_MS) != ESP_OK) {
        return false;
    }

    uint8_t actual = 0;

    return i2c_master_receive(device, &actual, 1, TCA9548A_TIMEOUT_MS) == ESP_OK &&
        actual == mask;
}

bool tca9548a_init(tca9548a_t *mux) {
    if (mux == NULL || mux->device != NULL) {
        return false;
    }

    i2c_master_dev_handle_t device = NULL;

    if (!i2c_add_device(TCA9548A_I2C_ADDRESS, TCA9548A_I2C_HZ, &device)) {
        return false;
    }

    if (!i2c_lock(TCA9548A_TIMEOUT_MS)) {
        i2c_master_bus_rm_device(device);
        return false;
    }

    bool ok = tca9548a_write_mask_locked(device, 0);
    i2c_unlock();

    if (!ok) {
        i2c_master_bus_rm_device(device);
        return false;
    }

    mux->device = device;
    return true;
}

bool tca9548a_select_locked(tca9548a_t *mux, uint8_t channel) {
    if (mux == NULL || mux->device == NULL || channel >= TCA9548A_CHANNEL_COUNT) {
        return false;
    }

    uint8_t mask = (uint8_t)(1u << channel);
    return tca9548a_write_mask_locked(mux->device, mask);
}

bool tca9548a_disable_all_locked(tca9548a_t *mux) {
    if (mux == NULL || mux->device == NULL) {
        return false;
    }

    return tca9548a_write_mask_locked(mux->device, 0);
}
