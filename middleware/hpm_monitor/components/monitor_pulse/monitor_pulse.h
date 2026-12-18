/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef __MONITOR_PULSE_H
#define __MONITOR_PULSE_H

#include <stdbool.h>
#include <stdint.h>
#include "monitor_profile.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Programmable pulse-disturbance generator (square / sine / triangle / sawtooth,
 * velocity-ring injection).
 *
 * The host tool writes waveform / baseline / disturbance / width / interval /
 * count / auto_restore / sine_freq_hz plus a command channel; the middleware
 * then drives the whole pulse sequence autonomously inside the real-time
 * control loop. The application only has to call monitor_pulse_update() every
 * control period and add monitor_pulse_get_excitation_limited() to the speed
 * reference.
 *
 * Channel layout mirrors monitor_bode: each parameter/state is a monitor
 * channel registered via MONITOR_DEFINE_GLOBAL_VAR, so the host talks to the
 * generator with standard SETVALUE/GETVALUE — no extra protocol needed.
 */

#ifndef MONITOR_PULSE_BASE_CHANNEL
#define MONITOR_PULSE_BASE_CHANNEL              (224U)
#endif

/* Writable configuration channels (host SETVALUE) */
#define MONITOR_PULSE_CH_COMMAND                (MONITOR_PULSE_BASE_CHANNEL + 0U)
#define MONITOR_PULSE_CH_BASELINE               (MONITOR_PULSE_BASE_CHANNEL + 1U)
#define MONITOR_PULSE_CH_DISTURBANCE            (MONITOR_PULSE_BASE_CHANNEL + 2U)
#define MONITOR_PULSE_CH_WIDTH_MS               (MONITOR_PULSE_BASE_CHANNEL + 3U)
#define MONITOR_PULSE_CH_INTERVAL_MS            (MONITOR_PULSE_BASE_CHANNEL + 4U)
#define MONITOR_PULSE_CH_COUNT                  (MONITOR_PULSE_BASE_CHANNEL + 5U)
#define MONITOR_PULSE_CH_AUTO_RESTORE           (MONITOR_PULSE_BASE_CHANNEL + 6U)
/* Read-only status channels (host GETVALUE) */
#define MONITOR_PULSE_CH_STATUS                 (MONITOR_PULSE_BASE_CHANNEL + 7U)
#define MONITOR_PULSE_CH_EXCITATION             (MONITOR_PULSE_BASE_CHANNEL + 8U)
#define MONITOR_PULSE_CH_PHASE_INDEX            (MONITOR_PULSE_BASE_CHANNEL + 9U)
#define MONITOR_PULSE_CH_ELAPSED_MS             (MONITOR_PULSE_BASE_CHANNEL + 10U)
/* Writable waveform selection (host SETVALUE) — added for sine-wave support */
#define MONITOR_PULSE_CH_WAVEFORM               (MONITOR_PULSE_BASE_CHANNEL + 11U)
/* Writable frequency in Hz (host SETVALUE). For non-step waveforms this is the
   oscillation frequency; for PRBS it is the bit clock rate. */
#define MONITOR_PULSE_CH_SINE_FREQ_HZ           (MONITOR_PULSE_BASE_CHANNEL + 12U)
/* Writable PRBS order n (4-11, default 7), only meaningful when WAVEFORM=5 */
#define MONITOR_PULSE_CH_PRBS_ORDER             (MONITOR_PULSE_BASE_CHANNEL + 13U)
#define MONITOR_PULSE_CHANNEL_MAX               MONITOR_PULSE_CH_PRBS_ORDER

/* Waveform type written to MONITOR_PULSE_CH_WAVEFORM */
#define MONITOR_PULSE_WAVEFORM_STEP             (0.0f)   /* step (constant, no oscillation) */
#define MONITOR_PULSE_WAVEFORM_SQUARE           (1.0f)   /* square-wave burst              */
#define MONITOR_PULSE_WAVEFORM_SINE             (2.0f)   /* sine-wave burst                */
#define MONITOR_PULSE_WAVEFORM_TRIANGLE         (3.0f)   /* triangle-wave burst            */
#define MONITOR_PULSE_WAVEFORM_SAWTOOTH         (4.0f)   /* sawtooth-wave burst            */
#define MONITOR_PULSE_WAVEFORM_PRBS             (5.0f)   /* pseudo-random binary sequence  */   /* sawtooth-wave burst            */

/* Values written to MONITOR_PULSE_CH_COMMAND (compared as float) */
#define MONITOR_PULSE_CMD_CONFIG                (0.0f)   /* latch params, arm idle */
#define MONITOR_PULSE_CMD_START                 (1.0f)   /* start pulse sequence  */
#define MONITOR_PULSE_CMD_STOP                  (2.0f)   /* abort sequence        */

typedef enum {
    MONITOR_PULSE_STATUS_IDLE = 0,
    MONITOR_PULSE_STATUS_RUNNING = 1,
    MONITOR_PULSE_STATUS_DONE = 2,
    MONITOR_PULSE_STATUS_STOPPED = 3,
} monitor_pulse_status_t;

typedef struct {
    float sample_period_s;   /* control-loop period, injected by update() caller */
    float baseline;          /* value output outside pulse windows / sine offset */
    float disturbance;       /* pulse magnitude or sine amplitude                */
    float width_ms;          /* pulse width / sine burst duration                */
    float interval_ms;       /* gap between consecutive pulses (0 = back-to-back) */
    uint16_t count;          /* number of pulses / sine bursts in the sequence   */
    bool auto_restore;       /* return to baseline when sequence finishes        */
    float waveform;          /* MONITOR_PULSE_WAVEFORM_* (0=step … 5=PRBS)          */
    float sine_freq_hz;      /* oscillation / bit-clock frequency in Hz             */
    uint8_t prbs_order;      /* PRBS order n (4-11, default 7)                      */
} monitor_pulse_config_t;

void monitor_pulse_init(const monitor_pulse_config_t *config);
void monitor_pulse_stop(void);
void monitor_pulse_set_sample_period(float sample_period_s);

/* Call once per control period; advances the state machine and updates the
 * excitation output. When enabled is false the sequence is force-stopped. */
void monitor_pulse_update(bool enabled);

/* Current disturbance output. _limited applies a symmetric clamp. */
float monitor_pulse_get_excitation(void);
float monitor_pulse_get_excitation_limited(float limit_abs);

float monitor_pulse_get_status(void);
float monitor_pulse_get_phase_index(void);
float monitor_pulse_get_elapsed_ms(void);

/* Channel callbacks — self-registered by the component before main(), so the
 * middleware routes these channels here instead of plain memory access. */
bool monitor_pulse_is_channel(uint16_t channel);
uint16_t monitor_pulse_channel_get(uint16_t channel, uint8_t type,
                                   uint8_t *data, uint16_t data_len);
uint16_t monitor_pulse_channel_set(uint16_t channel, uint8_t type,
                                   const uint8_t *data, uint16_t data_len);

/* Weak hooks: override to reset application-specific state when a pulse
 * sequence starts / finishes (e.g. speed regulator integrators). */
void monitor_pulse_on_start(void);
void monitor_pulse_on_finish(void);

#ifdef __cplusplus
}
#endif

#endif /* __MONITOR_PULSE_H */
