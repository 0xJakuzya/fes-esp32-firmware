#ifndef STIMULATION_H
#define STIMULATION_H

#include <stdbool.h>
#include <stdint.h>

#define FES_CHANNEL_COUNT           8
#define FES_SPEC_MAX_CURRENT_CENTI_MA 8000
#define FES_FREQUENCY_MIN_HZ        1
#define FES_FREQUENCY_MAX_HZ        100
#define FES_PHASE_WIDTH_MIN_US      100
#define FES_PHASE_WIDTH_MAX_US      300
#define FES_MAX_INTERPHASE_GAP_US   200

#define FES_DEFAULT_FREQUENCY_HZ    50
#define FES_DEFAULT_PHASE_WIDTH_US  300

#define STIM_SEQUENCE_ARM_US       200u
#define STIM_SEQUENCE_GAP_US       200u
#define STIM_SEQUENCE_DISARM_US  20000u
#define STIM_SEQUENCE_LATE_US       10u
#define STIM_DISPATCH_CHANNELS FES_CHANNEL_COUNT

typedef enum {
    STIM_S0_IDLE_SAFE = 0,
    STIM_S1_ARM,
    STIM_S2_PUSH,
    STIM_S3_GAP,
    STIM_S4_PULL,
    STIM_S5_HOLD,
    STIM_S6_DISARM,
} stim_sequence_phase_t;

typedef enum {
    STIM_ACTION_NONE = 0,
    STIM_ACTION_OFF,
    STIM_ACTION_PUSH,
    STIM_ACTION_PULL,
    STIM_ACTION_DAC_SET,
    STIM_ACTION_DAC_ZERO,
} stim_sequence_action_t;

typedef enum {
    STIM_SEQUENCE_WAIT = 0,
    STIM_SEQUENCE_EVENT,
    STIM_SEQUENCE_LATE,
    STIM_SEQUENCE_INVALID,
} stim_sequence_result_t;

typedef struct {
    stim_sequence_phase_t phase;
    uint8_t frequency_hz;
    uint16_t phase_width_us;
    uint64_t cycle;
    uint64_t first_push_us;
    uint64_t next_push_us;
    uint64_t deadline_us;
    uint32_t generation;
} stim_sequence_t;

typedef struct {
    uint8_t channel;
    stim_sequence_action_t action;
    uint64_t scheduled_us;
    uint32_t generation;
} stim_dispatch_event_t;

typedef struct {
    stim_sequence_t sequence[STIM_DISPATCH_CHANNELS];
    uint32_t generation;
    uint8_t active_mask;
} stim_dispatch_t;

typedef enum {
    STIM_DISPATCH_WAIT = 0,
    STIM_DISPATCH_EVENTS,
    STIM_DISPATCH_LATE,
    STIM_DISPATCH_ERROR,
} stim_dispatch_result_t;

typedef enum {
    CH_DISABLED = 0x00,
    CH_READY = 0x01,
    CH_RUNNING = 0x02,
} channel_status_t;

typedef struct {
    uint16_t current_centi_ma;
    uint8_t  frequency_hz;
    uint16_t phase_width_us;
} channel_params_t;

typedef struct {
    channel_params_t params;
    channel_status_t status;
} channel_state_t;

void stimulation_init(void);
bool stimulation_set_current_limits(const uint16_t limits[FES_CHANNEL_COUNT]);
bool stimulation_set_channel_params(uint8_t channel, const channel_params_t *params);
bool stimulation_get_channel(uint8_t channel, channel_state_t *out);
bool stimulation_start_channel(uint8_t channel);
bool stimulation_stop_channel(uint8_t channel);
void stimulation_stop_all(void);
bool stimulation_is_busy(void);
bool stim_sequence_start(stim_sequence_t *sequence, uint8_t frequency_hz, uint16_t phase_width_us, uint64_t now_us, uint32_t generation);
uint16_t stim_current_to_dac_code(uint16_t current_centi_ma);
stim_sequence_result_t stim_sequence_advance(stim_sequence_t *sequence, uint64_t now_us, stim_sequence_action_t *action);
bool stim_sequence_dac_ready(stim_sequence_t *sequence, uint64_t completed_us);
void stim_sequence_stop(stim_sequence_t *sequence);
bool stim_dispatch_start(stim_dispatch_t *dispatch, uint8_t channel, uint8_t frequency_hz, uint16_t phase_width_us, uint64_t dac_ready_us);
void stim_dispatch_stop_channel(stim_dispatch_t *dispatch, uint8_t channel);
void stim_dispatch_stop_all(stim_dispatch_t *dispatch);
bool stim_dispatch_next_deadline(const stim_dispatch_t *dispatch, uint64_t *deadline_us);
stim_dispatch_result_t stim_dispatch_collect(stim_dispatch_t *dispatch, uint64_t now_us, stim_dispatch_event_t events[STIM_DISPATCH_CHANNELS], uint8_t *count);
bool stim_dispatch_dac_ready(stim_dispatch_t *dispatch, uint8_t channel, uint32_t generation, uint64_t completed_us);

#endif
