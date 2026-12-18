/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "monitor_bode.h"

#include <math.h>
#include <stddef.h>
#include <string.h>
#include "monitor_kconfig.h"
#include "monitor_report.h"
#include "monitor_profile.h"

#ifndef MONITOR_BODE_REPORT_FREQ_HZ
#define MONITOR_BODE_REPORT_FREQ_HZ            (200U)
#endif

#ifndef MONITOR_BODE_DEFAULT_SAMPLE_PERIOD_S
#define MONITOR_BODE_DEFAULT_SAMPLE_PERIOD_S   (0.005f)
#endif

#ifndef MONITOR_BODE_DEFAULT_AMPLITUDE
#define MONITOR_BODE_DEFAULT_AMPLITUDE         (5.0f)
#endif

#ifndef MONITOR_BODE_DEFAULT_SETTLE_CYCLES
#define MONITOR_BODE_DEFAULT_SETTLE_CYCLES     (20U)
#endif

#ifndef MONITOR_BODE_DEFAULT_SAMPLE_CYCLES
#define MONITOR_BODE_DEFAULT_SAMPLE_CYCLES     (30U)
#endif

#ifndef MONITOR_BODE_DEFAULT_MIN_SAMPLE_COUNT
#define MONITOR_BODE_DEFAULT_MIN_SAMPLE_COUNT  (2048U)
#endif

#ifndef MONITOR_BODE_DEFAULT_MAX_SAMPLE_COUNT
#define MONITOR_BODE_DEFAULT_MAX_SAMPLE_COUNT  (0U)
#endif

#ifndef MONITOR_BODE_TWO_PI
#define MONITOR_BODE_TWO_PI                    (6.283185307179586f)
#endif

#ifndef MONITOR_BODE_DATA_ATTR
#define MONITOR_BODE_DATA_ATTR
#endif

/* Weak default: user can override to reset application-specific state on new sweep. */
__attribute__((weak)) void monitor_bode_on_new_sweep(void) {}
__attribute__((weak)) bool monitor_bode_on_frequency_command(float frequency_hz)
{
    (void)frequency_hz;
    return true;
}

MONITOR_BODE_DATA_ATTR float monitor_bode_freq_ctrl = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_freq_ctrl, MONITOR_BODE_CH_FREQ_CTRL, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_excitation = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_excitation, MONITOR_BODE_CH_EXCITATION, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_response = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_response, MONITOR_BODE_CH_RESPONSE, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_gain_db = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_gain_db, MONITOR_BODE_CH_GAIN_DB, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_phase_deg = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_phase_deg, MONITOR_BODE_CH_PHASE_DEG, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
/* 闭环 T 始终保留在 252/253，便于和 243/244 的 L 对照；
 * 上位机可同时读取 L 与 T。 */
MONITOR_BODE_DATA_ATTR float monitor_bode_t_gain_db = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_t_gain_db, MONITOR_BODE_CH_T_GAIN_DB, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_t_phase_deg = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_t_phase_deg, MONITOR_BODE_CH_T_PHASE_DEG, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
/* 误差瞬时值，仅调试器观察，不注册上位机通道。 */
float monitor_bode_error = 0.0f;
MONITOR_BODE_DATA_ATTR float monitor_bode_status = (float)MONITOR_BODE_STATUS_IDLE;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_status, MONITOR_BODE_CH_STATUS, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_sample_count = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_sample_count, MONITOR_BODE_CH_SAMPLE_COUNT, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_excitation_amplitude = MONITOR_BODE_DEFAULT_AMPLITUDE;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_excitation_amplitude, MONITOR_BODE_CH_EXCITATION_AMPLITUDE, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_settle_cycles = (float)MONITOR_BODE_DEFAULT_SETTLE_CYCLES;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_settle_cycles, MONITOR_BODE_CH_SETTLE_CYCLES, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_sample_cycles_param = (float)MONITOR_BODE_DEFAULT_SAMPLE_CYCLES;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_sample_cycles_param, MONITOR_BODE_CH_SAMPLE_CYCLES, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_freq_min_hz = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_freq_min_hz, MONITOR_BODE_CH_FREQ_MIN_HZ, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);
MONITOR_BODE_DATA_ATTR float monitor_bode_freq_max_hz = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(monitor_bode_freq_max_hz, MONITOR_BODE_CH_FREQ_MAX_HZ, float, MONITOR_BODE_REPORT_FREQ_HZ, 0);

typedef struct {
    struct {
        bool sample_period_set : 1;
    } flags;
    monitor_bode_config_t cfg;
    float active_freq_hz;
    float phase_rad;
    uint32_t settle_target;
    uint32_t sample_target;
    uint32_t settle_count;
    uint32_t sample_count;
    volatile uint32_t command_seq;
    uint32_t applied_seq;
    float weight_sum;
    float exc_sin_sum;
    float exc_cos_sum;
    float resp_sin_sum;
    float resp_cos_sum;
    float sin_sum;
    float cos_sum;
    float exc_sum;
    float resp_sum;
    /* 第二解调通道：误差 e = Ref - Fbk，用于 L = Y/E（开环环路增益）。
     * 与响应共用同一个 Hann 权值和同一拍相位，比值才成立。 */
    float err_sin_sum;
    float err_cos_sum;
    float err_sum;
    bool step_accum;      /* 本拍是否进入采样窗（settle 阶段为 false） */
    float step_sin;
    float step_cos;
    float step_weight;
} monitor_bode_ctx_t;

static monitor_bode_ctx_t s_bode;
static bool s_initialized;
static float s_excitation_limit; /* Application unit: rated-current pu or rpm. */

void monitor_bode_set_excitation_limit(float limit_abs)
{
    if (isfinite(limit_abs) && limit_abs > 0.0f) s_excitation_limit = limit_abs;
}

void monitor_bode_invalidate(void)
{
    if (monitor_bode_status == (float)MONITOR_BODE_STATUS_RUNNING ||
        monitor_bode_status == (float)MONITOR_BODE_STATUS_DONE) {
        monitor_bode_status = (float)MONITOR_BODE_STATUS_ERROR;
        monitor_bode_excitation = 0.0f;
    }
}

void monitor_bode_abort(void)
{
    monitor_bode_excitation = 0.0f;
    monitor_bode_gain_db = 0.0f;
    monitor_bode_phase_deg = 0.0f;
    monitor_bode_t_gain_db = 0.0f;
    monitor_bode_t_phase_deg = 0.0f;
    monitor_bode_status = (float)MONITOR_BODE_STATUS_ERROR;
}

static float monitor_bode_absf(float value)
{
    return value >= 0.0f ? value : -value;
}

static uint32_t monitor_bode_cycles_to_samples(uint16_t cycles, float freq_hz)
{
    float samples;

    if ((freq_hz <= 0.0f) || (s_bode.cfg.sample_period_s <= 0.0f)) {
        return s_bode.cfg.min_sample_count;
    }

    samples = ((float)cycles) / (freq_hz * s_bode.cfg.sample_period_s);
    /* Prevent undefined float-to-integer conversion for an extreme host request. */
    if (!isfinite(samples) || samples > 4294967040.0f) return UINT32_MAX;
    if (samples < (float)s_bode.cfg.min_sample_count) {
        samples = (float)s_bode.cfg.min_sample_count;
    }
    if ((s_bode.cfg.max_sample_count > 0U) && (samples > (float)s_bode.cfg.max_sample_count)) {
        samples = (float)s_bode.cfg.max_sample_count;
    }
    return (uint32_t)(samples + 0.5f);
}

static void monitor_bode_clear_accumulator(void)
{
    s_bode.settle_count = 0U;
    s_bode.sample_count = 0U;
    s_bode.exc_sin_sum = 0.0f;
    s_bode.exc_cos_sum = 0.0f;
    s_bode.resp_sin_sum = 0.0f;
    s_bode.resp_cos_sum = 0.0f;
    s_bode.sin_sum = 0.0f;
    s_bode.cos_sum = 0.0f;
    s_bode.exc_sum = 0.0f;
    s_bode.resp_sum = 0.0f;
    s_bode.err_sin_sum = 0.0f;
    s_bode.err_cos_sum = 0.0f;
    s_bode.err_sum = 0.0f;
    s_bode.step_accum = false;
    s_bode.step_sin = 0.0f;
    s_bode.step_cos = 0.0f;
    s_bode.step_weight = 0.0f;
    s_bode.weight_sum = 0.0f;
    monitor_bode_sample_count = 0.0f;
}

static void monitor_bode_stop_if_active(void)
{
    if ((monitor_bode_status != (float)MONITOR_BODE_STATUS_IDLE) ||
        (s_bode.active_freq_hz != 0.0f) ||
        (monitor_bode_excitation != 0.0f)) {
        monitor_bode_stop();
    }
}

static void monitor_bode_start_freq(float freq_hz)
{
    /* Latch host settings once per point; main loop never edits live accumulators. */
    s_bode.cfg.excitation_amplitude = monitor_bode_excitation_amplitude;
    if (s_excitation_limit > 0.0f && s_bode.cfg.excitation_amplitude > s_excitation_limit)
        s_bode.cfg.excitation_amplitude = s_excitation_limit;
    monitor_bode_excitation_amplitude = s_bode.cfg.excitation_amplitude;
    s_bode.cfg.settle_cycles = (uint16_t)monitor_bode_settle_cycles;
    s_bode.cfg.sample_cycles = (uint16_t)monitor_bode_sample_cycles_param;
    const float prev_freq_hz = s_bode.active_freq_hz;
    const bool new_sweep = prev_freq_hz <= 0.0f;

    s_bode.active_freq_hz = (freq_hz > 0.0f) ? freq_hz : 0.0f;
    if (s_bode.active_freq_hz <= 0.0f) {
        monitor_bode_stop();
        return;
    }
    s_bode.applied_seq = s_bode.command_seq;
    monitor_bode_freq_ctrl = s_bode.active_freq_hz;
    monitor_bode_gain_db = 0.0f;
    monitor_bode_phase_deg = 0.0f;
    monitor_bode_t_gain_db = 0.0f;
    monitor_bode_t_phase_deg = 0.0f;
    monitor_bode_status = s_bode.active_freq_hz > 0.0f
        ? (float)MONITOR_BODE_STATUS_RUNNING
        : (float)MONITOR_BODE_STATUS_IDLE;
    s_bode.settle_target = monitor_bode_cycles_to_samples(s_bode.cfg.settle_cycles, s_bode.active_freq_hz);
    s_bode.sample_target = monitor_bode_cycles_to_samples(s_bode.cfg.sample_cycles, s_bode.active_freq_hz);
    monitor_bode_clear_accumulator();
    if (new_sweep) {
        monitor_bode_on_new_sweep();
    }
    // Keep phase continuity across frequency changes.
    monitor_bode_excitation = s_bode.cfg.excitation_amplitude * sinf(s_bode.phase_rad);
}

static float monitor_bode_wrap_deg(float phase_deg)
{
    while (phase_deg > 180.0f) {
        phase_deg -= 360.0f;
    }
    while (phase_deg < -180.0f) {
        phase_deg += 360.0f;
    }
    return phase_deg;
}

static void monitor_bode_finish_freq(void)
{
    float exc_mean;
    float resp_mean;
    float err_mean;
    float exc_sin;
    float exc_cos;
    float resp_sin;
    float resp_cos;
    float err_sin;
    float err_cos;
    float exc_amp;
    float resp_amp;
    float err_amp;
    float t_gain;
    float t_phase;
    float l_gain;
    float l_phase;

    if ((s_bode.sample_count == 0U) || (s_bode.weight_sum <= 1e-9)) {
        monitor_bode_status = (float)MONITOR_BODE_STATUS_ERROR;
        return;
    }

    exc_mean = s_bode.exc_sum / s_bode.weight_sum;
    resp_mean = s_bode.resp_sum / s_bode.weight_sum;
    err_mean = s_bode.err_sum / s_bode.weight_sum;
    exc_sin = (2.0f * (s_bode.exc_sin_sum - (exc_mean * s_bode.sin_sum))) / s_bode.weight_sum;
    exc_cos = (2.0f * (s_bode.exc_cos_sum - (exc_mean * s_bode.cos_sum))) / s_bode.weight_sum;
    resp_sin = (2.0f * (s_bode.resp_sin_sum - (resp_mean * s_bode.sin_sum))) / s_bode.weight_sum;
    resp_cos = (2.0f * (s_bode.resp_cos_sum - (resp_mean * s_bode.cos_sum))) / s_bode.weight_sum;
    err_sin = (2.0f * (s_bode.err_sin_sum - (err_mean * s_bode.sin_sum))) / s_bode.weight_sum;
    err_cos = (2.0f * (s_bode.err_cos_sum - (err_mean * s_bode.cos_sum))) / s_bode.weight_sum;

    exc_amp = sqrtf((exc_sin * exc_sin) + (exc_cos * exc_cos));
    resp_amp = sqrtf((resp_sin * resp_sin) + (resp_cos * resp_cos));
    err_amp = sqrtf((err_sin * err_sin) + (err_cos * err_cos));

    if ((exc_amp <= 1e-6) || (resp_amp <= 1e-6)) {
        monitor_bode_gain_db = 0.0f;
        monitor_bode_phase_deg = 0.0f;
        monitor_bode_status = (float)MONITOR_BODE_STATUS_ERROR;
        return;
    }

    /* 闭环 T = Y/U。激励与响应共用同一相位基准，故相位差即 T 的相移。 */
    t_gain = (float)(20.0f * log10f(resp_amp / exc_amp));
    t_phase = monitor_bode_wrap_deg(
        (atan2f(resp_cos, resp_sin) - atan2f(exc_cos, exc_sin)) * (180.0f / 3.141592653589793f));

    /* Open-loop L = Y/E = T/S: error e = Ref - Fbk must be sampled on the
     * same tick as y. The excitation amplitude cancels in the ratio. */
    if (err_amp <= 1e-6) {
        monitor_bode_gain_db = 0.0f;
        monitor_bode_phase_deg = 0.0f;
        monitor_bode_t_gain_db = t_gain;
        monitor_bode_t_phase_deg = t_phase;
        monitor_bode_status = (float)MONITOR_BODE_STATUS_ERROR;
        return;
    }
    l_gain = (float)(20.0f * log10f(resp_amp / err_amp));
    l_phase = monitor_bode_wrap_deg(
        (atan2f(resp_cos, resp_sin) - atan2f(err_cos, err_sin)) * (180.0f / 3.141592653589793f));
    monitor_bode_gain_db = l_gain;
    monitor_bode_phase_deg = l_phase;
    monitor_bode_t_gain_db = t_gain;
    monitor_bode_t_phase_deg = t_phase;
    monitor_bode_status = (float)MONITOR_BODE_STATUS_DONE;
}

void monitor_bode_init(const monitor_bode_config_t *config)
{
    if (!s_bode.flags.sample_period_set) {
        s_bode.cfg.sample_period_s = MONITOR_BODE_DEFAULT_SAMPLE_PERIOD_S;
    }
    s_bode.cfg.excitation_amplitude = MONITOR_BODE_DEFAULT_AMPLITUDE;
    s_bode.cfg.settle_cycles = MONITOR_BODE_DEFAULT_SETTLE_CYCLES;
    s_bode.cfg.sample_cycles = MONITOR_BODE_DEFAULT_SAMPLE_CYCLES;
    s_bode.cfg.min_sample_count = MONITOR_BODE_DEFAULT_MIN_SAMPLE_COUNT;
    s_bode.cfg.max_sample_count = MONITOR_BODE_DEFAULT_MAX_SAMPLE_COUNT;

    if (config != NULL) {
        if (config->sample_period_s > 0.0f) {
            s_bode.cfg.sample_period_s = config->sample_period_s;
            s_bode.flags.sample_period_set = true;
        }
        if (config->freq_min_hz > 0.0f) {
            s_bode.cfg.freq_min_hz = config->freq_min_hz;
        }
        if (config->freq_max_hz > s_bode.cfg.freq_min_hz) {
            s_bode.cfg.freq_max_hz = config->freq_max_hz;
        }
        if (config->excitation_amplitude > 0.0f) {
            s_bode.cfg.excitation_amplitude = config->excitation_amplitude;
        }
        if (config->settle_cycles > 0U) {
            s_bode.cfg.settle_cycles = config->settle_cycles;
        }
        if (config->sample_cycles > 0U) {
            s_bode.cfg.sample_cycles = config->sample_cycles;
        }
        if (config->min_sample_count > 0U) {
            s_bode.cfg.min_sample_count = config->min_sample_count;
        }
        s_bode.cfg.max_sample_count = config->max_sample_count;
    }

    monitor_bode_excitation_amplitude = s_bode.cfg.excitation_amplitude;
    monitor_bode_settle_cycles = (float)s_bode.cfg.settle_cycles;
    monitor_bode_sample_cycles_param = (float)s_bode.cfg.sample_cycles;
    monitor_bode_freq_min_hz = s_bode.cfg.freq_min_hz;
    monitor_bode_freq_max_hz = s_bode.cfg.freq_max_hz;
    s_initialized = true;
    monitor_bode_stop();
}

void monitor_bode_set_sample_period(float sample_period_s)
{
    if (!isfinite(sample_period_s) || sample_period_s <= 0.0f) {
        return;
    }

    s_bode.cfg.sample_period_s = sample_period_s;
    s_bode.flags.sample_period_set = true;
    if (s_bode.active_freq_hz > 0.0f) {
        s_bode.settle_target = monitor_bode_cycles_to_samples(s_bode.cfg.settle_cycles, s_bode.active_freq_hz);
        s_bode.sample_target = monitor_bode_cycles_to_samples(s_bode.cfg.sample_cycles, s_bode.active_freq_hz);
    }
}

void monitor_bode_stop(void)
{
    monitor_bode_freq_ctrl = 0.0f;
    monitor_bode_excitation = 0.0f;
    monitor_bode_gain_db = 0.0f;
    monitor_bode_phase_deg = 0.0f;
    monitor_bode_t_gain_db = 0.0f;
    monitor_bode_t_phase_deg = 0.0f;
    monitor_bode_status = (float)MONITOR_BODE_STATUS_IDLE;
    s_bode.active_freq_hz = 0.0f;
    s_bode.phase_rad = 0.0f;
    s_bode.applied_seq = s_bode.command_seq;
    monitor_bode_clear_accumulator();
}

float monitor_bode_step(float spd_freq_hz, bool enabled)
{
    float target_freq;
    float sin_value;
    float cos_value;
    bool command_changed;
    static float s_spd_freq_latch = 0.0f;

    s_bode.step_accum = false;

    if (!s_initialized) {
        monitor_bode_init(NULL);
        s_initialized = true;
    }

    if (isfinite(spd_freq_hz) && (spd_freq_hz > 0.0f) && (spd_freq_hz != s_spd_freq_latch)) {
        monitor_bode_set_sample_period(1.0f / spd_freq_hz);
        s_spd_freq_latch = spd_freq_hz;
    }

    command_changed = s_bode.command_seq != s_bode.applied_seq;

    if (!enabled) {
        monitor_bode_stop_if_active();
        return 0.0f;
    }

    target_freq = monitor_bode_freq_ctrl;
    if (target_freq <= 0.0f) {
        monitor_bode_stop_if_active();
        return 0.0f;
    }

    if (!isfinite(target_freq) || !isfinite(spd_freq_hz) ||
        spd_freq_hz <= 0.0f || target_freq >= 0.5f * spd_freq_hz ||
        (monitor_bode_freq_min_hz > 0 && target_freq < monitor_bode_freq_min_hz) ||
        (monitor_bode_freq_max_hz > 0 && target_freq > monitor_bode_freq_max_hz)) {
        monitor_bode_status = (float)MONITOR_BODE_STATUS_ERROR;
        monitor_bode_excitation = 0.0f;
        return 0.0f;
    }

    if (command_changed || (monitor_bode_absf(target_freq - s_bode.active_freq_hz) > 0.0001f)) {
        monitor_bode_start_freq(target_freq);
    }

    if (monitor_bode_status != (float)MONITOR_BODE_STATUS_RUNNING) {
        monitor_bode_excitation = 0.0f;
        return 0.0f;
    }

    sin_value = sinf(s_bode.phase_rad);
    cos_value = cosf(s_bode.phase_rad);
    monitor_bode_excitation = s_bode.cfg.excitation_amplitude * sin_value;

    if (s_bode.settle_count < s_bode.settle_target) {
        s_bode.settle_count++;
    } else if (s_bode.sample_count < s_bode.sample_target) {
        float weight = 1.0f;
        if (s_bode.sample_target > 1U) {
            const float window_phase = ((float)MONITOR_BODE_TWO_PI * (float)s_bode.sample_count) /
                                        (float)(s_bode.sample_target - 1U);
            weight = 0.5f - (0.5f * cosf(window_phase));
        }
        /* 只登记本拍要累加；真正的乘法在 accumulate 里做，等 e[n] 就绪。 */
        s_bode.step_accum = true;
        s_bode.step_sin = sin_value;
        s_bode.step_cos = cos_value;
        s_bode.step_weight = weight;
    }

    /* u[n] 由调用方在本拍施加；相位推进放在 accumulate，保证 y[n] 与 e[n] 同拍。 */
    return monitor_bode_excitation;
}

void monitor_bode_accumulate(float response, float error)
{
    monitor_bode_response = response;
    monitor_bode_error = error;

    if (monitor_bode_status != (float)MONITOR_BODE_STATUS_RUNNING) {
        s_bode.step_accum = false;
        return;
    }

    if (!isfinite(response) || !isfinite(error)) {
        monitor_bode_status = (float)MONITOR_BODE_STATUS_ERROR;
        monitor_bode_excitation = 0.0f;
        s_bode.step_accum = false;
        return;
    }

    if (s_bode.step_accum) {
        const float weight = s_bode.step_weight;
        const float sin_value = s_bode.step_sin;
        const float cos_value = s_bode.step_cos;
        const float excitation = monitor_bode_excitation;

        s_bode.weight_sum += weight;
        s_bode.exc_sin_sum += weight * excitation * sin_value;
        s_bode.exc_cos_sum += weight * excitation * cos_value;
        s_bode.resp_sin_sum += weight * response * sin_value;
        s_bode.resp_cos_sum += weight * response * cos_value;
        s_bode.err_sin_sum += weight * error * sin_value;
        s_bode.err_cos_sum += weight * error * cos_value;
        s_bode.sin_sum += weight * sin_value;
        s_bode.cos_sum += weight * cos_value;
        s_bode.exc_sum += weight * excitation;
        s_bode.resp_sum += weight * response;
        s_bode.err_sum += weight * error;
        s_bode.sample_count++;
        monitor_bode_sample_count = (float)s_bode.sample_count;
        s_bode.step_accum = false;

        if (s_bode.sample_count >= s_bode.sample_target) {
            monitor_bode_finish_freq();
            monitor_bode_excitation = 0.0f;
            return;
        }
    }

    /* settle 与 sample 都要推进相位；为下一拍生成 u[n+1]。 */
    s_bode.phase_rad += MONITOR_BODE_TWO_PI * s_bode.active_freq_hz * s_bode.cfg.sample_period_s;
    while (s_bode.phase_rad >= MONITOR_BODE_TWO_PI) {
        s_bode.phase_rad -= MONITOR_BODE_TWO_PI;
    }
}

/* Legacy compatibility: the old API only passes response, so it cannot
 * separate open-loop L (Y/E) from closed-loop T (Y/U). Keep the historical
 * 243/244 behaviour by using the excitation as the error input; new code
 * should call monitor_bode_step() + monitor_bode_accumulate() instead. */
void monitor_bode_update(float response, float spd_freq_hz, bool enabled)
{
    (void)monitor_bode_step(spd_freq_hz, enabled);
    monitor_bode_accumulate(response, monitor_bode_excitation);
}

void monitor_bode_report(void)
{
    /* Bode 扫频全程走 SETVALUE/GETVALUE 点对点通信，
     * 无需通过 NOTIFY 周期性上报，函数保留以兼容调用方。
     */
}

float monitor_bode_get_excitation(void)
{
    return monitor_bode_excitation;
}

float monitor_bode_get_excitation_limited(float limit_abs)
{
    float value = monitor_bode_excitation;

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

float monitor_bode_get_freq_ctrl(void)
{
    return monitor_bode_freq_ctrl;
}

float monitor_bode_get_gain_db(void)
{
    return monitor_bode_gain_db;
}

float monitor_bode_get_phase_deg(void)
{
    return monitor_bode_phase_deg;
}

float monitor_bode_get_t_gain_db(void)
{
    return monitor_bode_t_gain_db;
}

float monitor_bode_get_t_phase_deg(void)
{
    return monitor_bode_t_phase_deg;
}

float monitor_bode_get_status(void)
{
    return monitor_bode_status;
}

float monitor_bode_get_sample_count(void)
{
    return monitor_bode_sample_count;
}

bool monitor_bode_is_channel(uint16_t channel)
{
    return (channel >= MONITOR_BODE_BASE_CHANNEL) && (channel <= MONITOR_BODE_CHANNEL_MAX);
}

static uint16_t monitor_bode_validate_channel(uint16_t channel, uint8_t type, uint16_t data_len)
{
    if (!monitor_bode_is_channel(channel)) {
        return RESULT_PAYLOAD_ERR;
    }
    if (type != TYPE_FLOAT) {
        return RESULT_DATA_TYPE_ERR;
    }
    return data_len == sizeof(float) ? RESULT_SUCCESS : RESULT_DATA_LEN_ERR;
}

uint16_t monitor_bode_channel_get(uint16_t channel, uint8_t type,
                                  uint8_t *data, uint16_t data_len)
{
    uint16_t result = monitor_bode_validate_channel(channel, type, data_len);

    if (result != RESULT_SUCCESS) {
        return result;
    }

    switch (channel) {
    case MONITOR_BODE_CH_FREQ_CTRL:
        memcpy(data, &monitor_bode_freq_ctrl, sizeof(float));
        break;
    case MONITOR_BODE_CH_EXCITATION:
        memcpy(data, &monitor_bode_excitation, sizeof(float));
        break;
    case MONITOR_BODE_CH_RESPONSE:
        memcpy(data, &monitor_bode_response, sizeof(float));
        break;
    case MONITOR_BODE_CH_GAIN_DB:
        memcpy(data, &monitor_bode_gain_db, sizeof(float));
        break;
    case MONITOR_BODE_CH_PHASE_DEG:
        memcpy(data, &monitor_bode_phase_deg, sizeof(float));
        break;
    case MONITOR_BODE_CH_STATUS:
        memcpy(data, &monitor_bode_status, sizeof(float));
        break;
    case MONITOR_BODE_CH_SAMPLE_COUNT:
        memcpy(data, &monitor_bode_sample_count, sizeof(float));
        break;
    case MONITOR_BODE_CH_EXCITATION_AMPLITUDE:
        memcpy(data, &monitor_bode_excitation_amplitude, sizeof(float));
        break;
    case MONITOR_BODE_CH_SETTLE_CYCLES:
        memcpy(data, &monitor_bode_settle_cycles, sizeof(float));
        break;
    case MONITOR_BODE_CH_SAMPLE_CYCLES:
        memcpy(data, &monitor_bode_sample_cycles_param, sizeof(float));
        break;
    case MONITOR_BODE_CH_FREQ_MIN_HZ:
        memcpy(data, &monitor_bode_freq_min_hz, sizeof(float));
        break;
    case MONITOR_BODE_CH_FREQ_MAX_HZ:
        memcpy(data, &monitor_bode_freq_max_hz, sizeof(float));
        break;
    case MONITOR_BODE_CH_T_GAIN_DB:
        memcpy(data, &monitor_bode_t_gain_db, sizeof(float));
        break;
    case MONITOR_BODE_CH_T_PHASE_DEG:
        memcpy(data, &monitor_bode_t_phase_deg, sizeof(float));
        break;
    default:
        return RESULT_PAYLOAD_ERR;
    }
    return RESULT_SUCCESS;
}

uint16_t monitor_bode_channel_set(uint16_t channel, uint8_t type,
                                  const uint8_t *data, uint16_t data_len)
{
    uint16_t result = monitor_bode_validate_channel(channel, type, data_len);
    float value;

    if (result != RESULT_SUCCESS) {
        return result;
    }

    memcpy(&value, data, sizeof(value));
    if (!isfinite(value)) return RESULT_PAYLOAD_ERR;
    switch (channel) {
    case MONITOR_BODE_CH_FREQ_CTRL:
        /* 应用接管给定/使能后发布频率；采样计数与频点启动由控制环推进。
         * 不能在发布频率后重置解调状态，否则会覆盖ISR已启动的频点。 */
        if (value > 0.0f &&
            ((monitor_bode_freq_min_hz > 0.0f && value < monitor_bode_freq_min_hz) ||
             (monitor_bode_freq_max_hz > 0.0f && value > monitor_bode_freq_max_hz)))
            return RESULT_PAYLOAD_ERR;
        if (!monitor_bode_on_frequency_command(value)) return RESULT_SET_ERR;
        monitor_bode_freq_ctrl = value;
        s_bode.command_seq++;
        break;
    case MONITOR_BODE_CH_EXCITATION_AMPLITUDE:
        if (value <= 0.0f) return RESULT_PAYLOAD_ERR;
        monitor_bode_excitation_amplitude = s_excitation_limit > 0.0f
            ? fminf(value, s_excitation_limit) : value;
        break;
    case MONITOR_BODE_CH_SETTLE_CYCLES:
    case MONITOR_BODE_CH_SAMPLE_CYCLES:
        if (value < 1.0f || value > 65535.0f || floorf(value) != value)
            return RESULT_PAYLOAD_ERR;
        if (channel == MONITOR_BODE_CH_SETTLE_CYCLES) monitor_bode_settle_cycles = value;
        else monitor_bode_sample_cycles_param = value;
        break;
    case MONITOR_BODE_CH_FREQ_MIN_HZ:
        if (value < 0 || (monitor_bode_freq_max_hz > 0 && value >= monitor_bode_freq_max_hz))
            return RESULT_PAYLOAD_ERR;
        monitor_bode_freq_min_hz = value;
        break;
    case MONITOR_BODE_CH_FREQ_MAX_HZ:
        if (value <= monitor_bode_freq_min_hz) return RESULT_PAYLOAD_ERR;
        monitor_bode_freq_max_hz = value;
        break;
    default:
        return RESULT_PAYLOAD_ERR;
    }
    return RESULT_SUCCESS;
}

/* Bode channels need side-effect get/set (start sweep, update cfg), so they
 * override the automatic memory access the middleware applies to registry
 * entries. Registration happens before main(), no app code involved. */
static const uint16_t s_bode_handler_channels[] = {
    MONITOR_BODE_CH_FREQ_CTRL,
    MONITOR_BODE_CH_EXCITATION,
    MONITOR_BODE_CH_RESPONSE,
    MONITOR_BODE_CH_GAIN_DB,
    MONITOR_BODE_CH_PHASE_DEG,
    MONITOR_BODE_CH_STATUS,
    MONITOR_BODE_CH_SAMPLE_COUNT,
    MONITOR_BODE_CH_EXCITATION_AMPLITUDE,
    MONITOR_BODE_CH_SETTLE_CYCLES,
    MONITOR_BODE_CH_SAMPLE_CYCLES,
    MONITOR_BODE_CH_FREQ_MIN_HZ,
    MONITOR_BODE_CH_FREQ_MAX_HZ,
    MONITOR_BODE_CH_T_GAIN_DB,
    MONITOR_BODE_CH_T_PHASE_DEG,
};

void monitor_bode_register_handlers(void)
{
    static bool registered;
    if (registered) return;
    registered = true;
    for (uint32_t i = 0; i < sizeof(s_bode_handler_channels) / sizeof(s_bode_handler_channels[0]); i++) {
        monitor_channel_register_handler(s_bode_handler_channels[i],
                                         monitor_bode_channel_get,
                                         monitor_bode_channel_set);
    }
}

/* Keep hpm_apps' constructor-based registration; explicit calls from ports
 * (as used by some downstream projects) are idempotent thanks to the guard. */
__attribute__((constructor, used)) static void monitor_bode_register_handlers_ctor(void)
{
    monitor_bode_register_handlers();
}
