#include "battery.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"

static adc_oneshot_unit_handle_t s_adc_handle;
static adc_cali_handle_t s_cali_handle;

static bool s_initialized;
static adc_channel_t s_channel;

static uint8_t voltage_to_percent(uint16_t voltage_mv)
{
    if (voltage_mv <= BATTERY_EMPTY_MV) {
        return 0;
    }
    if (voltage_mv >= BATTERY_FULL_MV) {
        return 100;
    }

    const uint32_t range_mv = BATTERY_FULL_MV - BATTERY_EMPTY_MV;
    return (uint8_t)(((uint32_t)(voltage_mv - BATTERY_EMPTY_MV) * 100U + range_mv / 2U) / range_mv);
}

bool battery_init(adc_channel_t channel)
{
    if (s_initialized) {
        return channel == s_channel;
    }

    if (channel < ADC_CHANNEL_0 || channel > ADC_CHANNEL_7) {
        return false;
    }

    adc_oneshot_unit_init_cfg_t unit_config = {
        .unit_id = BATTERY_ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_config, &s_adc_handle);
    if (err != ESP_OK) {
        return false;
    }

    adc_oneshot_chan_cfg_t channel_config = {
        .atten = BATTERY_ADC_ATTENUATION,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_oneshot_config_channel(s_adc_handle, channel, &channel_config);
    if (err != ESP_OK) {
        adc_oneshot_del_unit(s_adc_handle);
        s_adc_handle = NULL;
        return false;
    }

    adc_cali_line_fitting_config_t calibration_config = {
        .unit_id = BATTERY_ADC_UNIT,
        .atten = BATTERY_ADC_ATTENUATION,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_cali_create_scheme_line_fitting(&calibration_config, &s_cali_handle) != ESP_OK) {
        adc_oneshot_del_unit(s_adc_handle);
        s_adc_handle = NULL;
        return false;
    }

    s_channel = channel;
    s_initialized = true;
    return true;
}

bool battery_is_ready(void)
{
    return s_initialized;
}

bool battery_read(battery_state_t *state)
{
    if (state == NULL || !battery_is_ready()) {
        return false;
    }

    int raw_sum = 0;
    for (int i = 0; i < BATTERY_SAMPLE_COUNT; ++i) {
        int raw;
        if (adc_oneshot_read(s_adc_handle, s_channel, &raw) != ESP_OK) {
            return false;
        }
        raw_sum += raw;
    }

    int pin_mv;
    int raw_average = raw_sum / BATTERY_SAMPLE_COUNT;
    if (adc_cali_raw_to_voltage(s_cali_handle, raw_average, &pin_mv) != ESP_OK || pin_mv < 0) {
        return false;
    }

    uint32_t battery_mv = ((uint32_t)pin_mv *
                           (BATTERY_DIVIDER_TOP_OHMS + BATTERY_DIVIDER_BOTTOM_OHMS) +
                           BATTERY_DIVIDER_BOTTOM_OHMS / 2U) /
                          BATTERY_DIVIDER_BOTTOM_OHMS;
    if (battery_mv > UINT16_MAX) {
        return false;
    }

    *state = (battery_state_t) {
        .voltage_mv = (uint16_t)battery_mv,
        .charge_percent = voltage_to_percent((uint16_t)battery_mv),
    };
    return true;
}
