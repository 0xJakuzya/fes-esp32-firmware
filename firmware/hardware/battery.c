#include "battery.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"
#include "esp_log.h"
#include "driver/gpio.h"

static const char *TAG = "BATTERY";

static adc_oneshot_unit_handle_t s_adc_handle;
static adc_cali_handle_t s_cali_handle;

static bool s_initialized;
static bool s_calibrated;

static uint8_t voltage_to_percent(uint16_t voltage_mv)
{
    if (voltage_mv <= BATTERY_EMPTY_MV) {
        return 0;
    }
    if (voltage_mv >= BATTERY_FULL_MV) {
        return 100;
    }

    return (uint8_t)(((uint32_t)(voltage_mv - BATTERY_EMPTY_MV) * 100U +
                      (BATTERY_FULL_MV - BATTERY_EMPTY_MV) / 2U) /
                     (BATTERY_FULL_MV - BATTERY_EMPTY_MV));
}

static bool calibration_init(void)
{
    adc_cali_line_fitting_config_t config = {
        .unit_id = BATTERY_ADC_UNIT,
        .atten = BATTERY_ADC_ATTENUATION,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };

    return adc_cali_create_scheme_line_fitting(&config, &s_cali_handle) == ESP_OK;
}

bool battery_init(void)
{
    if (s_initialized) {
        return true;
    }

    adc_oneshot_unit_init_cfg_t unit_config = {
        .unit_id = BATTERY_ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_config, &s_adc_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC1 initialization failed: %s", esp_err_to_name(err));
        return false;
    }

    adc_oneshot_chan_cfg_t channel_config = {
        .atten = BATTERY_ADC_ATTENUATION,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_oneshot_config_channel(s_adc_handle, BATTERY_ADC_CHANNEL, &channel_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GPIO35 configuration failed: %s", esp_err_to_name(err));
        adc_oneshot_del_unit(s_adc_handle);
        s_adc_handle = NULL;
        return false;
    }

    gpio_config_t charger_config = {
        .pin_bit_mask = 1ULL << BATTERY_CHARGER_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&charger_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GPIO4 configuration failed: %s", esp_err_to_name(err));
        adc_oneshot_del_unit(s_adc_handle);
        s_adc_handle = NULL;
        return false;
    }

    s_calibrated = calibration_init();
    if (!s_calibrated) {
        ESP_LOGW(TAG, "ADC calibration is unavailable; battery reading is disabled");
    }

    s_initialized = true;
    return true;
}

bool battery_read(battery_state_t *state)
{
    if (state == NULL || !battery_init() || !s_calibrated) {
        return false;
    }

    int raw_sum = 0;
    for (int i = 0; i < BATTERY_SAMPLE_COUNT; ++i) {
        int raw;
        if (adc_oneshot_read(s_adc_handle, BATTERY_ADC_CHANNEL, &raw) != ESP_OK) {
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

    state->voltage_mv = (uint16_t)battery_mv;
    state->charge_percent = voltage_to_percent(state->voltage_mv);
    state->charger_connected = gpio_get_level(BATTERY_CHARGER_GPIO) == 1;
    return true;
}
