#include "log.h"
#include "ina237.h"
#include "stimulation.h"

#include <stdint.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "CURRENT";

typedef struct {
    float   total_current;
    float   min_current;
    float   max_current;
    int16_t raw_min;
    int16_t raw_max;
    int16_t zero_raw;
    int32_t pos_raw_min;
    int32_t pos_raw_max;
    int32_t threshold_raw;
    int32_t spike_raw;
    int32_t outlier_raw;
    int     valid;
    int     positive_candidates;
    int     ignored_negative;
    int     ignored_near_zero;
    int     ignored_spike;
    int     ignored_outlier;
    int     ignored_sparse;
    int     ignored_trimmed;
    bool    i2c_ok;
} log_stats_t;

static SemaphoreHandle_t s_ina_lock;
static bool              s_ina_ready;
static bool              s_fast_mode;
static int16_t           s_raw_samples[LOG_SAMPLE_COUNT];
static int32_t           s_positive_raw[LOG_SAMPLE_COUNT];

bool log_acquire_ina(void)
{
    if (s_ina_lock == NULL) {
        return true;
    }
    return xSemaphoreTake(s_ina_lock, portMAX_DELAY) == pdTRUE;
}

void log_release_ina(void)
{
    if (s_ina_lock != NULL) {
        xSemaphoreGive(s_ina_lock);
    }
}

static bool ensure_ina(void)
{
    if (!s_ina_ready) {
        if (!ina237_init()) {
            return false;
        }
        s_ina_ready = true;
    }
    return true;
}

static bool set_fast_mode(bool fast)
{
    if (s_fast_mode == fast) {
        return true;
    }
    if (!ina237_set_adc_config(fast ? INA237_ADC_CONFIG_FAST : INA237_ADC_CONFIG)) {
        return false;
    }
    s_fast_mode = fast;
    return true;
}

static int compare_i16(const void *lhs, const void *rhs)
{
    int16_t a = *(const int16_t *)lhs;
    int16_t b = *(const int16_t *)rhs;

    if (a < b) {
        return -1;
    }
    if (a > b) {
        return 1;
    }
    return 0;
}

static int compare_i32(const void *lhs, const void *rhs)
{
    int32_t a = *(const int32_t *)lhs;
    int32_t b = *(const int32_t *)rhs;

    if (a < b) {
        return -1;
    }
    if (a > b) {
        return 1;
    }
    return 0;
}

static int16_t median_raw(int16_t *samples, int count)
{
    if (count <= 0) {
        return 0;
    }

    qsort(samples, count, sizeof(samples[0]), compare_i16);

    if ((count & 1) != 0) {
        return samples[count / 2];
    }
    return (int16_t)(((int32_t)samples[count / 2 - 1] + samples[count / 2]) / 2);
}

static float raw_to_mv(int32_t raw)
{
    return (float)raw * INA237_VSHUNT_LSB_UV / 1000.0f;
}

static void add_positive_sample(log_stats_t *st, int32_t centered_raw)
{
    float current = ina237_vshunt_raw_to_current(centered_raw);

    if (st->valid == 0 || current < st->min_current) {
        st->min_current = current;
    }
    if (st->valid == 0 || current > st->max_current) {
        st->max_current = current;
    }
    if (st->valid == 0 || centered_raw < st->pos_raw_min) {
        st->pos_raw_min = centered_raw;
    }
    if (st->valid == 0 || centered_raw > st->pos_raw_max) {
        st->pos_raw_max = centered_raw;
    }

    st->total_current += current;
    st->valid++;
}

static bool collect_raw(int16_t *samples, int *count, log_stats_t *st, uint32_t *window_ms)
{
    int64_t started = esp_timer_get_time();
    TickType_t last_wake = xTaskGetTickCount();
    TickType_t sample_period = pdMS_TO_TICKS(LOG_SAMPLE_DELAY_MS);

    if (sample_period == 0) {
        sample_period = 1;
    }

    for (int i = 0; i < LOG_SAMPLE_COUNT; ++i) {
        channel_state_t ch;
        if (!stimulation_get_channel(LOG_CHANNEL, &ch) || ch.status != CH_RUNNING) {
            return false;
        }

        int16_t raw;
        if (!ina237_read_vshunt_raw(&raw)) {
            st->i2c_ok = false;
            break;
        }

        samples[*count] = raw;
        (*count)++;

        if (*count == 1 || raw < st->raw_min) {
            st->raw_min = raw;
        }
        if (*count == 1 || raw > st->raw_max) {
            st->raw_max = raw;
        }

        vTaskDelayUntil(&last_wake, sample_period);
    }

    *window_ms = (uint32_t)((esp_timer_get_time() - started) / 1000);
    return true;
}

static void collect_positive_candidates(const int16_t *samples, int count, log_stats_t *st)
{
    st->threshold_raw = LOG_ZERO_RAW;
    st->spike_raw = LOG_SPIKE_RAW;

    for (int i = 0; i < count; ++i) {
        int32_t centered_raw = (int32_t)samples[i] - st->zero_raw;

        if (centered_raw > st->spike_raw) {
            st->ignored_spike++;
        } else if (centered_raw > st->threshold_raw) {
            s_positive_raw[st->positive_candidates] = centered_raw;
            st->positive_candidates++;
        } else if (centered_raw < -st->threshold_raw) {
            st->ignored_negative++;
        } else {
            st->ignored_near_zero++;
        }
    }
}

static void average_positive_candidates(log_stats_t *st)
{
    if (st->positive_candidates < LOG_MIN_POSITIVE) {
        st->ignored_sparse = st->positive_candidates;
        return;
    }

    qsort(s_positive_raw, st->positive_candidates, sizeof(s_positive_raw[0]), compare_i32);

    int32_t reference = s_positive_raw[(st->positive_candidates - 1) / 2];
    st->outlier_raw = reference * LOG_OUTLIER_MULT + LOG_ZERO_RAW;
    if (st->outlier_raw > st->spike_raw) {
        st->outlier_raw = st->spike_raw;
    }

    int usable = st->positive_candidates;
    while (usable > 0 && s_positive_raw[usable - 1] > st->outlier_raw) {
        usable--;
        st->ignored_outlier++;
    }

    if (usable < LOG_MIN_POSITIVE) {
        st->ignored_sparse += usable;
        return;
    }

    int trim = (usable * LOG_TRIM_PERCENT) / 100;
    if (usable < 10 || trim * 2 >= usable) {
        trim = 0;
    }

    int first = trim;
    int last = usable - trim;
    st->ignored_trimmed = trim * 2;

    for (int i = first; i < last; ++i) {
        add_positive_sample(st, s_positive_raw[i]);
    }
}

static void classify_samples(int16_t *samples, int count, log_stats_t *st)
{
    st->zero_raw = median_raw(samples, count);
    collect_positive_candidates(samples, count, st);
    average_positive_candidates(st);
}

static bool collect(log_stats_t *st, uint32_t *window_ms)
{
    int count = 0;

    *st = (log_stats_t){
        .i2c_ok = true,
    };

    if (!collect_raw(s_raw_samples, &count, st, window_ms)) {
        return false;
    }
    if (!st->i2c_ok || count == 0) {
        return true;
    }

    classify_samples(s_raw_samples, count, st);
    return true;
}

static void report(const channel_state_t *ch, const log_stats_t *st, uint32_t window_ms)
{
    bool  hit = st->valid > 0;
    float avg = hit ? st->total_current / (float)st->valid : 0.0f;
    float min = hit ? st->min_current : 0.0f;
    float max = hit ? st->max_current : 0.0f;
    int32_t pos_min = hit ? st->pos_raw_min : 0;
    int32_t pos_max = hit ? st->pos_raw_max : 0;

    ESP_LOGI(TAG,
        "INA237 stim ch=%u int=%u f=%u pw=%u raw=%d..%d zero=%d pos_raw=%ld..%ld thr=%ld spike=%ld out=%ld",
        LOG_CHANNEL, ch->intensity, ch->frequency_hz, ch->pulse_width_us,
        st->raw_min, st->raw_max, st->zero_raw,
        (long)pos_min, (long)pos_max, (long)st->threshold_raw, (long)st->spike_raw,
        (long)st->outlier_raw);

    ESP_LOGI(TAG,
        "  positive current avg=%.3f min=%.3f max=%.3f mA  vshunt=%.3f..%.3f mV",
        avg * 1e3f, min * 1e3f, max * 1e3f,
        raw_to_mv(pos_min), raw_to_mv(pos_max));

    ESP_LOGI(TAG,
        "  samples pos=%d cand=%d neg=%d near_zero=%d spike=%d outlier=%d sparse=%d trim=%d/%d win=%lums",
        st->valid, st->positive_candidates, st->ignored_negative, st->ignored_near_zero,
        st->ignored_spike, st->ignored_outlier, st->ignored_sparse, st->ignored_trimmed,
        LOG_SAMPLE_COUNT,
        (unsigned long)window_ms);
}

static void log_task(void *arg)
{
    (void)arg;
    for (;;) {
        channel_state_t st;
        if (!stimulation_get_channel(LOG_CHANNEL, &st) || st.status != CH_RUNNING) {
            if (s_fast_mode && log_acquire_ina()) {
                set_fast_mode(false);
                log_release_ina();
            }
            vTaskDelay(pdMS_TO_TICKS(LOG_IDLE_POLL_MS));
            continue;
        }

        if (!log_acquire_ina()) {
            vTaskDelay(pdMS_TO_TICKS(LOG_IDLE_POLL_MS));
            continue;
        }

        if (!ensure_ina() || !set_fast_mode(true)) {
            log_release_ina();
            ESP_LOGW(TAG, "INA237 unavailable");
            vTaskDelay(pdMS_TO_TICKS(LOG_IDLE_POLL_MS));
            continue;
        }

        log_stats_t stats;
        uint32_t        window_ms;
        bool            completed = collect(&stats, &window_ms);
        log_release_ina();

        if (!completed) {
            continue;
        }
        if (!stats.i2c_ok) {
            ESP_LOGW(TAG, "I2C read failed");
            continue;
        }
        report(&st, &stats, window_ms);
    }
}

void log_start(void)
{
    s_ina_lock = xSemaphoreCreateMutex();
    xTaskCreatePinnedToCore(log_task, "curlog", LOG_TASK_STACK_SIZE, NULL,
        LOG_TASK_PRIORITY, NULL, LOG_TASK_CORE);
}
