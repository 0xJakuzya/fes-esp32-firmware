#include "impedance.h"
#include "log.h"
#include "ina237.h"
#include "pca9685.h"
#include "stimulation.h"
#include "utils.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static bool s_ina_ready;

static int16_t to_microamper(float amps)
{
    return float_to_i16(amps * 1e6f);
}

static bool sweep_channel(uint8_t channel, sweep_t *s)
{
    if (!stimulation_impedance_begin(channel)) {
        return false;
    }

    uint8_t in1 = FES_CH_IN1(channel);
    uint8_t in2 = FES_CH_IN2(channel);

    pca9685_set_pwm(in1, IMPEDANCE_PWM_IN1);
    pca9685_set_pwm(in2, IMPEDANCE_PWM_IN2);

    vTaskDelay(pdMS_TO_TICKS(IMPEDANCE_SETTLE_MS));

    *s = (sweep_t){ .min_current = IMPEDANCE_CURRENT_MAX_A, .i2c_ok = true };

    for (int i = 0; i < IMPEDANCE_SAMPLE_COUNT; ++i) {
        int16_t raw;
        if (!ina237_read_vshunt_raw(&raw)) {
            s->i2c_ok = false;
            break;
        }
        s->last_vshunt = raw;
        float current = ina237_vshunt_raw_to_current(raw);

        if (current > IMPEDANCE_CURRENT_MIN_A && current < IMPEDANCE_CURRENT_MAX_A) {
            s->total_current += current;
            if (current < s->min_current) s->min_current = current;
            if (current > s->max_current) s->max_current = current;
            s->valid++;
        }
        vTaskDelay(pdMS_TO_TICKS(IMPEDANCE_SAMPLE_DELAY_MS));
    }

    pca9685_set_off(in1);
    pca9685_set_off(in2);
    stimulation_impedance_end();
    return true;
}

static uint16_t current_to_ohms(float avg_current)
{
    float voltage = IMPEDANCE_SUPPLY_VOLTAGE * IMPEDANCE_PWM_DUTY;
    float ohms = avg_current > 0.0f ? voltage / avg_current : 0.0f;
    return (uint16_t)(clamp_f32(ohms, 0.0f, (float)IMPEDANCE_MAX_OHMS) + 0.5f);
}

// Измеряет импеданс при уже захваченном доступе к INA237.
static bool measure_locked(uint8_t channel, uint16_t *ohms_out)
{
    if (!s_ina_ready && !ina237_init()) {
        return false;
    }
    s_ina_ready = true;
    sweep_t s;

    if (!sweep_channel(channel, &s)) {
        return false;
    }

    if (!s.i2c_ok || s.valid < IMPEDANCE_MIN_VALID) {
        return false;
    }

    float avg_current = s.total_current / (float)s.valid;

    if (avg_current < IMPEDANCE_OPEN_CIRCUIT_A) {
        return false;
    }

    *ohms_out = current_to_ohms(avg_current);
    return true;
}

bool impedance_measure(uint8_t channel, uint16_t *ohms_out)
{
    if (channel >= FES_CHANNEL_COUNT || ohms_out == NULL) {
        return false;
    }
    if (!log_acquire_ina()) {
        return false;
    }
    bool ok = measure_locked(channel, ohms_out);
    log_release_ina();
    return ok;
}

bool impedance_read_raw(uint8_t channel, impedance_raw_t *out)
{
    if (channel >= FES_CHANNEL_COUNT || out == NULL || !log_acquire_ina()) {
        return false;
    }

    bool ok = false;
    if ((!s_ina_ready && !ina237_init()) || !ina237_read_mfg_id(&out->mfg_id)) {
        log_release_ina();
        return false;
    }
    s_ina_ready = true;

    sweep_t s;
    if (sweep_channel(channel, &s) && s.i2c_ok) {
        float avg = s.valid > 0 ? s.total_current / (float)s.valid : 0.0f;

        out->vshunt_raw = s.last_vshunt;
        out->avg_ua = to_microamper(avg);
        out->min_ua = to_microamper(s.valid > 0 ? s.min_current : 0.0f);
        out->max_ua = to_microamper(s.valid > 0 ? s.max_current : 0.0f);
        out->ohms = current_to_ohms(avg);
        out->valid = (uint8_t)(s.valid > 255 ? 255 : s.valid);
        out->total = (uint8_t)(IMPEDANCE_SAMPLE_COUNT > 255 ? 255 : IMPEDANCE_SAMPLE_COUNT);
        ok = true;
    }

    log_release_ina();
    return ok;
}
