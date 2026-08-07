#include "pulse.h"
#include "pca9685.h"

#define PHASE_OFF   (-2)
#define PHASE_RESET (-1)

static uint16_t intensity_to_pwm(uint16_t intensity)
{
    return (uint16_t)(((uint32_t)intensity * PCA9685_PWM_MAX) / FES_INTENSITY_MAX);
}

static uint32_t effective_pulse_width(uint32_t pulse_width, uint32_t dead_time,
    uint32_t period)
{
    if (2 * pulse_width + 2 * dead_time > period) {
        return (period - 2 * dead_time) / 2;
    }

    return pulse_width;
}

static int compute_phase(int64_t elapsed, uint32_t pulse_width, uint32_t dead_time)
{
    if (elapsed < (int64_t)pulse_width) {
        return 0;
    }
    if (elapsed < (int64_t)pulse_width + dead_time) {
        return 1;
    }
    if (elapsed < (int64_t)2 * pulse_width + dead_time) {
        return 2;
    }
    if (elapsed < (int64_t)2 * pulse_width + 2 * dead_time) {
        return 3;
    }

    return 4;
}

static void set_outputs(runtime_t *c,
    uint16_t in1_on, uint16_t in1_off,
    uint16_t in2_on, uint16_t in2_off)
{
    pca9685_set_pair(c->in1, in1_on, in1_off, in2_on, in2_off);
}

static void drive_counts(uint16_t drive_pwm, uint16_t *on, uint16_t *off)
{
    if (drive_pwm == 0) {
        *on = PCA9685_FULL_BIT;
        *off = 0;
    } else if (drive_pwm >= PCA9685_PWM_MAX) {
        *on = 0;
        *off = 0;
    } else {
        *on = 0;
        *off = PCA9685_PWM_CYCLE - drive_pwm;
    }
}

static void set_brake(runtime_t *c)
{
    set_outputs(c, PCA9685_FULL_BIT, 0, PCA9685_FULL_BIT, 0);
}

static void set_off(runtime_t *c)
{
    set_outputs(c, 0, PCA9685_FULL_BIT, 0, PCA9685_FULL_BIT);
}

static void set_positive(runtime_t *c, uint16_t drive_pwm)
{
    uint16_t on;
    uint16_t off;

    drive_counts(drive_pwm, &on, &off);
    set_outputs(c, PCA9685_FULL_BIT, 0, on, off);
}

static void set_negative(runtime_t *c, uint16_t drive_pwm)
{
    uint16_t on;
    uint16_t off;

    drive_counts(drive_pwm, &on, &off);
    set_outputs(c, on, off, PCA9685_FULL_BIT, 0);
}

static void apply_phase(runtime_t *c, int phase, uint16_t drive_pwm)
{
    switch (phase) {
    case 0:
        set_positive(c, drive_pwm);
        break;
    case 2:
        set_negative(c, drive_pwm);
        break;
    case 1:
    case 3:
    case 4:
        set_brake(c);
        break;
    default:
        break;
    }
}

void pulse_service_channel(runtime_t *c, int64_t now)
{
    // if not running or no current --> outputs off
    if (c->status != CH_RUNNING || c->intensity == 0) {
        // turn off once
        if (c->current_phase != PHASE_OFF) {
            set_off(c);
            c->current_phase = PHASE_OFF;
        }
        c->period_start_us = now;
        return;
    }

    // period and pulse width
    uint32_t period = FES_PERIOD_BASE_US / c->frequency_hz;
    uint32_t dead   = FES_DEAD_TIME_US;
    uint32_t pw     = effective_pulse_width(c->pulse_width_us, dead, period);

    // time into period + pwm level
    int64_t  elapsed   = now - c->period_start_us;
    uint16_t pwm_value = intensity_to_pwm(c->intensity);

    // apply only on phase change
    int phase = compute_phase(elapsed, pw, dead);
    if (phase != c->current_phase) {
        apply_phase(c, phase, pwm_value);
        c->current_phase = phase;
    }

    // period ended --> restart
    if (elapsed >= (int64_t)period) {
        c->period_start_us = now;
        c->current_phase   = PHASE_RESET;
    }
}
