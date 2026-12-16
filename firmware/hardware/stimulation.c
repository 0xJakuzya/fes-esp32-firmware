#include "stimulation.h"
#include <stddef.h>

#ifndef FES_STIMULATION_MODEL_ONLY
#include "driver/gptimer.h"
#include "esp_attr.h"
#include "init.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static channel_state_t s_params[FES_CHANNEL_COUNT];
static uint16_t s_current_limits[FES_CHANNEL_COUNT];
static SemaphoreHandle_t s_mutex;
static SemaphoreHandle_t s_control_mutex;
static bool s_limits_set;
static stim_dispatch_t s_dispatch;
static TaskHandle_t s_phase_task;
static gptimer_handle_t s_phase_timer;

enum { PHASE_TIMER_LEAD_US = 30 };

static void stimulation_mark_stopped_locked(void) {
    for (uint8_t i = 0; i < FES_CHANNEL_COUNT; ++i) {
        if (s_params[i].status == CH_RUNNING) {
            s_params[i].status = CH_READY;
        }
    }
}

static void stimulation_stop_all_locked(hardware_error_t error) {
    stim_dispatch_stop_all(&s_dispatch);
    hardware_block_outputs(error);
    stimulation_mark_stopped_locked();
}

static void stimulation_stop_late_locked(uint8_t active_mask) {
    if (!hardware_set_outputs(active_mask, 0, 0)) {
        stimulation_stop_all_locked(HARDWARE_ERROR_NONE);
        return;
    }

    for (uint8_t channel = 0; channel < FES_CHANNEL_COUNT; ++channel) {
        if ((active_mask & (1u << channel)) != 0 && s_params[channel].params.current_centi_ma != 0) {
            hardware_error_t error = hardware_set_dac_code(channel, 0);
            if (error != HARDWARE_ERROR_NONE) {
                stimulation_stop_all_locked(error);
                return;
            }
        }
    }
    stimulation_mark_stopped_locked();
}

static bool IRAM_ATTR phase_timer_alarm(gptimer_handle_t timer,
                                        const gptimer_alarm_event_data_t *event, void *arg) {
    (void)timer;
    (void)event;
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR((TaskHandle_t)arg, &woken);
    return woken == pdTRUE;
}

static bool phase_timer_init(gptimer_handle_t *out) {
    const gptimer_config_t config = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,
    };
    gptimer_handle_t timer;
    if (gptimer_new_timer(&config, &timer) != ESP_OK) {
        return false;
    }

    const gptimer_event_callbacks_t callbacks = { .on_alarm = phase_timer_alarm };
    if (gptimer_register_event_callbacks(timer, &callbacks, xTaskGetCurrentTaskHandle()) != ESP_OK ||
        gptimer_enable(timer) != ESP_OK) {
        gptimer_del_timer(timer);
        return false;
    }
    if (gptimer_start(timer) != ESP_OK) {
        gptimer_disable(timer);
        gptimer_del_timer(timer);
        return false;
    }
    *out = timer;
    return true;
}

static bool apply_phase_events(const stim_dispatch_event_t *events, uint8_t count) {
    uint8_t changed = 0;
    uint8_t push = 0;
    uint8_t pull = 0;
    for (uint8_t i = 0; i < count; ++i) {
        uint8_t bit = (uint8_t)(1u << events[i].channel);
        switch (events[i].action) {
            case STIM_ACTION_PUSH:
                push |= bit;
                changed |= bit;
                break;
            case STIM_ACTION_PULL:
                pull |= bit;
                changed |= bit;
                break;
            case STIM_ACTION_OFF:
                changed |= bit;
                break;
            default:
                // Уставка ЦАП удерживается до STOP.
                break;
        }
    }
    return changed == 0 || hardware_set_outputs(changed, push, pull);
}

static bool phase_task_step(gptimer_handle_t timer) {
    uint64_t deadline;
    if (!stim_dispatch_next_deadline(&s_dispatch, &deadline)) {
        return true;
    }

    uint64_t now;
    if (gptimer_get_raw_count(timer, &now) != ESP_OK) {
        stimulation_stop_all_locked(HARDWARE_ERROR_NONE);
        return true;
    }
    if (deadline > now && deadline - now > PHASE_TIMER_LEAD_US) {
        const gptimer_alarm_config_t alarm = { .alarm_count = deadline - PHASE_TIMER_LEAD_US };
        if (gptimer_set_alarm_action(timer, &alarm) != ESP_OK ||
            gptimer_get_raw_count(timer, &now) != ESP_OK) {
            stimulation_stop_all_locked(HARDWARE_ERROR_NONE);
            return true;
        }
        return now < alarm.alarm_count;
    }

    while (now < deadline) {
        if (gptimer_get_raw_count(timer, &now) != ESP_OK) {
            stimulation_stop_all_locked(HARDWARE_ERROR_NONE);
            return true;
        }
    }

    stim_dispatch_event_t events[FES_CHANNEL_COUNT];
    uint8_t count;
    const uint8_t active_mask = s_dispatch.active_mask;
    stim_dispatch_result_t result = stim_dispatch_collect(&s_dispatch, now, events, &count);
    if (result == STIM_DISPATCH_LATE) {
        // stimulation_stop_all_locked(HARDWARE_ERROR_NONE); // Временно для теста STIM_EN.
        stimulation_stop_late_locked(active_mask);
        return true;
    }
    if (result == STIM_DISPATCH_ERROR || !apply_phase_events(events, count)) {
        stimulation_stop_all_locked(HARDWARE_ERROR_NONE);
        return true;
    }
    return false;
}

static void phase_task(void *arg) {
    (void)arg;
    gptimer_handle_t timer = NULL;
    if (!phase_timer_init(&timer)) {
        vTaskDelete(NULL);
        return;
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_phase_timer = timer;
    xSemaphoreGive(s_mutex);

    for (;;) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        bool wait = phase_task_step(timer);
        xSemaphoreGive(s_mutex);
        if (wait) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        }
    }
}

void stimulation_init(void) {
    if (s_mutex != NULL) {
        return;
    }

    s_mutex = xSemaphoreCreateMutex();

    if (s_mutex == NULL) {
        return;
    }
    s_control_mutex = xSemaphoreCreateMutex();
    if (s_control_mutex == NULL) {
        vSemaphoreDelete(s_mutex);
        s_mutex = NULL;
        return;
    }

    for (uint8_t i = 0; i < FES_CHANNEL_COUNT; ++i) {
        s_params[i] = (channel_state_t) {
            .params = {
                .current_centi_ma = 0,
                .frequency_hz = FES_DEFAULT_FREQUENCY_HZ,
                .phase_width_us = FES_DEFAULT_PHASE_WIDTH_US,
            },
            .status = CH_DISABLED,
        };
        s_current_limits[i] = FES_SPEC_MAX_CURRENT_CENTI_MA;
    }
    s_limits_set = false;
    (void)xTaskCreatePinnedToCore(phase_task, "stim_phases", 4096, NULL, 10, &s_phase_task, 1);
}

bool stimulation_start_channel(uint8_t channel) {
    if (channel >= FES_CHANNEL_COUNT || s_mutex == NULL) {
        return false;
    }

    xSemaphoreTake(s_control_mutex, portMAX_DELAY);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    channel_state_t *state = &s_params[channel];
    const uint16_t current = state->params.current_centi_ma;
    bool allowed = s_phase_timer != NULL && state->status == CH_READY &&
        (hardware_is_ready() || hardware_rearm_outputs());
    if (!allowed) {
        xSemaphoreGive(s_mutex);
        xSemaphoreGive(s_control_mutex);
        return false;
    }

    if (current != 0) {
        // Пока ЦАП получает уставку, исполнитель продолжает переключать остальные каналы.
        uint32_t generation = s_dispatch.generation;
        xSemaphoreGive(s_mutex);
        hardware_error_t error = hardware_set_dac_code(channel, stim_current_to_dac_code(current));
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        bool cancelled = generation != s_dispatch.generation;
        bool ready = hardware_is_ready();
        if (cancelled && ready && error == HARDWARE_ERROR_NONE) {
            // Опоздание могло отменить START, пока ЦАП получал уставку.
            error = hardware_set_dac_code(channel, 0);
        }
        if (cancelled || !ready || error != HARDWARE_ERROR_NONE) {
            if (!ready || error != HARDWARE_ERROR_NONE) {
                stimulation_stop_all_locked(error);
            }
            xSemaphoreGive(s_mutex);
            xSemaphoreGive(s_control_mutex);
            return false;
        }
    }

    uint64_t now;
    bool started = gptimer_get_raw_count(s_phase_timer, &now) == ESP_OK &&
        stim_dispatch_start(&s_dispatch, channel, state->params.frequency_hz,
                            state->params.phase_width_us, now);
    if (started) {
        state->status = CH_RUNNING;
        xTaskNotifyGive(s_phase_task);
    } else {
        stimulation_stop_all_locked(HARDWARE_ERROR_NONE);
    }
    xSemaphoreGive(s_mutex);
    xSemaphoreGive(s_control_mutex);
    return started;
}

bool stimulation_stop_channel(uint8_t channel) {
    if (channel >= FES_CHANNEL_COUNT || s_mutex == NULL) {
        return false;
    }

    xSemaphoreTake(s_control_mutex, portMAX_DELAY);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool stopped = true;
    if (s_params[channel].status == CH_RUNNING) {
        stim_dispatch_stop_channel(&s_dispatch, channel);
        stopped = hardware_set_outputs((uint8_t)(1u << channel), 0, 0);
        if (stopped) {
            s_params[channel].status = CH_READY;
        } else {
            stimulation_stop_all_locked(HARDWARE_ERROR_NONE);
        }
        xTaskNotifyGive(s_phase_task);
        if (stopped && s_params[channel].params.current_centi_ma != 0) {
            xSemaphoreGive(s_mutex);
            hardware_error_t error = hardware_set_dac_code(channel, 0);
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            if (error != HARDWARE_ERROR_NONE) {
                stimulation_stop_all_locked(error);
                stopped = false;
            }
        }
    }
    xSemaphoreGive(s_mutex);
    xSemaphoreGive(s_control_mutex);
    return stopped;
}

void stimulation_stop_all(void) {
    if (s_mutex == NULL) {
        hardware_block_outputs(HARDWARE_ERROR_NONE);
        return;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    stimulation_stop_all_locked(HARDWARE_ERROR_NONE);
    if (s_phase_timer != NULL) {
        xTaskNotifyGive(s_phase_task);
    }
    xSemaphoreGive(s_mutex);
}

bool stimulation_is_busy(void) {
    if (s_mutex == NULL) {
        return false;
    }

    bool busy = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (uint8_t i = 0; i < FES_CHANNEL_COUNT; ++i) {
        if (s_params[i].status == CH_RUNNING) {
            busy = true;
            break;
        }
    }
    xSemaphoreGive(s_mutex);
    return busy;
}

bool stimulation_get_channel(uint8_t channel, channel_state_t *out) {
    if (channel >= FES_CHANNEL_COUNT || out == NULL || s_mutex == NULL) {
        return false;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    *out = s_params[channel];
    xSemaphoreGive(s_mutex);
    return true;
}


bool stimulation_set_current_limits(const uint16_t limits[FES_CHANNEL_COUNT]) {
    if (limits == NULL || s_mutex == NULL || !hardware_is_ready()) {
        return false;
    }

    for (uint8_t i = 0; i < FES_CHANNEL_COUNT; ++i) {
        if (limits[i] > FES_SPEC_MAX_CURRENT_CENTI_MA) {
            return false;
        }
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_limits_set) {
        xSemaphoreGive(s_mutex);
        return false;
    }

    for (uint8_t i = 0; i < FES_CHANNEL_COUNT; ++i) {
        if (s_params[i].params.current_centi_ma != 0 ||
            s_params[i].status == CH_RUNNING) {
            xSemaphoreGive(s_mutex);
            return false;
        }
    }
    for (uint8_t i = 0; i < FES_CHANNEL_COUNT; ++i) {
        s_current_limits[i] = limits[i];
    }
    s_limits_set = true;
    xSemaphoreGive(s_mutex);
    return true;
}

bool stimulation_set_channel_params(uint8_t channel, const channel_params_t *params) {
    if (channel >= FES_CHANNEL_COUNT || params == NULL || s_mutex == NULL ||
        params->current_centi_ma > FES_SPEC_MAX_CURRENT_CENTI_MA) {
        return false;
    }

    stim_sequence_t candidate;
    if (!stim_sequence_start(&candidate, params->frequency_hz,
                             params->phase_width_us, 0, 0)) {
        return false;
    }

    xSemaphoreTake(s_control_mutex, portMAX_DELAY);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_params[channel].status == CH_RUNNING ||
        params->current_centi_ma > s_current_limits[channel]) {
        xSemaphoreGive(s_mutex);
        xSemaphoreGive(s_control_mutex);
        return false;
    }

    s_params[channel].params = *params;
    s_params[channel].status = CH_READY;
    xSemaphoreGive(s_mutex);
    xSemaphoreGive(s_control_mutex);
    return true;
}

#endif // FES_STIMULATION_MODEL_ONLY

uint16_t stim_current_to_dac_code(uint16_t current_centi_ma) {
    // 0,01 мА × 2 Ом × (40 кОм + 3,3 кОм) / 3,3 кОм при 1 мВ/код.
    return (uint16_t)(((uint32_t)current_centi_ma * 866u + 1650u) / 3300u);
}

static uint64_t stim_sequence_push_at(const stim_sequence_t *sequence) {
    return sequence->first_push_us +
        ((uint64_t)sequence->cycle * 1000000u) / sequence->frequency_hz;
}

bool stim_sequence_start(stim_sequence_t *sequence, uint8_t frequency_hz, uint16_t phase_width_us, uint64_t now_us, uint32_t generation) {
    if (sequence == NULL || frequency_hz < FES_FREQUENCY_MIN_HZ || frequency_hz > FES_FREQUENCY_MAX_HZ ||
        phase_width_us < FES_PHASE_WIDTH_MIN_US || phase_width_us > FES_PHASE_WIDTH_MAX_US || now_us > UINT64_MAX - 1000000u) {
        return false;
    }

    const uint32_t period_us = 1000000u / frequency_hz;

    if (2u * phase_width_us + STIM_SEQUENCE_GAP_US + STIM_SEQUENCE_ARM_US > period_us) {
        return false;
    }

    *sequence = (stim_sequence_t) {
        .phase = STIM_S1_ARM,
        .frequency_hz = frequency_hz,
        .phase_width_us = phase_width_us,
        .first_push_us = now_us + STIM_SEQUENCE_ARM_US,
        .next_push_us = now_us + STIM_SEQUENCE_ARM_US,
        .deadline_us = now_us + STIM_SEQUENCE_ARM_US,
        .generation = generation,
    };
    return true;
}

stim_sequence_result_t stim_sequence_advance(stim_sequence_t *sequence, uint64_t now_us, stim_sequence_action_t *action) {
    if (sequence == NULL || action == NULL || sequence->phase == STIM_S0_IDLE_SAFE) {
        return STIM_SEQUENCE_INVALID;
    }

    *action = STIM_ACTION_NONE;

    if (now_us < sequence->deadline_us) {
        return STIM_SEQUENCE_WAIT;
    }
    
    if (now_us - sequence->deadline_us > STIM_SEQUENCE_LATE_US) {
        stim_sequence_stop(sequence);
        return STIM_SEQUENCE_LATE;
    }

    switch (sequence->phase) {
        case STIM_S1_ARM:
            sequence->phase = STIM_S2_PUSH;
            sequence->deadline_us = sequence->next_push_us + sequence->phase_width_us;
            *action = STIM_ACTION_PUSH;
            break;

        case STIM_S2_PUSH:
            sequence->phase = STIM_S3_GAP;
            sequence->deadline_us += STIM_SEQUENCE_GAP_US;
            *action = STIM_ACTION_OFF;
            break;

        case STIM_S3_GAP:
            sequence->phase = STIM_S4_PULL;
            sequence->deadline_us += sequence->phase_width_us;
            *action = STIM_ACTION_PULL;
            break;

        case STIM_S4_PULL: {
            if (sequence->cycle >= UINT64_MAX / 1000000u) {
                stim_sequence_stop(sequence);
                return STIM_SEQUENCE_INVALID;
            }
            sequence->phase = STIM_S5_HOLD;
            sequence->cycle++;
            sequence->next_push_us = stim_sequence_push_at(sequence);
            if (sequence->next_push_us < sequence->first_push_us) {
                stim_sequence_stop(sequence);
                return STIM_SEQUENCE_INVALID;
            }
            const uint64_t next_arm_us = sequence->next_push_us - STIM_SEQUENCE_ARM_US;
            const uint64_t disarm_us = sequence->deadline_us + STIM_SEQUENCE_DISARM_US;
            sequence->deadline_us = next_arm_us < disarm_us ? next_arm_us : disarm_us;
            *action = STIM_ACTION_OFF;
            break;
        }

        case STIM_S5_HOLD:
            if (sequence->deadline_us == sequence->next_push_us - STIM_SEQUENCE_ARM_US) {
                sequence->phase = STIM_S1_ARM;
                sequence->deadline_us = sequence->next_push_us;
            } else {
                sequence->phase = STIM_S6_DISARM;
                sequence->deadline_us = sequence->next_push_us - STIM_SEQUENCE_ARM_US;
                *action = STIM_ACTION_DAC_ZERO;
            }
            break;

        case STIM_S6_DISARM:
            sequence->phase = STIM_S1_ARM;
            sequence->deadline_us = sequence->next_push_us;
            *action = STIM_ACTION_DAC_SET;
            break;

        default:
            stim_sequence_stop(sequence);
            return STIM_SEQUENCE_INVALID;
    }

    return STIM_SEQUENCE_EVENT;
}

void stim_sequence_stop(stim_sequence_t *sequence) {
    if (sequence != NULL) {
        sequence->phase = STIM_S0_IDLE_SAFE;
        sequence->deadline_us = 0;
        sequence->next_push_us = 0;
        sequence->generation++;
    }
}

bool stim_sequence_dac_ready(stim_sequence_t *sequence, uint64_t completed_us) {
    if (sequence == NULL || sequence->phase != STIM_S1_ARM || completed_us > UINT64_MAX - STIM_SEQUENCE_ARM_US) {
        return false;
    }

    const uint64_t target = completed_us + STIM_SEQUENCE_ARM_US;

    if (target > sequence->first_push_us) {
        const uint64_t elapsed = target - sequence->first_push_us;
        
        if (elapsed > (UINT64_MAX - 999999u) / sequence->frequency_hz) {
            stim_sequence_stop(sequence);
            return false;
        }
        
        const uint64_t required_cycle = (elapsed * sequence->frequency_hz + 999999u) / 1000000u;

        if (required_cycle > sequence->cycle) {
            sequence->cycle = required_cycle;
            sequence->next_push_us = stim_sequence_push_at(sequence);
            if (sequence->next_push_us < sequence->first_push_us || sequence->next_push_us < target) {
                stim_sequence_stop(sequence);
                return false;
            }
        }
    }
    sequence->deadline_us = sequence->next_push_us;
    return true;
}

static uint8_t stim_dispatch_priority(stim_sequence_action_t action) {
    switch (action) {
        case STIM_ACTION_OFF:
            return 0;
        case STIM_ACTION_PUSH:
        case STIM_ACTION_PULL:
            return 1;
        case STIM_ACTION_DAC_ZERO:
        case STIM_ACTION_DAC_SET:
            return 2;
        default:
            return 3;
    }
}

bool stim_dispatch_start(stim_dispatch_t *dispatch, uint8_t channel, uint8_t frequency_hz, uint16_t phase_width_us, uint64_t dac_ready_us) {
    if (dispatch == NULL || channel >= STIM_DISPATCH_CHANNELS || (dispatch->active_mask & (1u << channel)) != 0) {
        return false;
    }

    if (!stim_sequence_start(&dispatch->sequence[channel], frequency_hz, phase_width_us, dac_ready_us, dispatch->generation)) {
        return false;
    }
    
    dispatch->active_mask |= (uint8_t)(1u << channel);
    return true;
}

void stim_dispatch_stop_channel(stim_dispatch_t *dispatch, uint8_t channel) {
    if (dispatch == NULL || channel >= STIM_DISPATCH_CHANNELS) {
        return;
    }

    dispatch->active_mask &= (uint8_t)~(1u << channel);
    stim_sequence_stop(&dispatch->sequence[channel]);
}

void stim_dispatch_stop_all(stim_dispatch_t *dispatch) {
    if (dispatch == NULL) {
        return;
    }

    dispatch->generation++;
    dispatch->active_mask = 0;
    
    for (uint8_t channel = 0; channel < STIM_DISPATCH_CHANNELS; ++channel) {
        stim_sequence_stop(&dispatch->sequence[channel]);
    }
}

bool stim_dispatch_next_deadline(const stim_dispatch_t *dispatch, uint64_t *deadline_us) {
    if (dispatch == NULL || deadline_us == NULL || dispatch->active_mask == 0) {
        return false;
    }

    uint64_t earliest = UINT64_MAX;
    
    for (uint8_t channel = 0; channel < STIM_DISPATCH_CHANNELS; ++channel) {
        if ((dispatch->active_mask & (1u << channel)) != 0 && dispatch->sequence[channel].deadline_us < earliest) {
            earliest = dispatch->sequence[channel].deadline_us;
        }
    
    }
    *deadline_us = earliest;
    return true;
}

stim_dispatch_result_t stim_dispatch_collect(stim_dispatch_t *dispatch, uint64_t now_us, stim_dispatch_event_t events[STIM_DISPATCH_CHANNELS], uint8_t *count) {
    if (dispatch == NULL || events == NULL || count == NULL) {
        return STIM_DISPATCH_ERROR;
    }

    *count = 0;
    
    for (uint8_t channel = 0; channel < STIM_DISPATCH_CHANNELS; ++channel) {
        if ((dispatch->active_mask & (1u << channel)) == 0) {
            continue;
        }

        const stim_sequence_t *sequence = &dispatch->sequence[channel];
        
        if (now_us >= sequence->deadline_us && now_us - sequence->deadline_us > STIM_SEQUENCE_LATE_US) {
            stim_dispatch_stop_all(dispatch);
            return STIM_DISPATCH_LATE;
        }
    }

    for (uint8_t channel = 0; channel < STIM_DISPATCH_CHANNELS; ++channel) {
        stim_sequence_t *sequence = &dispatch->sequence[channel];
        
        if ((dispatch->active_mask & (1u << channel)) == 0 || now_us < sequence->deadline_us) {
            continue;
        }

        const uint64_t scheduled = sequence->deadline_us;
        stim_sequence_action_t action;

        if (stim_sequence_advance(sequence, now_us, &action) != STIM_SEQUENCE_EVENT) {
            stim_dispatch_stop_all(dispatch);
            *count = 0;
            return STIM_DISPATCH_ERROR;
        }

        stim_dispatch_event_t event = {
            .channel = channel,
            .action = action,
            .scheduled_us = scheduled,
            .generation = dispatch->generation,
        };

        const uint8_t priority = stim_dispatch_priority(action);
        uint8_t insert_at = *count;

        while (insert_at > 0 && stim_dispatch_priority(events[insert_at - 1].action) > priority) {
            events[insert_at] = events[insert_at - 1];
            insert_at--;
        }

        events[insert_at] = event;
        (*count)++;
    }

    return *count == 0 ? STIM_DISPATCH_WAIT : STIM_DISPATCH_EVENTS;
}

bool stim_dispatch_dac_ready(stim_dispatch_t *dispatch, uint8_t channel, uint32_t generation, uint64_t completed_us)
{
    if (dispatch == NULL || channel >= STIM_DISPATCH_CHANNELS || (dispatch->active_mask & (1u << channel)) == 0 ||
        generation != dispatch->generation || dispatch->sequence[channel].generation != generation) {
        return false;
    }
    
    return stim_sequence_dac_ready(&dispatch->sequence[channel], completed_us);
}
