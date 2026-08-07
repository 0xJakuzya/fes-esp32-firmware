#ifndef PCA9685_H
#define PCA9685_H

#include <stdint.h>
#include "driver/i2c_master.h"

#define PCA9685_SDA_GPIO        14
#define PCA9685_SCL_GPIO        15

#define PCA9685_I2C_FREQ_HZ     400000
#define PCA9685_I2C_ADDR        0x7F
#define PCA9685_OSC_HZ          25000000
#define PCA9685_PWM_FREQ_HZ     1000
#define PCA9685_PWM_MAX         4095
#define PCA9685_PWM_CYCLE       4096
#define PCA9685_FULL_BIT        0x1000
#define PCA9685_I2C_TIMEOUT_MS  5

#define PCA9685_REG_MODE1       0x00
#define PCA9685_REG_MODE2       0x01
#define PCA9685_REG_LED0_ON_L   0x06
#define PCA9685_REG_PRESCALE    0xFE

#define PCA9685_MODE1_RESTART   0x80
#define PCA9685_MODE1_AI        0x20
#define PCA9685_MODE1_SLEEP     0x10
#define PCA9685_PRESCALE_MIN    3

void pca9685_init(void);
void pca9685_set_on(uint8_t channel);
void pca9685_set_pwm(uint8_t channel, uint16_t value);
void pca9685_set_off(uint8_t channel);
void pca9685_set_pair(uint8_t first_channel, uint16_t first_on, uint16_t first_off, uint16_t second_on, uint16_t second_off);
i2c_master_bus_handle_t pca9685_get_bus(void);

#endif
