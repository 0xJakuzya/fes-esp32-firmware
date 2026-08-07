#include "ina237.h"
#include "pca9685.h"
#include "driver/i2c_master.h"

static i2c_master_dev_handle_t s_dev;

static bool ina237_write_reg(uint8_t reg, uint16_t value)
{
    uint8_t buffer[3] = {reg, (uint8_t)(value >> 8), (uint8_t)(value & 0xFF)};
    return i2c_master_transmit(s_dev, buffer, sizeof(buffer), INA237_I2C_TIMEOUT_MS) == 0;
}

static bool ina237_read_reg(uint8_t reg, uint16_t *value)
{
    uint8_t out[2] = {0};
    if (i2c_master_transmit_receive(s_dev, &reg, 1, out, sizeof(out), INA237_I2C_TIMEOUT_MS) != 0) {
        return false;
    }
    *value = (uint16_t)((out[0] << 8) | out[1]);
    return true;
}

bool ina237_init(void)
{
    if (s_dev != NULL) {
        return true;
    }

    i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = INA237_I2C_ADDR,
        .scl_speed_hz    = INA237_I2C_FREQ_HZ,
    };
    if (i2c_master_bus_add_device(pca9685_get_bus(), &dev_config, &s_dev) != 0) {
        return false;
    }

    if (!ina237_write_reg(INA237_REG_CONFIG, INA237_CONFIG_DEFAULT)) {
        return false;
    }
    if (!ina237_write_reg(INA237_REG_ADC_CONFIG, INA237_ADC_CONFIG)) {
        return false;
    }
    return true;
}

bool ina237_set_adc_config(uint16_t adc_config)
{
    return ina237_write_reg(INA237_REG_ADC_CONFIG, adc_config);
}

float ina237_vshunt_raw_to_current(int32_t raw)
{
    float vshunt_volts = (float)raw * INA237_VSHUNT_LSB_UV * 1e-6f;
    return vshunt_volts / INA237_SHUNT_OHMS;
}

bool ina237_read_current(float *current_a)
{
    int16_t raw;
    if (!ina237_read_vshunt_raw(&raw)) {
        return false;
    }
    *current_a = ina237_vshunt_raw_to_current(raw);
    return true;
}

bool ina237_read_vshunt_raw(int16_t *raw)
{
    uint16_t value;
    if (!ina237_read_reg(INA237_REG_VSHUNT, &value)) {
        return false;
    }
    *raw = (int16_t)value;
    return true;
}

bool ina237_read_mfg_id(uint16_t *id)
{
    return ina237_read_reg(INA237_REG_MFG_ID, id);
}
