#ifndef INA237_H
#define INA237_H

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"
#include "tca9548a.h"

#define INA237_CHANNEL_COUNT       8
#define INA237_I2C_ADDR            0x40
#define INA237_I2C_FREQ_HZ         400000
#define INA237_I2C_TIMEOUT_MS      10

#define INA237_SHUNT_MILLIOHMS     500
#define INA237_CURRENT_LSB_UA      10

#define INA237_ADC_CONFIG_FAST     0xA000
#define INA237_DIAG_CNVRF          (1u << 1)

typedef struct {
    i2c_master_dev_handle_t device;
    tca9548a_t *mux;
    bool ready;
} ina237_t;

bool ina237_init(ina237_t *ina, tca9548a_t *mux);
bool ina237_set_adc_config(ina237_t *ina, uint8_t channel, uint16_t adc_config);
bool ina237_read_vshunt_raw(ina237_t *ina, uint8_t channel, int16_t *raw);
int32_t ina237_raw_to_current_ua(int16_t raw);
bool ina237_read_current_ua(ina237_t *ina, uint8_t channel, int32_t *current_ua);
bool ina237_read_diag_alrt(ina237_t *ina, uint8_t channel, uint16_t *flags);

#endif
