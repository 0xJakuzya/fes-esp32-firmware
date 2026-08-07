#include "ina237_experiment.h"

#include "log.h"
#include "ina237.h"
#include "pca9685.h"
#include "stimulation.h"

#include <stdint.h>
#include <stdlib.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define EXPERIMENT_CHANNEL           0
#define EXPERIMENT_REPEAT_COUNT      50
#define EXPERIMENT_BRAKE_MS          50
#define EXPERIMENT_ZERO_SAMPLES      100
#define EXPERIMENT_PULSE_US          5000
#define EXPERIMENT_MAX_SAMPLES       128
#define EXPERIMENT_ONSET_RAW         200
#define EXPERIMENT_TASK_STACK_SIZE   6144
#define EXPERIMENT_TASK_PRIORITY     3
#define EXPERIMENT_SAMPLE_PRIORITY   11
#define EXPERIMENT_TASK_CORE         1

typedef struct {
    uint32_t time_us;
    int16_t  raw;
} phase_sample_t;

static const char *TAG = "INA_TEST";
static TaskHandle_t s_task;

static int compare_i16(const void *lhs, const void *rhs)
{
    int16_t a = *(const int16_t *)lhs;
    int16_t b = *(const int16_t *)rhs;
    return (a > b) - (a < b);
}

static void set_brake(uint8_t in1, uint8_t in2)
{
    pca9685_set_on(in1);
    pca9685_set_on(in2);
}

static bool measure_zero(int16_t *samples, int16_t *zero_raw,
    int16_t *min_raw, int16_t *max_raw, uint32_t *window_us)
{
    int64_t started = esp_timer_get_time();

    for (int i = 0; i < EXPERIMENT_ZERO_SAMPLES; ++i) {
        if (!ina237_read_vshunt_raw(&samples[i])) {
            return false;
        }
        if (i == 0 || samples[i] < *min_raw) {
            *min_raw = samples[i];
        }
        if (i == 0 || samples[i] > *max_raw) {
            *max_raw = samples[i];
        }
    }

    *window_us = (uint32_t)(esp_timer_get_time() - started);
    qsort(samples, EXPERIMENT_ZERO_SAMPLES, sizeof(samples[0]), compare_i16);
    *zero_raw = (int16_t)(
        ((int32_t)samples[EXPERIMENT_ZERO_SAMPLES / 2 - 1] +
         samples[EXPERIMENT_ZERO_SAMPLES / 2]) / 2
    );
    return true;
}

static int measure_phase(uint8_t in1, uint8_t in2, bool positive,
    phase_sample_t *samples)
{
    UBaseType_t normal_priority = uxTaskPriorityGet(NULL);
    vTaskPrioritySet(NULL, EXPERIMENT_SAMPLE_PRIORITY);

    if (positive) {
        pca9685_set_off(in2);
    } else {
        pca9685_set_off(in1);
    }

    int64_t started = esp_timer_get_time();
    int count = 0;

    while (count < EXPERIMENT_MAX_SAMPLES) {
        int64_t read_started = esp_timer_get_time();
        if (read_started - started >= EXPERIMENT_PULSE_US) {
            break;
        }

        if (!ina237_read_vshunt_raw(&samples[count].raw)) {
            set_brake(in1, in2);
            vTaskPrioritySet(NULL, normal_priority);
            return -1;
        }
        int64_t read_finished = esp_timer_get_time();
        samples[count].time_us =
            (uint32_t)(((read_started + read_finished) / 2) - started);
        count++;
    }

    if (positive) {
        pca9685_set_on(in2);
    } else {
        pca9685_set_on(in1);
    }
    vTaskPrioritySet(NULL, normal_priority);
    return count;
}

static uint32_t find_onset(const phase_sample_t *samples, int count, int16_t zero_raw)
{
    for (int i = 0; i < count; ++i) {
        int32_t centered_raw = (int32_t)samples[i].raw - zero_raw;
        if (abs(centered_raw) >= EXPERIMENT_ONSET_RAW) {
            if (i == 0) {
                return 0;
            }
            return (samples[i - 1].time_us + samples[i].time_us) / 2;
        }
    }
    return 0;
}

static bool run_polarity(uint8_t in1, uint8_t in2, bool positive)
{
    int16_t zero_samples[EXPERIMENT_ZERO_SAMPLES];
    phase_sample_t phase_samples[EXPERIMENT_MAX_SAMPLES];
    const char polarity = positive ? '+' : '-';

    for (int repeat = 1; repeat <= EXPERIMENT_REPEAT_COUNT; ++repeat) {
        set_brake(in1, in2);
        vTaskDelay(pdMS_TO_TICKS(EXPERIMENT_BRAKE_MS));

        int16_t zero_min = 0;
        int16_t zero_max = 0;
        uint32_t zero_window_us = 0;
        int16_t zero_raw;
        if (!measure_zero(
                zero_samples, &zero_raw, &zero_min, &zero_max, &zero_window_us
            )) {
            ESP_LOGE(TAG, "I2C zero read failed, polarity=%c repeat=%d", polarity, repeat);
            return false;
        }

        int sample_count = measure_phase(in1, in2, positive, phase_samples);
        if (sample_count <= 0) {
            ESP_LOGE(TAG, "I2C read failed, polarity=%c repeat=%d", polarity, repeat);
            return false;
        }

        uint32_t onset_us = find_onset(phase_samples, sample_count, zero_raw);
        int32_t peak_raw = 0;
        int64_t total_raw = 0;
        uint32_t peak_us = 0;
        int valid_samples = 0;

        ESP_LOGI(TAG,
            "ZERO,%c,%d,count=%d,window_us=%lu,raw=%d,min=%d,max=%d",
            polarity, repeat, EXPERIMENT_ZERO_SAMPLES,
            (unsigned long)zero_window_us, zero_raw, zero_min, zero_max);

        for (int i = 0; i < sample_count; ++i) {
            int32_t centered_raw = (int32_t)phase_samples[i].raw - zero_raw;
            float current_ma = ina237_vshunt_raw_to_current(centered_raw) * 1000.0f;
            int32_t aligned_us = (int32_t)phase_samples[i].time_us - (int32_t)onset_us;

            bool expected_direction = positive
                ? centered_raw <= -EXPERIMENT_ONSET_RAW
                : centered_raw >= EXPERIMENT_ONSET_RAW;
            if (expected_direction) {
                if (valid_samples == 0 || abs(centered_raw) > abs(peak_raw)) {
                    peak_raw = centered_raw;
                    peak_us = phase_samples[i].time_us;
                }
                total_raw += abs(centered_raw);
                valid_samples++;
            }

            ESP_LOGI(TAG, "DATA,%c,%d,%lu,%d,%d,%ld,%.6f,%ld",
                polarity, repeat,
                (unsigned long)phase_samples[i].time_us,
                phase_samples[i].raw, zero_raw,
                (long)centered_raw, current_ma, (long)aligned_us);
        }

        ESP_LOGI(TAG,
            "SUMMARY,%c,%d,samples=%d,valid=%d,step_us=%lu,onset_us=%lu,peak_us=%lu,peak_raw=%ld,peak_ma=%.6f,phase_avg_ma=%.6f",
            polarity, repeat, sample_count, valid_samples,
            (unsigned long)(sample_count > 1
                ? (phase_samples[sample_count - 1].time_us - phase_samples[0].time_us) /
                    (uint32_t)(sample_count - 1)
                : 0),
            (unsigned long)onset_us, (unsigned long)peak_us, (long)peak_raw,
            ina237_vshunt_raw_to_current(abs(peak_raw)) * 1000.0f,
            valid_samples > 0
                ? ina237_vshunt_raw_to_current(total_raw / valid_samples) * 1000.0f
                : 0.0f);
    }

    return true;
}

static void experiment_task(void *arg)
{
    (void)arg;
    uint8_t in1 = FES_CH_IN1(EXPERIMENT_CHANNEL);
    uint8_t in2 = FES_CH_IN2(EXPERIMENT_CHANNEL);
    bool ina_locked = log_acquire_ina();

    ESP_LOGI(TAG,
        "START channel=%d repeats=%d pulse_us=%d i2c=%dHz shunt=%.3f ohm",
        EXPERIMENT_CHANNEL, EXPERIMENT_REPEAT_COUNT,
        EXPERIMENT_PULSE_US, INA237_I2C_FREQ_HZ, INA237_SHUNT_OHMS);
    ESP_LOGI(TAG,
        "DATA columns: polarity,repeat,time_us,raw,zero_raw,centered_raw,current_ma,aligned_us");

    bool ok = ina_locked &&
        ina237_init() &&
        ina237_set_adc_config(INA237_ADC_CONFIG_FAST);

    if (ok) {
        vTaskDelay(pdMS_TO_TICKS(1));
        ok = run_polarity(in1, in2, true);
    }
    if (ok) {
        ok = run_polarity(in1, in2, false);
    }

    set_brake(in1, in2);
    vTaskDelay(pdMS_TO_TICKS(EXPERIMENT_BRAKE_MS));
    pca9685_set_off(in1);
    pca9685_set_off(in2);

    if (ina_locked) {
        ina237_set_adc_config(INA237_ADC_CONFIG);
        log_release_ina();
    }

    stimulation_impedance_end();
    ESP_LOGI(TAG, "%s", ok ? "DONE" : "FAILED");
    s_task = NULL;
    vTaskDelete(NULL);
}

bool ina237_experiment_start(void)
{
    channel_state_t state;

    if (s_task != NULL) {
        return false;
    }

    stimulation_stop_all();

    if (!stimulation_get_channel(EXPERIMENT_CHANNEL, &state) ||
        state.status != CH_READY ||
        !stimulation_impedance_begin(EXPERIMENT_CHANNEL)) {
        return false;
    }

    if (xTaskCreatePinnedToCore(
            experiment_task, "ina_test", EXPERIMENT_TASK_STACK_SIZE, NULL,
            EXPERIMENT_TASK_PRIORITY, &s_task, EXPERIMENT_TASK_CORE
        ) != pdPASS) {
        stimulation_impedance_end();
        s_task = NULL;
        return false;
    }

    return true;
}
