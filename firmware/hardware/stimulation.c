#include "stimulation.h"
#include "pulse.h"
#include "pca9685.h"
#include "utils.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"

static channel_state_t s_params[FES_CHANNEL_COUNT];
static runtime_t       s_runtime[FES_CHANNEL_COUNT];
static SemaphoreHandle_t           s_mutex;
static volatile bool               s_impedance_active;
static volatile uint8_t            s_impedance_channel = FES_CHANNEL_COUNT;
static bool                        s_impedance_restore_running;

bool stimulation_start_channel(uint8_t channel)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_params[channel].status == CH_DISABLED) {
        xSemaphoreGive(s_mutex);
        return false;
    }
    s_params[channel].status = CH_RUNNING;
    xSemaphoreGive(s_mutex);
    return true;
}

bool stimulation_stop_channel(uint8_t channel)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_params[channel].status == CH_RUNNING) s_params[channel].status = CH_READY;
    xSemaphoreGive(s_mutex);
    return true;
}

bool stimulation_get_channel(uint8_t channel, channel_state_t *out)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    *out = s_params[channel];
    xSemaphoreGive(s_mutex);
    return true;
}

void stimulation_stop_all(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; i < FES_CHANNEL_COUNT; ++i) {
        if (s_params[i].status == CH_RUNNING) s_params[i].status = CH_READY;
    }
    // Do not allow an in-progress impedance measurement to resume a channel
    // that was running before the emergency stop.
    s_impedance_restore_running = false;
    xSemaphoreGive(s_mutex);
}

bool stimulation_is_busy(void)
{
    bool busy = false;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_impedance_active) {
        busy = true;
    } else {
        for (int i = 0; i < FES_CHANNEL_COUNT; ++i) {
            if (s_params[i].status == CH_RUNNING) {
                busy = true;
                break;
            }
        }
    }
    xSemaphoreGive(s_mutex);

    return busy;
}

bool stimulation_set_param(uint8_t channel, param_t param, uint16_t value)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    switch (param) {
    case INTENSITY:
        s_params[channel].intensity = clamp_u16(value, FES_INTENSITY_MIN, FES_INTENSITY_MAX);
        if (s_params[channel].intensity == 0) s_params[channel].status = CH_DISABLED;
        else if (s_params[channel].status == CH_DISABLED) s_params[channel].status = CH_READY;
        break;

    case FREQUENCY:
        s_params[channel].frequency_hz = (uint8_t)clamp_u16(value, FES_FREQUENCY_MIN_HZ, FES_FREQUENCY_MAX_HZ);
        break;

    case PULSE_WIDTH:
        s_params[channel].pulse_width_us = clamp_u16(value, FES_PULSE_WIDTH_MIN_US, FES_PULSE_WIDTH_MAX_US);
        break;

    default:
        xSemaphoreGive(s_mutex);
        return false;
    }

    xSemaphoreGive(s_mutex);
    return true;
}

bool stimulation_impedance_begin(uint8_t channel)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_impedance_active || s_params[channel].status == CH_DISABLED) {
        xSemaphoreGive(s_mutex);
        return false;
    }
    s_impedance_restore_running = s_params[channel].status == CH_RUNNING;
    if (s_impedance_restore_running) {
        s_params[channel].status = CH_READY;
    }
    s_impedance_channel = channel;
    s_impedance_active = true;
    xSemaphoreGive(s_mutex);
    pca9685_set_off(FES_CH_IN1(channel));
    pca9685_set_off(FES_CH_IN2(channel));
    vTaskDelay(pdMS_TO_TICKS(20));
    return true;
}

void stimulation_impedance_end(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_impedance_restore_running
        && s_impedance_channel < FES_CHANNEL_COUNT
        && s_params[s_impedance_channel].status == CH_READY) {
        s_params[s_impedance_channel].status = CH_RUNNING;
    }
    s_impedance_restore_running = false;
    s_impedance_channel = FES_CHANNEL_COUNT;
    s_impedance_active = false;
    xSemaphoreGive(s_mutex);
}
static void stimulation_task(void *arg)
{
    (void)arg;

    pca9685_init();
    esp_task_wdt_add(NULL);

    for (;;) {
        esp_task_wdt_reset();

        xSemaphoreTake(s_mutex, portMAX_DELAY);

        uint8_t paused_channel = s_impedance_active
            ? s_impedance_channel
            : FES_CHANNEL_COUNT;

        for (int i = 0; i < FES_CHANNEL_COUNT; ++i) {
            s_runtime[i].intensity = s_params[i].intensity;
            s_runtime[i].frequency_hz = s_params[i].frequency_hz;
            s_runtime[i].pulse_width_us = s_params[i].pulse_width_us;
            s_runtime[i].status = s_params[i].status;
        }

        xSemaphoreGive(s_mutex);

        int64_t now = esp_timer_get_time();

        for (int i = 0; i < FES_CHANNEL_COUNT; ++i) {
            if (i != paused_channel) {
                pulse_service_channel(&s_runtime[i], now);
            }
        }

        vTaskDelay(1);
    }
}

void stimulation_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    int64_t now = esp_timer_get_time();

    for (int i = 0; i < FES_CHANNEL_COUNT; ++i) {
        s_params[i] = (channel_state_t) {
            .frequency_hz = FES_DEFAULT_FREQUENCY_HZ,
            .pulse_width_us = FES_DEFAULT_PULSE_WIDTH_US,
            .status = CH_DISABLED,
        };

        s_runtime[i] = (runtime_t) {
            .in1 = FES_CH_IN1(i),
            .in2 = FES_CH_IN2(i),
            .period_start_us = now,
            .current_phase = PULSE_PHASE_OFF,
        };
    }

    xTaskCreatePinnedToCore(
        stimulation_task, "stim", FES_TASK_STACK_SIZE, NULL,
        FES_TASK_PRIORITY, NULL, FES_TASK_CORE
    );
}
