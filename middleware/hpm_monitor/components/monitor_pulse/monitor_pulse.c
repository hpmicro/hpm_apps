/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "monitor_pulse.h"

#include <math.h>
#include <stddef.h>
#include "monitor_kconfig.h"
#include "monitor_profile.h"

#ifndef M_PI
#define M_PI (3.14159265358979323846f)
#endif

#ifndef MONITOR_PULSE_REPORT_FREQ_HZ
#define MONITOR_PULSE_REPORT_FREQ_HZ            (200U)
#endif

#ifndef MONITOR_PULSE_DEFAULT_SAMPLE_PERIOD_S
#define MONITOR_PULSE_DEFAULT_SAMPLE_PERIOD_S   (0.005f)
#endif

#ifndef MONITOR_PULSE_DEFAULT_WIDTH_MS
#define MONITOR_PULSE_DEFAULT_WIDTH_MS          (200.0f)
#endif

#ifndef MONITOR_PULSE_DEFAULT_INTERVAL_MS
#define MONITOR_PULSE_DEFAULT_INTERVAL_MS       (200.0f)
#endif

#ifndef MONITOR_PULSE_DEFAULT_COUNT
#define MONITOR_PULSE_DEFAULT_COUNT             (1U)
#endif

#ifndef MONITOR_PULSE_DEFAULT_SINE_FREQ_HZ
#define MONITOR_PULSE_DEFAULT_SINE_FREQ_HZ      (50.0f)
#endif

#ifndef MONITOR_PULSE_DEFAULT_PRBS_ORDER
#define MONITOR_PULSE_DEFAULT_PRBS_ORDER        (7U)
#endif

#ifndef MONITOR_PULSE_DATA_ATTR
#define MONITOR_PULSE_DATA_ATTR
#endif

/* Weak defaults: user can override to reset application-specific state. */
__attribute__((weak)) void monitor_pulse_on_start(void) {}
__attribute__((weak)) void monitor_pulse_on_finish(void) {}

/* Host-visible channels. */
MONITOR_PULSE_DATA_ATTR float monitor_pulse_command = MONITOR_PULSE_CMD_CONFIG;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_command, MONITOR_PULSE_CH_COMMAND, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_baseline = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_baseline, MONITOR_PULSE_CH_BASELINE, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_disturbance = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_disturbance, MONITOR_PULSE_CH_DISTURBANCE, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_width_ms = MONITOR_PULSE_DEFAULT_WIDTH_MS;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_width_ms, MONITOR_PULSE_CH_WIDTH_MS, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_interval_ms = MONITOR_PULSE_DEFAULT_INTERVAL_MS;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_interval_ms, MONITOR_PULSE_CH_INTERVAL_MS, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_count = (float)MONITOR_PULSE_DEFAULT_COUNT;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_count, MONITOR_PULSE_CH_COUNT, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_auto_restore = 1.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_auto_restore, MONITOR_PULSE_CH_AUTO_RESTORE, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_status = (float)MONITOR_PULSE_STATUS_IDLE;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_status, MONITOR_PULSE_CH_STATUS, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_excitation = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_excitation, MONITOR_PULSE_CH_EXCITATION, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_phase_index = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_phase_index, MONITOR_PULSE_CH_PHASE_INDEX, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_elapsed_ms = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_elapsed_ms, MONITOR_PULSE_CH_ELAPSED_MS, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_waveform = MONITOR_PULSE_WAVEFORM_STEP;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_waveform, MONITOR_PULSE_CH_WAVEFORM, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_sine_freq_hz = MONITOR_PULSE_DEFAULT_SINE_FREQ_HZ;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_sine_freq_hz, MONITOR_PULSE_CH_SINE_FREQ_HZ, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);
MONITOR_PULSE_DATA_ATTR float monitor_pulse_prbs_order = (float)MONITOR_PULSE_DEFAULT_PRBS_ORDER;
MONITOR_DEFINE_GLOBAL_VAR(monitor_pulse_prbs_order, MONITOR_PULSE_CH_PRBS_ORDER, float, MONITOR_PULSE_REPORT_FREQ_HZ, 0);

typedef struct {
    struct {
        bool sample_period_set : 1;
    } flags;
    monitor_pulse_config_t cfg;
    uint32_t command_seq;       /* incremented on every COMMAND write          */
    uint32_t applied_seq;       /* last command seq applied on the RT tick      */
    float last_command;         /* most recent value written to COMMAND channel */
    monitor_pulse_status_t status;
    uint16_t pulse_index;       /* current pulse, 0..count-1                    */
    bool in_pulse;              /* true = inside a pulse window                 */
    float segment_elapsed_ms;   /* time inside the current pulse/interval       */
    float elapsed_ms;           /* time since the sequence started              */
    float excitation;           /* live output                                  */
    float waveform;             /* current waveform type (cached from cfg)      */
    float sine_freq_hz;         /* oscillation / bit-clock frequency             */
    /* PRBS state */
    uint16_t lfsr;              /* LFSR shift register (non-zero seed)          */
    uint16_t prbs_tap_mask;     /* precomputed tap mask for parity feedback     */
    uint8_t  prbs_order;        /* PRBS order n (4-11)                          */
    float    prbs_bit_timer_ms; /* accumulated ms within the current PRBS bit   */
} monitor_pulse_ctx_t;

static monitor_pulse_ctx_t s_pulse;

static void monitor_pulse_publish(void)
{
    monitor_pulse_status = (float)s_pulse.status;
    monitor_pulse_excitation = s_pulse.excitation;
    monitor_pulse_phase_index = (float)s_pulse.pulse_index;
    monitor_pulse_elapsed_ms = s_pulse.elapsed_ms;
}

static void monitor_pulse_sync_cfg_from_vars(void)
{
    s_pulse.cfg.baseline = monitor_pulse_baseline;
    s_pulse.cfg.disturbance = monitor_pulse_disturbance;
    s_pulse.cfg.width_ms = (monitor_pulse_width_ms > 0.0f) ? monitor_pulse_width_ms : MONITOR_PULSE_DEFAULT_WIDTH_MS;
    s_pulse.cfg.interval_ms = (monitor_pulse_interval_ms >= 0.0f) ? monitor_pulse_interval_ms : 0.0f;
    s_pulse.cfg.count = (monitor_pulse_count >= 1.0f) ? (uint16_t)monitor_pulse_count : 1U;
    s_pulse.cfg.auto_restore = monitor_pulse_auto_restore >= 0.5f;
    /* clamp waveform to known values: 0=step, 1=square, 2=sine, 3=triangle, 4=sawtooth, 5=PRBS */
    if (monitor_pulse_waveform >= 5.0f) {
        s_pulse.cfg.waveform = MONITOR_PULSE_WAVEFORM_PRBS;
    } else if (monitor_pulse_waveform >= 4.0f) {
        s_pulse.cfg.waveform = MONITOR_PULSE_WAVEFORM_SAWTOOTH;
    } else if (monitor_pulse_waveform >= 3.0f) {
        s_pulse.cfg.waveform = MONITOR_PULSE_WAVEFORM_TRIANGLE;
    } else if (monitor_pulse_waveform >= 2.0f) {
        s_pulse.cfg.waveform = MONITOR_PULSE_WAVEFORM_SINE;
    } else if (monitor_pulse_waveform >= 1.0f) {
        s_pulse.cfg.waveform = MONITOR_PULSE_WAVEFORM_SQUARE;
    } else {
        s_pulse.cfg.waveform = MONITOR_PULSE_WAVEFORM_STEP;
    }
    s_pulse.cfg.sine_freq_hz = (monitor_pulse_sine_freq_hz > 0.0f) ? monitor_pulse_sine_freq_hz : MONITOR_PULSE_DEFAULT_SINE_FREQ_HZ;
    s_pulse.cfg.prbs_order = (uint8_t)((monitor_pulse_prbs_order >= 4.0f && monitor_pulse_prbs_order <= 11.0f)
                                       ? monitor_pulse_prbs_order : (float)MONITOR_PULSE_DEFAULT_PRBS_ORDER);
}

static void monitor_pulse_stop_if_active(void)
{
    if ((s_pulse.status != MONITOR_PULSE_STATUS_IDLE) ||
        (s_pulse.excitation != s_pulse.cfg.baseline)) {
        monitor_pulse_stop();
    }
}

/* ---- PRBS LFSR helpers -------------------------------------------------- */

static inline uint16_t monitor_pulse_parity_u16(uint16_t val)
{
    val ^= val >> 8;
    val ^= val >> 4;
    val ^= val >> 2;
    val ^= val >> 1;
    return val & 1U;
}

/* Maximal-length LFSR tap masks (Fibonacci, tap positions 1-based MSB→LSB) */
static uint16_t monitor_pulse_prbs_tap_mask(uint8_t order)
{
    static const uint16_t table[12] = {
        0, 0, 0, 0,
        0x000CU, /* n=4: [4,3]        */
        0x0014U, /* n=5: [5,3]        */
        0x0030U, /* n=6: [6,5]        */
        0x0060U, /* n=7: [7,6]        */
        0x00B8U, /* n=8: [8,6,5,4]    */
        0x0110U, /* n=9: [9,5]        */
        0x0240U, /* n=10: [10,7]      */
        0x0500U, /* n=11: [11,9]      */
    };
    return (order >= 4U && order <= 11U) ? table[order] : 0x0060U;
}

/* Advance the LFSR one bit. lfsr must be non-zero; mask holds the state. */
static void monitor_pulse_prbs_advance(uint16_t *lfsr, uint16_t mask, uint8_t order)
{
    uint16_t feedback = monitor_pulse_parity_u16(*lfsr & mask);
    *lfsr = (uint16_t)(((*lfsr << 1U) | feedback) & ((1U << order) - 1U));
}

/* ------------------------------------------------------------------------- */

void monitor_pulse_init(const monitor_pulse_config_t *config)
{
    if (!s_pulse.flags.sample_period_set) {
        s_pulse.cfg.sample_period_s = MONITOR_PULSE_DEFAULT_SAMPLE_PERIOD_S;
    }
    s_pulse.cfg.baseline = 0.0f;
    s_pulse.cfg.disturbance = 0.0f;
    s_pulse.cfg.width_ms = MONITOR_PULSE_DEFAULT_WIDTH_MS;
    s_pulse.cfg.interval_ms = MONITOR_PULSE_DEFAULT_INTERVAL_MS;
    s_pulse.cfg.count = MONITOR_PULSE_DEFAULT_COUNT;
    s_pulse.cfg.auto_restore = true;
    s_pulse.cfg.waveform = MONITOR_PULSE_WAVEFORM_STEP;
    s_pulse.cfg.sine_freq_hz = MONITOR_PULSE_DEFAULT_SINE_FREQ_HZ;
    s_pulse.cfg.prbs_order = (uint8_t)MONITOR_PULSE_DEFAULT_PRBS_ORDER;

    if (config != NULL) {
        if (config->sample_period_s > 0.0f) {
            s_pulse.cfg.sample_period_s = config->sample_period_s;
            s_pulse.flags.sample_period_set = true;
        }
        s_pulse.cfg.baseline = config->baseline;
        s_pulse.cfg.disturbance = config->disturbance;
        if (config->width_ms > 0.0f) {
            s_pulse.cfg.width_ms = config->width_ms;
        }
        if (config->interval_ms >= 0.0f) {
            s_pulse.cfg.interval_ms = config->interval_ms;
        }
        if (config->count >= 1U) {
            s_pulse.cfg.count = config->count;
        }
        s_pulse.cfg.auto_restore = config->auto_restore;
        s_pulse.cfg.waveform = config->waveform;
        if (config->sine_freq_hz > 0.0f) {
            s_pulse.cfg.sine_freq_hz = config->sine_freq_hz;
        }
        if (config->prbs_order >= 4U && config->prbs_order <= 11U) {
            s_pulse.cfg.prbs_order = config->prbs_order;
        }
    }

    /* mirror cfg into host-visible vars */
    monitor_pulse_baseline = s_pulse.cfg.baseline;
    monitor_pulse_disturbance = s_pulse.cfg.disturbance;
    monitor_pulse_width_ms = s_pulse.cfg.width_ms;
    monitor_pulse_interval_ms = s_pulse.cfg.interval_ms;
    monitor_pulse_count = (float)s_pulse.cfg.count;
    monitor_pulse_auto_restore = s_pulse.cfg.auto_restore ? 1.0f : 0.0f;
    monitor_pulse_waveform = s_pulse.cfg.waveform;
    monitor_pulse_sine_freq_hz = s_pulse.cfg.sine_freq_hz;
    monitor_pulse_prbs_order = (float)s_pulse.cfg.prbs_order;

    monitor_pulse_stop();
}

void monitor_pulse_set_sample_period(float sample_period_s)
{
    if (sample_period_s <= 0.0f) {
        return;
    }
    s_pulse.cfg.sample_period_s = sample_period_s;
    s_pulse.flags.sample_period_set = true;
}

void monitor_pulse_stop(void)
{
    s_pulse.status = MONITOR_PULSE_STATUS_IDLE;
    s_pulse.pulse_index = 0U;
    s_pulse.in_pulse = false;
    s_pulse.segment_elapsed_ms = 0.0f;
    s_pulse.elapsed_ms = 0.0f;
    s_pulse.excitation = s_pulse.cfg.baseline;
    s_pulse.applied_seq = s_pulse.command_seq;
    monitor_pulse_publish();
}

static void monitor_pulse_apply_command(float command)
{
    if (command < 0.5f) {
        /* CONFIG: latch params and arm idle */
        monitor_pulse_sync_cfg_from_vars();
        s_pulse.waveform = s_pulse.cfg.waveform;
        s_pulse.sine_freq_hz = s_pulse.cfg.sine_freq_hz;
        s_pulse.prbs_order = s_pulse.cfg.prbs_order;
        s_pulse.status = MONITOR_PULSE_STATUS_IDLE;
        s_pulse.pulse_index = 0U;
        s_pulse.in_pulse = false;
        s_pulse.segment_elapsed_ms = 0.0f;
        s_pulse.elapsed_ms = 0.0f;
        s_pulse.excitation = s_pulse.cfg.baseline;
    } else if (command < 1.5f) {
        /* START */
        monitor_pulse_sync_cfg_from_vars();
        /* cache waveform params for fast access in the RT update loop */
        s_pulse.waveform = s_pulse.cfg.waveform;
        s_pulse.sine_freq_hz = s_pulse.cfg.sine_freq_hz;
        s_pulse.prbs_order = s_pulse.cfg.prbs_order;
        /* seed PRBS LFSR (non-zero to avoid lock-up) */
        s_pulse.lfsr = 1U;
        s_pulse.prbs_tap_mask = monitor_pulse_prbs_tap_mask(s_pulse.prbs_order);
        s_pulse.prbs_bit_timer_ms = 0.0f;
        if (s_pulse.cfg.count < 1U) {
            s_pulse.status = MONITOR_PULSE_STATUS_IDLE;
            s_pulse.excitation = s_pulse.cfg.baseline;
        } else {
            s_pulse.status = MONITOR_PULSE_STATUS_RUNNING;
            s_pulse.pulse_index = 0U;
            s_pulse.in_pulse = true;
            s_pulse.segment_elapsed_ms = 0.0f;
            s_pulse.elapsed_ms = 0.0f;
            s_pulse.excitation = s_pulse.cfg.disturbance;
            monitor_pulse_on_start();
        }
    } else {
        /* STOP */
        s_pulse.status = MONITOR_PULSE_STATUS_STOPPED;
        s_pulse.excitation = s_pulse.cfg.auto_restore ? s_pulse.cfg.baseline : s_pulse.cfg.disturbance;
        monitor_pulse_on_finish();
    }
    s_pulse.applied_seq = s_pulse.command_seq;
}

void monitor_pulse_update(bool enabled)
{
    static bool s_initialized = false;

    if (!s_initialized) {
        monitor_pulse_init(NULL);
        s_initialized = true;
    }

    if (!enabled) {
        monitor_pulse_stop_if_active();
        monitor_pulse_publish();
        return;
    }

    /* apply pending command on the real-time tick (not in the SET callback) */
    if (s_pulse.command_seq != s_pulse.applied_seq) {
        monitor_pulse_apply_command(s_pulse.last_command);
        if (s_pulse.status != MONITOR_PULSE_STATUS_RUNNING) {
            monitor_pulse_publish();
            return;
        }
    }

    if (s_pulse.status != MONITOR_PULSE_STATUS_RUNNING) {
        monitor_pulse_publish();
        return;
    }

    const float period_ms = s_pulse.cfg.sample_period_s * 1000.0f;
    const float width_ms = (s_pulse.cfg.width_ms > 0.0f) ? s_pulse.cfg.width_ms : period_ms;
    const float interval_ms = (s_pulse.cfg.interval_ms > 0.0f) ? s_pulse.cfg.interval_ms : 0.0f;

    /* output for the current tick */
    if (s_pulse.in_pulse) {
        if (s_pulse.waveform < 0.5f) {
            /* step: constant disturbance, no oscillation */
            s_pulse.excitation = s_pulse.cfg.baseline + s_pulse.cfg.disturbance;
        } else {
            /* dynamic waveform: normalized phase 0..1 per period */
            const float phase_cycles = s_pulse.sine_freq_hz * s_pulse.segment_elapsed_ms / 1000.0f;
            float t;       /* 0..1 within one period */
            float result;  /* -1..+1 */

            if (s_pulse.waveform < 1.5f) {
                /* square: +1 in first half, -1 in second half */
                t = phase_cycles - floorf(phase_cycles);
                result = (t < 0.5f) ? 1.0f : -1.0f;
            } else if (s_pulse.waveform < 2.5f) {
                /* sine */
                result = sinf(2.0f * (float)M_PI * phase_cycles);
            } else if (s_pulse.waveform < 3.5f) {
                /* triangle: 0→+1→0→-1→0 per period */
                t = phase_cycles - floorf(phase_cycles);
                result = (t < 0.5f) ? (4.0f * t - 1.0f) : (3.0f - 4.0f * t);
            } else if (s_pulse.waveform < 4.5f) {
                /* sawtooth: 0→+1, reset to -1 per period */
                t = phase_cycles - floorf(phase_cycles);
                result = 2.0f * t - 1.0f;
            } else {
                /* PRBS: advance LFSR at bit clock rate, output ±1 */
                float bit_period_ms = 1000.0f / s_pulse.sine_freq_hz;
                if (bit_period_ms <= 0.0f) bit_period_ms = 1.0f;
                s_pulse.prbs_bit_timer_ms += period_ms;
                while (s_pulse.prbs_bit_timer_ms >= bit_period_ms) {
                    s_pulse.prbs_bit_timer_ms -= bit_period_ms;
                    monitor_pulse_prbs_advance(&s_pulse.lfsr, s_pulse.prbs_tap_mask, s_pulse.prbs_order);
                }
                result = (s_pulse.lfsr & 1U) ? 1.0f : -1.0f;
            }
            s_pulse.excitation = s_pulse.cfg.baseline + s_pulse.cfg.disturbance * result;
        }
    } else {
        s_pulse.excitation = s_pulse.cfg.baseline;
    }

    /* advance segment timer */
    s_pulse.segment_elapsed_ms += period_ms;
    s_pulse.elapsed_ms += period_ms;

    if (s_pulse.in_pulse) {
        if (s_pulse.segment_elapsed_ms >= width_ms) {
            /* current pulse window finished */
            if ((uint16_t)(s_pulse.pulse_index + 1U) >= s_pulse.cfg.count) {
                /* whole sequence finished */
                s_pulse.status = MONITOR_PULSE_STATUS_DONE;
                s_pulse.excitation = s_pulse.cfg.auto_restore ? s_pulse.cfg.baseline : s_pulse.cfg.disturbance;
                s_pulse.applied_seq = s_pulse.command_seq;
                monitor_pulse_on_finish();
            } else {
                /* enter interval gap (or skip it when interval is zero) */
                s_pulse.in_pulse = false;
                s_pulse.segment_elapsed_ms = 0.0f;
                s_pulse.excitation = s_pulse.cfg.baseline;
                if (interval_ms <= 0.0f) {
                    s_pulse.pulse_index++;
                    s_pulse.in_pulse = true;
                    s_pulse.excitation = s_pulse.cfg.disturbance;
                }
            }
        }
    } else {
        if (s_pulse.segment_elapsed_ms >= interval_ms) {
            s_pulse.pulse_index++;
            s_pulse.in_pulse = true;
            s_pulse.segment_elapsed_ms = 0.0f;
            s_pulse.excitation = s_pulse.cfg.disturbance;
        }
    }

    monitor_pulse_publish();
}

float monitor_pulse_get_excitation(void)
{
    return s_pulse.excitation;
}

float monitor_pulse_get_excitation_limited(float limit_abs)
{
    float value = s_pulse.excitation;

    if (limit_abs < 0.0f) {
        limit_abs = -limit_abs;
    }
    if ((limit_abs > 0.0f) && (value > limit_abs)) {
        value = limit_abs;
    } else if ((limit_abs > 0.0f) && (value < -limit_abs)) {
        value = -limit_abs;
    }
    return value;
}

float monitor_pulse_get_status(void)
{
    return (float)s_pulse.status;
}

float monitor_pulse_get_phase_index(void)
{
    return (float)s_pulse.pulse_index;
}

float monitor_pulse_get_elapsed_ms(void)
{
    return s_pulse.elapsed_ms;
}

bool monitor_pulse_is_channel(uint16_t channel)
{
    return (channel >= MONITOR_PULSE_BASE_CHANNEL) && (channel <= MONITOR_PULSE_CHANNEL_MAX);
}

static uint16_t monitor_pulse_validate_channel(uint16_t channel, uint8_t type, uint16_t data_len)
{
    if (!monitor_pulse_is_channel(channel)) {
        return RESULT_PAYLOAD_ERR;
    }
    if (type != TYPE_FLOAT) {
        return RESULT_DATA_TYPE_ERR;
    }
    return data_len == sizeof(float) ? RESULT_SUCCESS : RESULT_DATA_LEN_ERR;
}

uint16_t monitor_pulse_channel_get(uint16_t channel, uint8_t type,
                                   uint8_t *data, uint16_t data_len)
{
    uint16_t result = monitor_pulse_validate_channel(channel, type, data_len);

    if (result != RESULT_SUCCESS) {
        return result;
    }

    switch (channel) {
    case MONITOR_PULSE_CH_COMMAND:
        *(float *)data = monitor_pulse_command;
        break;
    case MONITOR_PULSE_CH_BASELINE:
        *(float *)data = monitor_pulse_baseline;
        break;
    case MONITOR_PULSE_CH_DISTURBANCE:
        *(float *)data = monitor_pulse_disturbance;
        break;
    case MONITOR_PULSE_CH_WIDTH_MS:
        *(float *)data = monitor_pulse_width_ms;
        break;
    case MONITOR_PULSE_CH_INTERVAL_MS:
        *(float *)data = monitor_pulse_interval_ms;
        break;
    case MONITOR_PULSE_CH_COUNT:
        *(float *)data = monitor_pulse_count;
        break;
    case MONITOR_PULSE_CH_AUTO_RESTORE:
        *(float *)data = monitor_pulse_auto_restore;
        break;
    case MONITOR_PULSE_CH_STATUS:
        *(float *)data = monitor_pulse_status;
        break;
    case MONITOR_PULSE_CH_EXCITATION:
        *(float *)data = monitor_pulse_excitation;
        break;
    case MONITOR_PULSE_CH_PHASE_INDEX:
        *(float *)data = monitor_pulse_phase_index;
        break;
    case MONITOR_PULSE_CH_ELAPSED_MS:
        *(float *)data = monitor_pulse_elapsed_ms;
        break;
    case MONITOR_PULSE_CH_WAVEFORM:
        *(float *)data = monitor_pulse_waveform;
        break;
    case MONITOR_PULSE_CH_SINE_FREQ_HZ:
        *(float *)data = monitor_pulse_sine_freq_hz;
        break;
    case MONITOR_PULSE_CH_PRBS_ORDER:
        *(float *)data = monitor_pulse_prbs_order;
        break;
    default:
        return RESULT_PAYLOAD_ERR;
    }
    return RESULT_SUCCESS;
}

uint16_t monitor_pulse_channel_set(uint16_t channel, uint8_t type,
                                   const uint8_t *data, uint16_t data_len)
{
    uint16_t result = monitor_pulse_validate_channel(channel, type, data_len);
    float value;

    if (result != RESULT_SUCCESS) {
        return result;
    }

    value = *(const float *)data;
    switch (channel) {
    case MONITOR_PULSE_CH_COMMAND:
        monitor_pulse_command = value;
        s_pulse.last_command = value;
        s_pulse.command_seq++;
        break;
    case MONITOR_PULSE_CH_BASELINE:
        monitor_pulse_baseline = value;
        s_pulse.cfg.baseline = value;
        break;
    case MONITOR_PULSE_CH_DISTURBANCE:
        monitor_pulse_disturbance = value;
        s_pulse.cfg.disturbance = value;
        break;
    case MONITOR_PULSE_CH_WIDTH_MS:
        if (value > 0.0f) {
            monitor_pulse_width_ms = value;
            s_pulse.cfg.width_ms = value;
        }
        break;
    case MONITOR_PULSE_CH_INTERVAL_MS:
        if (value >= 0.0f) {
            monitor_pulse_interval_ms = value;
            s_pulse.cfg.interval_ms = value;
        }
        break;
    case MONITOR_PULSE_CH_COUNT:
        if ((value >= 1.0f) && (value <= 65535.0f)) {
            monitor_pulse_count = value;
            s_pulse.cfg.count = (uint16_t)value;
        }
        break;
    case MONITOR_PULSE_CH_AUTO_RESTORE:
        monitor_pulse_auto_restore = (value >= 0.5f) ? 1.0f : 0.0f;
        s_pulse.cfg.auto_restore = value >= 0.5f;
        break;
    case MONITOR_PULSE_CH_WAVEFORM:
        /* clamp waveform to known values: 0=step, 1=square, 2=sine, 3=triangle, 4=sawtooth, 5=PRBS */
        if (value >= 5.0f)      monitor_pulse_waveform = MONITOR_PULSE_WAVEFORM_PRBS;
        else if (value >= 4.0f) monitor_pulse_waveform = MONITOR_PULSE_WAVEFORM_SAWTOOTH;
        else if (value >= 3.0f) monitor_pulse_waveform = MONITOR_PULSE_WAVEFORM_TRIANGLE;
        else if (value >= 2.0f) monitor_pulse_waveform = MONITOR_PULSE_WAVEFORM_SINE;
        else if (value >= 1.0f) monitor_pulse_waveform = MONITOR_PULSE_WAVEFORM_SQUARE;
        else                    monitor_pulse_waveform = MONITOR_PULSE_WAVEFORM_STEP;
        s_pulse.cfg.waveform = monitor_pulse_waveform;
        break;
    case MONITOR_PULSE_CH_SINE_FREQ_HZ:
        if (value > 0.0f) {
            monitor_pulse_sine_freq_hz = value;
            s_pulse.cfg.sine_freq_hz = value;
        }
        break;
    case MONITOR_PULSE_CH_PRBS_ORDER:
        if (value >= 4.0f && value <= 11.0f) {
            monitor_pulse_prbs_order = value;
            s_pulse.cfg.prbs_order = (uint8_t)value;
        }
        break;
    default:
        return RESULT_PAYLOAD_ERR;
    }
    return RESULT_SUCCESS;
}

/* Pulse channels need side-effect get/set (command sequencing, cfg mirror),
 * so they override the automatic memory access the middleware applies to
 * registry entries. Registration happens before main(), no app code involved. */
static const uint16_t s_pulse_handler_channels[] = {
    MONITOR_PULSE_CH_COMMAND,
    MONITOR_PULSE_CH_BASELINE,
    MONITOR_PULSE_CH_DISTURBANCE,
    MONITOR_PULSE_CH_WIDTH_MS,
    MONITOR_PULSE_CH_INTERVAL_MS,
    MONITOR_PULSE_CH_COUNT,
    MONITOR_PULSE_CH_AUTO_RESTORE,
    MONITOR_PULSE_CH_STATUS,
    MONITOR_PULSE_CH_EXCITATION,
    MONITOR_PULSE_CH_PHASE_INDEX,
    MONITOR_PULSE_CH_ELAPSED_MS,
    MONITOR_PULSE_CH_WAVEFORM,
    MONITOR_PULSE_CH_SINE_FREQ_HZ,
    MONITOR_PULSE_CH_PRBS_ORDER,
};

__attribute__((constructor, used)) static void monitor_pulse_register_handlers(void)
{
    for (uint32_t i = 0; i < sizeof(s_pulse_handler_channels) / sizeof(s_pulse_handler_channels[0]); i++) {
        monitor_channel_register_handler(s_pulse_handler_channels[i],
                                         monitor_pulse_channel_get,
                                         monitor_pulse_channel_set);
    }
}
