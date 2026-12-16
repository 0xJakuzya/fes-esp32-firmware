#include "ina237.h"

#include <stddef.h>
#include "i2c.h"
#include "utils.h"

#define INA237_LOCK_TIMEOUT_MS    20
#define INA237_REG_CONFIG        0x00
#define INA237_REG_ADC_CONFIG    0x01
#define INA237_REG_VSHUNT        0x04
#define INA237_REG_DIAG_ALRT     0x0B
#define INA237_REG_MFG_ID        0x3E
#define INA237_MFG_ID_TI        0x5449
#define INA237_CONFIG_WIDE      0x0000
#define INA237_DIAG_MEMSTAT     (1u << 0)

static bool ina237_write_reg_locked(i2c_master_dev_handle_t device, uint8_t reg, uint16_t value) {
    uint8_t data[3] = {reg, 0, 0};
    write_u16_be(&data[1], value);
    return i2c_master_transmit(device, data, sizeof(data), INA237_I2C_TIMEOUT_MS) == ESP_OK;
}

static bool ina237_read_reg_locked(i2c_master_dev_handle_t device, uint8_t reg, uint16_t *value) {
    uint8_t data[2];

    if (i2c_master_transmit_receive(device, &reg, 1, data, sizeof(data), INA237_I2C_TIMEOUT_MS) != ESP_OK) {
        return false;
    }

    *value = read_u16_be(data);
    return true;
}

static bool ina237_configure_channel_locked(i2c_master_dev_handle_t device, tca9548a_t *mux, uint8_t channel) {
    if (!tca9548a_select_locked(mux, channel)) {
        return false;
    }

    uint16_t value;

    return ina237_read_reg_locked(device, INA237_REG_MFG_ID, &value) && value == INA237_MFG_ID_TI &&
        ina237_read_reg_locked(device, INA237_REG_DIAG_ALRT, &value) && (value & INA237_DIAG_MEMSTAT) != 0 &&
        ina237_write_reg_locked(device, INA237_REG_CONFIG, INA237_CONFIG_WIDE) &&
        ina237_read_reg_locked(device, INA237_REG_CONFIG, &value) && value == INA237_CONFIG_WIDE &&
        ina237_write_reg_locked(device, INA237_REG_ADC_CONFIG, INA237_ADC_CONFIG_FAST) &&
        ina237_read_reg_locked(device, INA237_REG_ADC_CONFIG, &value) && value == INA237_ADC_CONFIG_FAST;
}

static bool ina237_read_channel_reg(ina237_t *ina, uint8_t channel, uint8_t reg, uint16_t *value) {
    if (ina == NULL || !ina->ready || channel >= INA237_CHANNEL_COUNT || value == NULL) {
        return false;
    }

    if (!i2c_lock(INA237_LOCK_TIMEOUT_MS)) {
        return false;
    }

    uint16_t result = 0;
    bool read_ok = tca9548a_select_locked(ina->mux, channel) &&
        ina237_read_reg_locked(ina->device, reg, &result);
    bool disabled = tca9548a_disable_all_locked(ina->mux);
    i2c_unlock();

    if (!read_ok || !disabled) {
        ina->ready = false;
        return false;
    }

    *value = result;
    return true;
}

bool ina237_init(ina237_t *ina, tca9548a_t *mux) {
    if (ina == NULL || ina->device != NULL || mux == NULL || mux->device == NULL) {
        return false;
    }

    i2c_master_dev_handle_t device = NULL;

    if (!i2c_add_device(INA237_I2C_ADDR, INA237_I2C_FREQ_HZ, &device)) {
        return false;
    }

    for (uint8_t channel = 0; channel < INA237_CHANNEL_COUNT; ++channel) {
        if (!i2c_lock(INA237_LOCK_TIMEOUT_MS)) {
            i2c_master_bus_rm_device(device);
            return false;
        }

        bool configured = ina237_configure_channel_locked(device, mux, channel);
        bool disabled = tca9548a_disable_all_locked(mux);
        i2c_unlock();

        if (!configured || !disabled) {
            i2c_master_bus_rm_device(device);
            return false;
        }
    }

    ina->device = device;
    ina->mux = mux;
    ina->ready = true;
    return true;
}

bool ina237_set_adc_config(ina237_t *ina, uint8_t channel, uint16_t adc_config) {
    if (ina == NULL || !ina->ready || channel >= INA237_CHANNEL_COUNT ||
        (adc_config & 0xF000u) != 0xA000u) {
        return false;
    }

    if (!i2c_lock(INA237_LOCK_TIMEOUT_MS)) {
        return false;
    }

    uint16_t actual = 0;
    bool written = tca9548a_select_locked(ina->mux, channel) &&
        ina237_write_reg_locked(ina->device, INA237_REG_ADC_CONFIG, adc_config) &&
        ina237_read_reg_locked(ina->device, INA237_REG_ADC_CONFIG, &actual) &&
        actual == adc_config;
    bool disabled = tca9548a_disable_all_locked(ina->mux);
    i2c_unlock();

    if (!written || !disabled) {
        ina->ready = false;
        return false;
    }

    return true;
}

bool ina237_read_vshunt_raw(ina237_t *ina, uint8_t channel, int16_t *raw) {
    if (raw == NULL) {
        return false;
    }

    uint16_t value;

    if (!ina237_read_channel_reg(ina, channel, INA237_REG_VSHUNT, &value)) {
        return false;
    }

    *raw = value < 0x8000u ? (int16_t)value : (int16_t)((int32_t)value - 65536);
    return true;
}

int32_t ina237_raw_to_current_ua(int16_t raw)
{
    return (int32_t)raw * INA237_CURRENT_LSB_UA;
}

bool ina237_read_current_ua(ina237_t *ina, uint8_t channel, int32_t *current_ua)
{
    if (current_ua == NULL) {
        return false;
    }

    int16_t raw;

    if (!ina237_read_vshunt_raw(ina, channel, &raw)) {
        return false;
    }

    *current_ua = ina237_raw_to_current_ua(raw);
    return true;
}

bool ina237_read_diag_alrt(ina237_t *ina, uint8_t channel, uint16_t *flags)
{
    return ina237_read_channel_reg(ina, channel, INA237_REG_DIAG_ALRT, flags);
}
