#ifndef BATTERY_H
#define BATTERY_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_adc/adc_oneshot.h"

#define BATTERY_ADC_UNIT           ADC_UNIT_1
#define BATTERY_ADC_ATTENUATION    ADC_ATTEN_DB_12
#define BATTERY_SAMPLE_COUNT       16

#define BATTERY_DIVIDER_TOP_OHMS      47000U
#define BATTERY_DIVIDER_BOTTOM_OHMS   10000U

#define BATTERY_EMPTY_MV   9800U
#define BATTERY_FULL_MV   12600U

typedef struct {
    uint16_t voltage_mv;
    uint8_t charge_percent;
} battery_state_t;

bool battery_init(adc_channel_t channel);
bool battery_is_ready(void);
bool battery_read(battery_state_t *state);

#endif
