#ifndef BATTERY_H
#define BATTERY_H

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"

#define BATTERY_ADC_UNIT           ADC_UNIT_1
#define BATTERY_ADC_CHANNEL        ADC_CHANNEL_7 // GPIO35
#define BATTERY_ADC_ATTENUATION    ADC_ATTEN_DB_12
#define BATTERY_SAMPLE_COUNT       16
#define BATTERY_CHARGER_GPIO        GPIO_NUM_4

#define BATTERY_DIVIDER_TOP_OHMS      47000U
#define BATTERY_DIVIDER_BOTTOM_OHMS   10000U

#define BATTERY_EMPTY_MV   9800U
#define BATTERY_FULL_MV   13200U

typedef struct {
    uint16_t voltage_mv;
    uint8_t charge_percent;
    bool charger_connected;
} battery_state_t;

bool battery_init(void);
bool battery_read(battery_state_t *state);

#endif
