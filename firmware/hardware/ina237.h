#ifndef INA237_H
#define INA237_H

#include <stdbool.h>
#include <stdint.h>

#define INA237_I2C_ADDR         0x40
#define INA237_I2C_FREQ_HZ      400000
#define INA237_I2C_TIMEOUT_MS   10
#define INA237_SHUNT_OHMS       0.51f
#define INA237_ADCRANGE_40MV    (1 << 4)
#define INA237_VSHUNT_LSB_UV    1.25f

#define INA237_REG_CONFIG       0x00
#define INA237_REG_ADC_CONFIG   0x01
#define INA237_REG_VSHUNT       0x04
#define INA237_REG_MFG_ID       0x3E  
#define INA237_CONFIG_DEFAULT   INA237_ADCRANGE_40MV
#define INA237_ADC_CONFIG       0xA140
#define INA237_ADC_CONFIG_FAST  0xA000

bool ina237_init(void);
bool ina237_set_adc_config(uint16_t adc_config);
float ina237_vshunt_raw_to_current(int32_t raw);
bool ina237_read_current(float *current_a);
bool ina237_read_vshunt_raw(int16_t *raw);
bool ina237_read_mfg_id(uint16_t *id);

#endif
