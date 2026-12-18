/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef __MONITOR_BODE_H
#define __MONITOR_BODE_H

#include <stdbool.h>
#include <stdint.h>
#include "monitor_profile.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef MONITOR_BODE_BASE_CHANNEL
#define MONITOR_BODE_BASE_CHANNEL              (240U)
#endif

#define MONITOR_BODE_CH_FREQ_CTRL              (MONITOR_BODE_BASE_CHANNEL + 0U)
#define MONITOR_BODE_CH_EXCITATION             (MONITOR_BODE_BASE_CHANNEL + 1U)
#define MONITOR_BODE_CH_RESPONSE               (MONITOR_BODE_BASE_CHANNEL + 2U)
#define MONITOR_BODE_CH_GAIN_DB                (MONITOR_BODE_BASE_CHANNEL + 3U)
#define MONITOR_BODE_CH_PHASE_DEG              (MONITOR_BODE_BASE_CHANNEL + 4U)
#define MONITOR_BODE_CH_STATUS                 (MONITOR_BODE_BASE_CHANNEL + 5U)
#define MONITOR_BODE_CH_SAMPLE_COUNT           (MONITOR_BODE_BASE_CHANNEL + 6U)
#define MONITOR_BODE_CH_EXCITATION_AMPLITUDE   (MONITOR_BODE_BASE_CHANNEL + 7U)
#define MONITOR_BODE_CH_SETTLE_CYCLES          (MONITOR_BODE_BASE_CHANNEL + 8U)
#define MONITOR_BODE_CH_SAMPLE_CYCLES          (MONITOR_BODE_BASE_CHANNEL + 9U)
#define MONITOR_BODE_CH_FREQ_MIN_HZ            (MONITOR_BODE_BASE_CHANNEL + 10U)
#define MONITOR_BODE_CH_FREQ_MAX_HZ            (MONITOR_BODE_BASE_CHANNEL + 11U)
/* 252/253：始终保存闭环 T，便于和 243/244 的 L 对照。
 * 上位机已同时读取 252/253；旧上位机仍只轮询 240~251，读不到这两路。 */
#define MONITOR_BODE_CH_T_GAIN_DB              (MONITOR_BODE_BASE_CHANNEL + 12U)
#define MONITOR_BODE_CH_T_PHASE_DEG            (MONITOR_BODE_BASE_CHANNEL + 13U)
#define MONITOR_BODE_CHANNEL_MAX               MONITOR_BODE_CH_T_PHASE_DEG

typedef enum {
    MONITOR_BODE_STATUS_IDLE = 0,
    MONITOR_BODE_STATUS_RUNNING = 1,
    MONITOR_BODE_STATUS_DONE = 2,
    MONITOR_BODE_STATUS_ERROR = 3,
} monitor_bode_status_t;

typedef struct {
    float sample_period_s;
    float freq_min_hz;
    float freq_max_hz;
    float excitation_amplitude;
    uint16_t settle_cycles;
    uint16_t sample_cycles;
    uint32_t min_sample_count;
    uint32_t max_sample_count;
} monitor_bode_config_t;

void monitor_bode_init(const monitor_bode_config_t *config);
void monitor_bode_stop(void);
/* Startup before control interrupts; register explicitly for C runtimes without constructors. */
void monitor_bode_register_handlers(void);
void monitor_bode_set_excitation_limit(float limit_abs);
void monitor_bode_invalidate(void);
/* Application interlock: also reports ERROR while idle, until application releases it. */
void monitor_bode_abort(void);
void monitor_bode_set_sample_period(float sample_period_s);
/* 双通道开环测量：两段式调用，保证 y[n] 与 e[n] 是同一拍。
 *   1) exc = monitor_bode_step(fs, enabled);   // 生成本拍 u[n]
 *   2) 调用方把 exc 施加到参考，并计算 e = Ref - Fbk
 *   3) monitor_bode_accumulate(y, e);          // 同一拍累加
 * 固定：243/244 报 L = Y/E，252/253 报闭环 T = Y/U；e 必须有效。 */
float monitor_bode_step(float spd_freq_hz, bool enabled);
void monitor_bode_accumulate(float response, float error);
/* Legacy single-call API: cannot separate L/T; kept for existing applications. */
void monitor_bode_update(float response, float spd_freq_hz, bool enabled);
void monitor_bode_report(void);

float monitor_bode_get_excitation(void);
float monitor_bode_get_excitation_limited(float limit_abs);
float monitor_bode_get_freq_ctrl(void);
float monitor_bode_get_gain_db(void);
float monitor_bode_get_phase_deg(void);
/* 闭环 T 的幅相（252/253，与 243/244 的 L 同一次扫频）。 */
float monitor_bode_get_t_gain_db(void);
float monitor_bode_get_t_phase_deg(void);
float monitor_bode_get_status(void);
float monitor_bode_get_sample_count(void);

bool monitor_bode_is_channel(uint16_t channel);
uint16_t monitor_bode_channel_get(uint16_t channel, uint8_t type,
                                  uint8_t *data, uint16_t data_len);
uint16_t monitor_bode_channel_set(uint16_t channel, uint8_t type,
                                  const uint8_t *data, uint16_t data_len);

/* User-overridable callback: called when a new frequency sweep starts.
 * Override with a custom implementation to reset application-specific
 * state (e.g. speed regulator integrators). */
void monitor_bode_on_new_sweep(void);
/* SET频率时在通信上下文调用；应用准备好使能/给定后才接受命令。 */
bool monitor_bode_on_frequency_command(float frequency_hz);

#ifdef __cplusplus
}
#endif

#endif /* __MONITOR_BODE_H */
