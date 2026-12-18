#ifndef STIMULATION_H
#define STIMULATION_H

#include <stdbool.h>
#include <stdint.h>

#define FES_CHANNEL_COUNT           8
#define FES_ALL_CHANNELS            0xFF
#define FES_SPEC_MAX_CURRENT_CENTI_MA 8000
#define FES_FREQUENCY_MIN_HZ        1
#define FES_FREQUENCY_MAX_HZ        100
#define FES_PHASE_WIDTH_MIN_US      100
#define FES_PHASE_WIDTH_MAX_US      300

#define FES_DEFAULT_FREQUENCY_HZ    50
#define FES_DEFAULT_PHASE_WIDTH_US  300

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

#ifdef __cplusplus
extern "C" {
#endif

void stimulation_init(void);
bool stimulation_set_current_limits(const uint16_t limits[FES_CHANNEL_COUNT]);
bool stimulation_set_channel_params(uint8_t channel, const channel_params_t *params);
bool stimulation_get_channel(uint8_t channel, channel_state_t *out);
bool stimulation_start_channel(uint8_t channel);
bool stimulation_stop_channel(uint8_t channel);
void stimulation_stop_all(void);
bool stimulation_is_busy(void);

#ifdef __cplusplus
}
#endif

#endif
