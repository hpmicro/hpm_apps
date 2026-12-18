/*
 * Copyright (c) 2023-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "motor_profile_config.h"
/* Generated projects may list both encoder drivers. Keep RS485 transport
 * and its diagnostics out of the QEI firmware, without regenerating SES. */
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
#pragma GCC optimize ("O3")
#endif
#include "motor_drv_encoder.h"
#include "motor_sei_drv.h"
#include "motor_hardware_config.h"
#include "sei_abs_stream.h"
#include "bldc_foc.h"
#include "motor_ipc_shm.h"
#include "board.h"
#include "hpm_gpio_drv.h"
#include "hpm_uart_drv.h"
#include "hpm_dmav2_drv.h"
#include "hpm_dmamux_drv.h"
#include "hpm_gptmr_drv.h"
#include "hpm_clock_drv.h"
#include "hpm_mcl_common.h"
#include "hpm_interrupt.h"
#include <string.h>
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
/* Source-local real-time optimization; keep SES/CMake and QEI unchanged. */
#pragma GCC optimize ("O3")
#endif

/* Source-local transport configuration. */
#ifndef SEI_TRACE_CAP
#define SEI_TRACE_CAP 512
#endif

/* Retry count for a CRC-validated ABS read. The FOC ISR calls get_theta()
 * every 8th PWM tick; each attempt is bounded (~100-140us), so 3 attempts
 * stay inside the decimated ISR budget while rejecting corrupted frames. */
#define SEI_READ_RETRY            (3U)

/* One selector for per-axis DMA-chain reads; the FOC rate stays at 16 kHz.
 * Existing builds that specify only the old decimator remain supported. */
#if !defined(SH60_RS485_READ_HZ) && !defined(SEI_GET_THETA_DECIMATE)
#define SH60_RS485_READ_HZ        (MOTOR_CONTROL_FREQUENCY_HZ)
#endif
#ifndef SEI_GET_THETA_DECIMATE
#define SEI_GET_THETA_DECIMATE    (MOTOR_CONTROL_FREQUENCY_HZ / SH60_RS485_READ_HZ)
#endif
#if (SEI_GET_THETA_DECIMATE < 1U)
#error "SEI_GET_THETA_DECIMATE must be at least 1"
#endif
#if ((MOTOR_CONTROL_FREQUENCY_HZ % SEI_GET_THETA_DECIMATE) != 0U)
#error "SEI_GET_THETA_DECIMATE must divide the 16 kHz FOC frequency"
#endif
#ifndef SH60_RS485_READ_HZ
#define SH60_RS485_READ_HZ        (MOTOR_CONTROL_FREQUENCY_HZ / SEI_GET_THETA_DECIMATE)
#endif
#if ((SH60_RS485_READ_HZ != 2000U) && \
     (SH60_RS485_READ_HZ != 4000U) && \
     (SH60_RS485_READ_HZ != 8000U) && \
     (SH60_RS485_READ_HZ != MOTOR_CONTROL_FREQUENCY_HZ))
#error "SH60_RS485_READ_HZ supports only 2000, 4000, 8000, or 16000 Hz"
#endif
#if (SEI_GET_THETA_DECIMATE != (MOTOR_CONTROL_FREQUENCY_HZ / SH60_RS485_READ_HZ))
#error "SH60_RS485_READ_HZ and SEI_GET_THETA_DECIMATE disagree"
#endif

#define SEI_READ_FREQUENCY_HZ     (MOTOR_CONTROL_FREQUENCY_HZ / SEI_GET_THETA_DECIMATE)



/* At 16 kHz a low-speed SH60 move advances only a few encoder counts per
 * sample.  Keep every frame for commutation, but calculate speed over four
 * frames (250 us).  Lower read rates already have a sufficiently large
 * count delta and retain their established single-frame estimate. */
#ifndef SEI_DMA_CHAIN_SPEED_DECIMATE
#if (SEI_GET_THETA_DECIMATE == 1U)
#define SEI_DMA_CHAIN_SPEED_DECIMATE (4U)
#else
#define SEI_DMA_CHAIN_SPEED_DECIMATE (1U)
#endif
#endif
#if (SEI_DMA_CHAIN_SPEED_DECIMATE < 1U)
#error "SEI_DMA_CHAIN_SPEED_DECIMATE must be at least 1"
#endif

/* Physical-plausibility bounds for the DMA-chain speed decimation.  A single
 * decimation window is 250 us at 16 kHz; no rotor in commissioning (target
 * <=1 rps, pass boundary 3 rps) moves more than a few milliradians in it.
 * A stray/garbled chain frame or one shot of an encoder turnover glitch can
 * publish a wrap or an implausible delta -> reject and rebase instead of
 * feeding a fake velocity (or wrong electrical zero) into the loop. */
#ifndef SEI_DMA_CHAIN_WINDOW_DELTA_MAX_RAD
/* ~0.2 rad per 250 us window == ~127 rps equivalent: far above any real
 * commissioning speed, small enough to catch a full-turn garbage jump. */
#define SEI_DMA_CHAIN_WINDOW_DELTA_MAX_RAD (0.2f)
#endif
#ifndef SEI_DMA_CHAIN_SPEED_CAP_RAD_S
/* Allow the motor's rated 3000 rpm with 20% estimator margin. The former
 * 75 rad/s cap rejected valid 20 r/s (125.7 rad/s) feedback as corruption. */
#define SEI_DMA_CHAIN_SPEED_CAP_RAD_S \
    ((float)BLDC_FOC_MOTOR_MAX_RPM * (float)MCL_2PI * 1.2f / 60.0f)
#endif



/* FOC ISR period (s). Must match PWM_FREQUENCY in motor_drv_pwm.h (16000 Hz).
 * Used only to interpolate the electrical angle between decimated RS485 reads so
 * the MCL per-tick speed estimator keeps seeing a continuously advancing angle
 * (a held angle would make the speed estimate collapse to ~0). */
#define SEI_FOC_PERIOD_S          (1.0f / (float)MOTOR_CONTROL_FREQUENCY_HZ)

/* Plausibility bound for the ABS count change between consecutive reads.
 * It must scale with the selected 2/4/8/16 kHz read rate: a fixed 6000-count
 * limit admits a 91.5 rps false step at 2 kHz and an even worse equivalent at
 * higher rates. Use the selected motor's rated speed, not the former 10 r/s
 * commissioning bound. The 128-count margin covers reply/FOC phase jitter.
 * Configure this in source; no SES/CMake regeneration is needed. */
#ifndef SH60_SEI_MAX_SPEED_RPS
#define SH60_SEI_MAX_SPEED_RPS       ((BLDC_FOC_MOTOR_MAX_RPM + MOTOR_SECONDS_PER_MINUTE - 1U) / MOTOR_SECONDS_PER_MINUTE)
#endif
#define SEI_MAX_ABS_DELTA_PER_READ \
    (((SEI_SINGLE_TURN_RESOLUTION * SH60_SEI_MAX_SPEED_RPS * SEI_GET_THETA_DECIMATE) / MOTOR_CONTROL_FREQUENCY_HZ) + SEI_POSITION_JITTER_MARGIN_COUNTS)



/* Alignment vs FOC-ISR RS485 bus arbitration — see motor_sei_drv.h.
 * Defined here; consumed by the get_theta callbacks below and by the FOC ISR
 * in motor_drv_adc.c. */
volatile bool g_sei_align_active[MOTOR_AXIS_CAPACITY] = {false, false, false, false};
volatile bool g_sei_in_foc_isr[MOTOR_AXIS_CAPACITY]   = {false, false, false, false};
static volatile uint32_t g_sei_foc_cycle;

/* RX capture: end a frame on an inter-byte gap, with a large safety bound.
 * At 2.5Mbps one byte is ~4us; the gap threshold (~24us) is far larger than
 * the inter-byte spacing, so back-to-back bytes are never split. */
#define SEI_INTERBYTE_GAP         800U      /* loop iterations ~= end-of-frame gap */
#define SEI_RX_TOTAL_TIMEOUT      200000U   /* safety bound for RX capture         */

/* UART mapping for each motor (RS485 with DE pin control),
 * per 编码器资料/RS485编码器引脚对应关系.txt (matches original QEI connector):
 * Motor 0: UART1  on PC05(DE), PC06(RX), PC07(TX)
 * Motor 1: UART3  on PC13(DE), PC14(RX), PC15(TX)
 * Motor 2: UART15 on PD29(DE), PD30(RX), PD31(TX)
 * Motor 3: UART13 on PD21(DE), PD22(RX), PD23(TX)
 */

/* XDMA channels are deliberately kept away from the board sample's 30/31
 * convention and from the motor ADC DMA channel.  One receive channel is
 * reserved for each independent RS485 UART, so the four buses can later run
 * in parallel without serialising CPU copies. */


/* Both HPM6E80 DMAMUX banks accept GPTMR sources.  This transport uses HDMA
 * for timed DE/TX because it preserves the UART destination handshake; XDMA
 * remains dedicated to the four UART RX linked rings. */

/* Legacy one-shot capture has room for a possible turnaround byte. This is
 * capture capacity, NOT the SH60 ID0 wire-frame length (CF,SF,ABS[3],CRC=6).
 * Keep its existing capacity; continuous DMA must use the protocol length. */
#define SEI_DMA_FRAME_BYTES        (7U)
/* A seven-byte block drifts against six-byte replies: one publication waits
 * for the next reply's first byte, and every sixth block contains two frame
 * endings. The last position then spans a different physical interval from
 * its FOC publication timestamp. Dividing by that timestamp and holding the
 * result biases low-rate speed feedback (M0 2 kHz: .410 vs .500 r/s command).
 * Matching the block to the wire frame removes the periodic timing mismatch;
 * the sliding CRC parser still handles a shifted/lost/corrupt byte. */
#define SEI_DMA_CHAIN_BLOCK_BYTES  SEI_ABS_FRAME_BYTES
#define SEI_DMA_TIMEOUT_TICKS      (8U) /* one 2 kHz polling period        */

/* GPTMR2 ch0 is the existing 1-ms motor timer.  The other channels provide
 * deterministic DE-high / command / DE-low events for the chain transport. */

#define SEI_CHAIN_DE_SETUP_US       (2U)
#define SEI_CHAIN_DE_RELEASE_US     (9U)
#define SEI_DMA_PING_PONG_COUNT     (2U)
/* GPTMR CMP0 flags are W1C and otherwise remain asserted after the first
 * compare.  Keep this explicit in the commissioning service; the final
 * no-CPU chain can give this write its own DMA pulse. */
#define SEI_CHAIN_TIMER_CMP0_FLAGS  (GPTMR_CH_CMP_STAT_MASK(SEI_CHAIN_TIMER_DE_HIGH_CH, 0U) | \
    GPTMR_CH_CMP_STAT_MASK(SEI_CHAIN_TIMER_TX_CH, 0U) | \
    GPTMR_CH_CMP_STAT_MASK(SEI_CHAIN_TIMER_DE_LOW_CH, 0U))

#define SEI_MOTOR0_ADDR            (0x01U)
#define SEI_MOTOR1_ADDR            (0x02U)
#define SEI_MOTOR2_ADDR            (0x03U)
#define SEI_MOTOR3_ADDR            (0x04U)

/* Bring-up codes/bit positions are stable diagnostic ABI, not DMA channel IDs. */
#define SEI_CHAIN_ERROR_UART_INIT_BASE   0x08U
#define SEI_CHAIN_ERROR_RX_DESC0_BASE    0x10U
#define SEI_CHAIN_ERROR_RX_DESC1_BASE    0x20U
#define SEI_CHAIN_ERROR_RX_CHANNEL_BASE  0x30U
#define SEI_CHAIN_ERROR_PROTOCOL_SELFTEST 0x80000000U
#define SEI_CHAIN_ERROR_NO_UART       0x01U
#define SEI_CHAIN_ERROR_DE_HIGH_BASE  0x40U
#define SEI_CHAIN_ERROR_DE_LOW_BASE   0x42U
#define SEI_CHAIN_ERROR_DE_BANK       0x44U
#define SEI_CHAIN_ERROR_TX_BASE       0x50U
#define SEI_CHAIN_ERROR_TIMER         0x60U
/* Fixed diagnostic wire/debug layout: four physical-channel bits per RX
 * stage. Preserve positions when changing the active logical axis count. */
#define SEI_CHAIN_STATE_RX_DESC0_SHIFT 0U
#define SEI_CHAIN_STATE_RX_DESC1_SHIFT 4U
#define SEI_CHAIN_STATE_RX_CHANNEL_SHIFT 8U
#define SEI_CHAIN_STATE_UART_SHIFT 12U
#define SEI_CHAIN_STATE_CHANNEL_BIT(stage, channel) (1UL << ((stage) + (channel)))
#define SEI_CHAIN_STATE_DE_HIGH_SHIFT 16U
#define SEI_CHAIN_STATE_DE_LOW_SHIFT  18U
#define SEI_CHAIN_STATE_TX_SHIFT      20U
#define SEI_CHAIN_STATE_TIMER_VALID   (1UL << 24U)
#define SEI_CHAIN_STATE_DE_HIGH_TIMER (1UL << 25U)
#define SEI_CHAIN_STATE_TX_TIMER      (1UL << 26U)
#define SEI_CHAIN_STATE_DE_LOW_TIMER  (1UL << 27U)
#define SEI_CHAIN_STATE_STARTED       (1UL << 30U)
#define SEI_CHAIN_DE_ASSERT_US        1U

extern float abs_position_theta_motor0;
extern float abs_position_theta_motor1;
extern float abs_position_theta_motor2;
extern float abs_position_theta_motor3;

/* The encoder callbacks are indexed by physical UART channel, while the
 * position zero belongs to the logical PWM axis. Resolve the owner through
 * the same axis-to-channel map used when binding the callbacks. */
static float sei_position_zero_for_channel(uint32_t channel)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    static float *const axis_zero[MOTOR_AXIS_CAPACITY] = {
        &abs_position_theta_motor0, &abs_position_theta_motor1,
        &abs_position_theta_motor2, &abs_position_theta_motor3,
    };
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
        if (g_rs485_channel_for_axis[axis] == channel) {
            return *axis_zero[axis];
        }
    }
#else
    /* Some existing SES projects compile both backends. The inactive SEI
     * backend must not depend on a profile-specific mapping in QEI builds. */
    (void)channel;
#endif
    return 0.0f;
}

typedef struct {
    uint32_t prev_abs_count;
    int64_t position_count; /* Core1-owned; int32 overflowed after 16384 turns. */
    uint32_t position_prev_count;
    bool position_valid;
    float prev_theta;            /* last angle returned to FOC (interpolated)      */
    float est_speed;             /* estimated electrical speed (rad/s) for interp  */
    float last_raw_abs_theta;    /* last true electrical angle from RS485 read     */
    uint32_t ticks_since_read;   /* FOC ticks since last successful RS485 read     */
    uint32_t read_div;           /* decimation counter (replaces per-func static)  */
    uint32_t est_skip;           /* # do_reads to skip est_speed update after align */
    uint32_t large_delta_candidate; /* candidate absolute count for safe re-sync */
    uint8_t large_delta_streak;  /* consecutive plausible candidate observations  */
    bool abs_resynced;           /* consumer must reset interpolation/est_speed   */
    bool theta_valid;
    bool uart_initialized;
    UART_Type *uart_base;
    uint32_t uart_clk;
    float theta_direction;
    uint8_t motor_idx;
    uint8_t dma_channel;
    uint32_t dma_request;
    uint32_t dma_age_ticks;
    bool dma_pending;
    uint8_t dma_active_buf;
    uint8_t dma_last_consumed_buf;
    sei_abs_stream_t dma_chain_stream;
    /* DMA-chain producer/consumer sequence.  The DMA descriptor itself owns
     * the ping-pong buffers; this counter only publishes an already validated
     * frame to the FOC angle estimator. */
    uint32_t dma_chain_sample_seq;
    /* Lifetime validity is independent of this wrapping uint32 sequence.
     * Zero is a normal sequence value after ~74.6 h at 16 kHz, not a reset.
     * Set only after a fully accepted frame; CRC/candidate/race paths cannot
     * refresh this flag or dma_chain_last_valid_cycle. */
    bool dma_chain_sample_valid;
    uint32_t dma_chain_last_valid_cycle;
    uint32_t dma_chain_seen_seq;
    /* DMA-chain position is published for every frame.  Speed may use a
     * longer finite difference at the highest read rate, avoiding quantised
     * one-frame velocity steps near zero speed without reducing commutation
     * angle bandwidth. */
    uint32_t dma_chain_speed_ticks;
    /* Number of 16 kHz FOC intervals since dma_chain_speed_anchor_theta.
     * This is deliberately independent from the number of received frames:
     * at 2/4/8 kHz one fresh DMA frame spans 8/4/2 FOC intervals. */
    uint32_t dma_chain_speed_elapsed_ticks;
    uint32_t dma_chain_speed_anchor_cycle; /* FOC publication time, uint32 wrap safe. */
    float dma_chain_speed_anchor_theta;
    /* Quarantine anomalous acquisition; never expose this to FOC/position. */
    uint32_t dma_chain_candidate_count;
    uint32_t dma_chain_candidate_cycle;
    bool dma_chain_candidate_valid;
} sei_ctx_t;

/* Local angle helpers (avoid depending on MCL-internal macros here). */
static inline float sei_wrap_pi(float x)
{
    while (x > (float)MCL_PI)      x -= (float)MCL_2PI;
    while (x < -(float)MCL_PI)     x += (float)MCL_2PI;
    return x;
}
static inline float sei_mod_range(float x, float lo, float hi)
{
    float range = hi - lo;
    while (x >= hi) x -= range;
    while (x <  lo) x += range;
    return x;
}

/* Persistent per-channel diagnostics, readable via J-Link (no serial needed) */
typedef struct {
    uint32_t cmd_cnt;       /* total commands sent                       */
    uint32_t ok_cnt;        /* 5-byte frame, or 6-byte with CRC match    */
    uint32_t no_reply_cnt;  /* <5 bytes received                         */
    uint32_t crc_fail_cnt;  /* 6 bytes received but no CRC variant matched */
    uint32_t abs_pos;       /* last successful abs position              */
    uint8_t  alm;           /* last status/alarm byte                    */
    uint8_t  crc_recv;      /* last CRC byte received (0 if <6 bytes)    */
    uint8_t  crc_calc;      /* last CRC byte computed                    */
    uint8_t  crc_ok;        /* last CRC result (0/1)                     */
    uint8_t  cf;            /* last CF echo byte                         */
    uint8_t  rx_len;        /* last number of bytes received             */
    uint8_t  raw[8];        /* last raw received bytes                   */
    uint8_t  crc_mask;      /* which CRC variant matched (see sei_parse_abs) */
} sei_diag_t;

static sei_diag_t sei_diag[MOTOR_AXIS_CAPACITY];

/* Last CRC-validated ABS count per channel, published for J-Link read-back
 * (diagnose whether the raw encoder position is stable while the motor idles). */
volatile uint32_t g_sei_last_abs_motor0 = 0;
volatile uint32_t g_sei_last_abs_motor1 = 0;
volatile uint32_t g_sei_last_abs_motor2 = 0;
volatile uint32_t g_sei_last_abs_motor3 = 0;
/* Live SEI link statistics, updated from the FOC get_theta path so the host can
 * quantify bad-frame rate over J-Link: [0]=total reads, [1]=CRC-fail/retry,
 * [2]=no-reply (read failed), [3]=accepted reads. */
volatile uint32_t g_sei_stats[SEI_STAT_COUNT] = {0, 0, 0, 0};
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_dma_stats[MOTOR_AXIS_CAPACITY][SEI_DMA_STAT_COUNT];
static uint32_t s_chain_delta_reject[MOTOR_AXIS_CAPACITY];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_dma_cross_boundary_frames[MOTOR_AXIS_CAPACITY];
/* J-Link reads this mirror while Core0 remains running. Core1's cached
 * g_sei_last_abs_motorN variables are not reliable through system-bus reads. */
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_last_abs_readback[MOTOR_AXIS_CAPACITY];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_dma_remaining[MOTOR_AXIS_CAPACITY];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_dma_chain_state;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_dma_chain_error;
volatile uint32_t g_sei_dma_channel_error[MOTOR_AXIS_CAPACITY];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_dma_chain_init_called;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_dma_chain_first_valid_mask;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_dma_chain_startup_status;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_dma_chain_uart_status[MOTOR_AXIS_CAPACITY];
/* Diagnostics for the est_speed spikes: peak |est_speed| and peak abs-count
 * delta between consecutive accepted reads, plus how many deltas exceeded the
 * 6000-count plausibility bound (retried). */
volatile float g_sei_est_speed_max = 0.0f;
volatile uint32_t g_sei_abs_delta_max = 0;
volatile uint32_t g_sei_abs_delta_reject_cnt = 0;
/* Co-run forensics: expose each axis' live DMA-chain speed estimate and a
 * short event ring so J-Link can tell whether the FOC loop feeds a real
 * (non-zero) speed during the four-axis run, and see exactly which physical
 * samples preceded a spurious negative speed report.  Placed in non-cacheable
 * RAM so a debugger halt reads current values, not stale cache lines. */
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile float g_sei_est_speed_exposed[MOTOR_AXIS_CAPACITY];
/* Co-run health counters: how many chain frames actually drove a speed anchor
 * vs. how many were discarded as a rebase.  In simultaneous four-axis DMA the
 * shared GPTMR handshake can deliver one axis' frame a tick late; the consumer
 * then treats sample_gap!=1 as a rebase and clears est_speed, so a starved axis
 * sees ~0 speed and the speed PI rails to the current limit (crawl/stall). */
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_chain_newframe[MOTOR_AXIS_CAPACITY];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_chain_anchor_ok[MOTOR_AXIS_CAPACITY];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_chain_rebase_total[MOTOR_AXIS_CAPACITY];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_rebase_cnt[MOTOR_AXIS_CAPACITY];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_trace_head[MOTOR_AXIS_CAPACITY];

ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_sei_trace_cycle[MOTOR_AXIS_CAPACITY][SEI_TRACE_CAP];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile int32_t g_sei_trace_ticks[MOTOR_AXIS_CAPACITY][SEI_TRACE_CAP];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile int32_t g_sei_trace_cnt_delta[MOTOR_AXIS_CAPACITY][SEI_TRACE_CAP];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile float g_sei_trace_est[MOTOR_AXIS_CAPACITY][SEI_TRACE_CAP];
/* Snapshot of the exact sample which set g_sei_est_speed_max.  This is
 * diagnostic-only and lets J-Link distinguish a timing-state error from an
 * on-wire angle jump without printing from the FOC ISR. */
volatile float g_sei_speed_peak_dt = 0.0f;
volatile float g_sei_speed_peak_delta = 0.0f;
volatile uint32_t g_sei_speed_peak_ticks = 0U;
volatile uint32_t g_sei_speed_peak_read_div = 0U;
volatile uint32_t g_sei_speed_peak_abs_count = 0U;
volatile uint32_t g_sei_speed_peak_prev_abs_count = 0U;
/* One global peak obscures which axis injected a bad speed estimate.  Keep a
 * per-axis, non-cacheable snapshot for four-axis DMA commissioning. */
typedef struct {
    volatile uint32_t accepted_count;
    volatile uint32_t abs_count;
    volatile uint32_t prev_abs_count;
    volatile int32_t count_delta;
    volatile uint32_t ticks_since_read;
    volatile uint32_t read_div;
    volatile uint32_t dma_age_ticks;
    volatile float est_speed;
    volatile float peak_abs_speed;
    volatile uint32_t peak_abs_count;
    volatile uint32_t peak_prev_abs_count;
    volatile int32_t peak_count_delta;
    volatile uint32_t peak_ticks_since_read;
} sei_dma_speed_diag_t;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sei_dma_speed_diag_t g_sei_dma_speed_diag[MOTOR_AXIS_CAPACITY];
/* Last physical UART capture.  Kept as public volatile data so J-Link can
 * diagnose an on-wire frame without altering the FOC execution path. */
volatile uint8_t g_sei_last_rx_raw[8] = {0};
volatile uint8_t g_sei_last_rx_len = 0;

static sei_ctx_t sei_ctx_motor0;
static sei_ctx_t sei_ctx_motor1;
static sei_ctx_t sei_ctx_motor2;
static sei_ctx_t sei_ctx_motor3;

/* DMA-visible complete physical frame storage (turnaround + ID0 + CRC). */
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
static volatile uint8_t sei_dma_rx_buf[MOTOR_AXIS_CAPACITY][SEI_DMA_FRAME_BYTES];
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(DMA_LINKED_DESCRIPTOR_ALIGN)
static dma_linked_descriptor_t sei_dma_chain_rx_desc[MOTOR_AXIS_CAPACITY][SEI_DMA_PING_PONG_COUNT];
/* One self-linked descriptor per timed DE/TX pulse.  Unlike INFINITELOOP,
 * this explicitly reloads the single transfer after every GPTMR request. */
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(DMA_LINKED_DESCRIPTOR_ALIGN)
static dma_linked_descriptor_t sei_dma_chain_pulse_desc[SEI_DMA_PULSE_COUNT];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
static volatile uint8_t sei_dma_chain_rx_buf[MOTOR_AXIS_CAPACITY][SEI_DMA_PING_PONG_COUNT][SEI_DMA_CHAIN_BLOCK_BYTES];
ATTR_PLACE_AT_NONCACHEABLE_INIT_WITH_ALIGNMENT(4)
static const uint8_t sei_dma_chain_cmd[MOTOR_AXIS_CAPACITY] = {
    SEI_CMD_READ_ABS, SEI_CMD_READ_ABS, SEI_CMD_READ_ABS, SEI_CMD_READ_ABS
};
/* DMA reads these masks when GPTMR asserts DE.  They are assembled from the
 * UARTs actually initialised, allowing a safe single-axis commissioning run
 * without toggling DE for the other three transceivers. */
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
static uint32_t sei_dma_chain_de_mask[SEI_DE_GPIO_BANK_COUNT];
static bool sei_dma_chain_started;
#endif

/* Physical RS485 channel wiring. Runtime contexts and ISR callbacks retain
 * their existing addresses/ownership; only startup configuration is shared. */
typedef struct {
    sei_ctx_t *ctx;
    UART_Type *uart;
    uint32_t clock, irq, dma_request;
    uint8_t dma_channel;
    float direction;
    uint16_t de_pad, rx_pad, tx_pad;
    uint32_t de_gpio_mux, de_uart_mux, rx_mux, tx_mux;
    uint32_t de_gpio_port;
    uint8_t de_gpio_pin;
} sei_channel_config_t;

static const sei_channel_config_t s_sei_channel[MOTOR_AXIS_CAPACITY] = {
    { &sei_ctx_motor0, UART_MOTOR0_BASE, UART_MOTOR0_CLK, UART_MOTOR0_IRQ,
      MOTOR0_RS485_RX_DMA_REQUEST, SEI_DMA_CH_MOTOR0, SEI_THETA_DIRECTION_MOTOR0,
      MOTOR0_RS485_DE_PAD, MOTOR0_RS485_RX_PAD, MOTOR0_RS485_TX_PAD,
      MOTOR0_RS485_DE_GPIO_MUX, MOTOR0_RS485_DE_UART_MUX,
      MOTOR0_RS485_RX_MUX, MOTOR0_RS485_TX_MUX, MOTOR0_RS485_DE_GPIO_PORT, MOTOR0_RS485_DE_GPIO_PIN },
    { &sei_ctx_motor1, UART_MOTOR1_BASE, UART_MOTOR1_CLK, UART_MOTOR1_IRQ,
      MOTOR1_RS485_RX_DMA_REQUEST, SEI_DMA_CH_MOTOR1, SEI_THETA_DIRECTION_MOTOR1,
      MOTOR1_RS485_DE_PAD, MOTOR1_RS485_RX_PAD, MOTOR1_RS485_TX_PAD,
      MOTOR1_RS485_DE_GPIO_MUX, MOTOR1_RS485_DE_UART_MUX,
      MOTOR1_RS485_RX_MUX, MOTOR1_RS485_TX_MUX, MOTOR1_RS485_DE_GPIO_PORT, MOTOR1_RS485_DE_GPIO_PIN },
    { &sei_ctx_motor2, UART_MOTOR2_BASE, UART_MOTOR2_CLK, UART_MOTOR2_IRQ,
      MOTOR2_RS485_RX_DMA_REQUEST, SEI_DMA_CH_MOTOR2, SEI_THETA_DIRECTION_MOTOR2,
      MOTOR2_RS485_DE_PAD, MOTOR2_RS485_RX_PAD, MOTOR2_RS485_TX_PAD,
      MOTOR2_RS485_DE_GPIO_MUX, MOTOR2_RS485_DE_UART_MUX,
      MOTOR2_RS485_RX_MUX, MOTOR2_RS485_TX_MUX, MOTOR2_RS485_DE_GPIO_PORT, MOTOR2_RS485_DE_GPIO_PIN },
    { &sei_ctx_motor3, UART_MOTOR3_BASE, UART_MOTOR3_CLK, UART_MOTOR3_IRQ,
      MOTOR3_RS485_RX_DMA_REQUEST, SEI_DMA_CH_MOTOR3, SEI_THETA_DIRECTION_MOTOR3,
      MOTOR3_RS485_DE_PAD, MOTOR3_RS485_RX_PAD, MOTOR3_RS485_TX_PAD,
      MOTOR3_RS485_DE_GPIO_MUX, MOTOR3_RS485_DE_UART_MUX,
      MOTOR3_RS485_RX_MUX, MOTOR3_RS485_TX_MUX, MOTOR3_RS485_DE_GPIO_PORT, MOTOR3_RS485_DE_GPIO_PIN },
};

#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
typedef struct {
    uint32_t gpio_port;
    uint8_t high_dma_channel, low_dma_channel;
} sei_de_bank_config_t;
static const sei_de_bank_config_t s_sei_de_bank[SEI_DE_GPIO_BANK_COUNT] = {
    {SEI_DE_BANK0_GPIO_PORT, SEI_DMA_DE_HIGH_CH_C, SEI_DMA_DE_LOW_CH_C},
    {SEI_DE_BANK1_GPIO_PORT, SEI_DMA_DE_HIGH_CH_D, SEI_DMA_DE_LOW_CH_D},
};
#endif

static void sei_init_pins(const sei_channel_config_t *cfg)
{
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    HPM_IOC->PAD[cfg->de_pad].FUNC_CTL = cfg->de_gpio_mux;
    gpio_set_pin_output_with_initial(SEI_DE_GPIO, cfg->de_gpio_port, cfg->de_gpio_pin, 0U);
#else
    HPM_IOC->PAD[cfg->de_pad].FUNC_CTL = cfg->de_uart_mux;
#endif
    HPM_IOC->PAD[cfg->rx_pad].FUNC_CTL = cfg->rx_mux;
    HPM_IOC->PAD[cfg->tx_pad].FUNC_CTL = cfg->tx_mux;
    const uint32_t pad_ctl = IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
    HPM_IOC->PAD[cfg->de_pad].PAD_CTL = pad_ctl;
    HPM_IOC->PAD[cfg->rx_pad].PAD_CTL = pad_ctl;
    HPM_IOC->PAD[cfg->tx_pad].PAD_CTL = pad_ctl;
}

/* Initialize UART peripheral for RS485 communication */
static hpm_mcl_stat_t uart_peripheral_init(sei_ctx_t *ctx)
{
    UART_Type *base = ctx->uart_base;
    uint32_t src_clk_freq = clock_get_frequency(ctx->uart_clk);

    /* Enable UART clock */
    clock_add_to_group(ctx->uart_clk, 0);

    /* Reset FIFOs */
    uart_reset_all_fifo(base);

    /* Configure UART for RS485 (8N1, 2.5Mbps) */
    uart_config_t config;
    uart_default_config(base, &config);

    config.src_freq_in_hz = src_clk_freq;
    config.baudrate = SEI_BAUDRATE;
    config.parity = parity_none;
    config.num_of_stop_bits = stop_bits_1;
    config.word_length = word_length_8_bits;
    config.fifo_enable = true;
    config.dma_enable = (SEI_READ_MODE != SEI_READ_MODE_BLOCKING);
    config.tx_fifo_level = uart_tx_fifo_trg_not_full;
    config.rx_fifo_level = uart_rx_fifo_trg_not_empty;

    /* Enable RX (TX enabled by default in uart_init) */
#if defined(HPM_IP_FEATURE_UART_RX_EN) && (HPM_IP_FEATURE_UART_RX_EN == 1)
    config.rx_enable = true;
#endif

    /* Configure modem for RS485 DE pin (RTS pin used as DE) */
    config.modem_config.auto_flow_ctrl_en = false;  /* Not using CTS/RTS flow control */
    config.modem_config.loop_back_en = false;
    config.modem_config.set_rts_high = false;  /* RTS/DE low when not transmitting */

    hpm_stat_t status = uart_init(base, &config);
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    g_sei_dma_chain_uart_status[ctx->motor_idx] = (uint32_t)status;
#endif
    if (status != status_success) {
        return mcl_fail;
    }

    /* TX-idle is asserted only after the final stop bit has left the pin.
     * It is the safe hardware point to deassert RS485 DE; enabling the IRQ is
     * deferred to each query so an idle UART does not create spurious IRQs. */
#if defined(HPM_IP_FEATURE_UART_TX_IDLE_DETECT) && (HPM_IP_FEATURE_UART_TX_IDLE_DETECT == 1)
    uart_rxline_idle_config_t txidle_cfg = {
        .detect_enable = true,
        .detect_irq_enable = false,
        .idle_cond = uart_rxline_idle_cond_state_machine_idle,
        .threshold = 1U,
    };
    (void)uart_init_txline_idle_detection(base, txidle_cfg);
#endif

    return mcl_success;
}

/* ---- CRC-8 helpers (init=0, no final XOR, no bit reflection) -------------
 * 锐鹰 TAMA-STD §6 says P(x)=x^8+1 (poly 0x01) but also claims it is
 * "equivalent to CRC-8/MAXIM" whose poly is 0x31. To remove the ambiguity we
 * try BOTH and report which one the encoder actually uses. */
static uint8_t sei_crc8_poly(const uint8_t *buf, uint32_t len, uint8_t poly)
{
    uint8_t crc = 0;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int j = 0; j < 8; j++) {
            if (crc & 0x80) {
                crc = (uint8_t)((crc << 1) ^ poly);
            } else {
                crc = (uint8_t)(crc << 1);
            }
        }
    }
    return crc;
}

/* Crude busy-wait, ~us scale at CPU0. Used only for the encoder response delay. */
static void sei_busy_us(uint32_t us)
{
    volatile uint32_t n = us * 200U;
    while (n--) {
        __asm("nop");
    }
}

/* In normal UART modes the RTS mux owns RS485 DE.  DMA-chain mode deliberately
 * remuxes each DE pad to GPIO so HDMA can drive it from GPTMR events.  The
 * electrical-alignment path still performs one synchronous UART exchange
 * before the chain is armed; it must drive that GPIO DE explicitly.  Using
 * UART RTS in this mode leaves DE low, makes the first theta_initial read
 * wait forever, and prevents multi-axis chain startup. */
static inline void sei_set_de(sei_ctx_t *ctx, bool transmit)
{
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    if (ctx->motor_idx >= MOTOR_AXIS_CAPACITY) return;
    const sei_channel_config_t *cfg = &s_sei_channel[ctx->motor_idx];
    volatile uint32_t *reg = transmit ? &SEI_DE_GPIO->DO[cfg->de_gpio_port].SET :
                                       &SEI_DE_GPIO->DO[cfg->de_gpio_port].CLEAR;
    *reg = 1UL << cfg->de_gpio_pin;
#else
    uart_set_signal_level(ctx->uart_base, uart_signal_rts,
                          transmit ? uart_signal_level_high : uart_signal_level_low);
#endif
}

/* Send 1-byte command (DE high), then capture the response frame.
 * Uses inter-byte gap detection so it captures EXACTLY what the encoder sends
 * (5 bytes per 锐鹰 TAMA-STD doc, or 6 if a CRC byte is appended), without
 * hard-coding the frame length. Returns the number of bytes captured. */
static uint8_t sei_transceive_raw(sei_ctx_t *ctx, uint8_t cmd,
                                  uint8_t *buf, uint8_t max_len)
{
    UART_Type *base = ctx->uart_base;
    uint32_t irq_m;

    /* The ADC ISR also transceives on this UART every 5th PWM tick while the
     * main thread may transceive too (angle alignment). On a shared half-duplex
     * RS485 bus the two contexts would corrupt each other's frames. Serialize:
     * disable global IRQ for the whole transaction (bounded by SEI_RX_TOTAL_TIMEOUT). */
    irq_m = disable_global_irq(CSR_MSTATUS_MIE_MASK);

    uart_clear_rx_fifo(base);

    /* RS485: DE=HIGH -> transmit */
    sei_set_de(ctx, true);
    uart_write_byte(base, cmd);

    /* Wait for TX shift register empty (stop bit fully shifted out) */
    uint32_t timeout = 100000;
    while (timeout-- > 0) {
        uint32_t lsr = uart_get_status(base);
        if ((lsr & (UART_LSR_TEMT_MASK | UART_LSR_THRE_MASK)) ==
            (UART_LSR_TEMT_MASK | UART_LSR_THRE_MASK)) {
            break;
        }
    }

    /* RS485: DE=LOW -> receive */
    sei_set_de(ctx, false);

    /* Wait for encoder response (Tres = 4*N us; we wait a safe margin) */
    sei_busy_us(SEI_RESPONSE_DELAY_US);

    /* Capture frame; end on inter-byte gap so we don't over-read. */
    uint8_t rx_len = 0;
    uint32_t gap = 0;
    for (uint32_t t = 0; t < SEI_RX_TOTAL_TIMEOUT; t++) {
        if (uart_get_status(base) & UART_LSR_DR_MASK) {
            if (rx_len < max_len) {
                buf[rx_len++] = uart_read_byte(base);
            }
            gap = 0;
        } else if (rx_len > 0) {
            gap++;
            if (gap >= SEI_INTERBYTE_GAP) {
                break;  /* frame complete */
            }
        }
    }

    /* The single-motor diagnostic target uses motor0.  Publishing this after
     * the capture is observational only; it is intentionally outside parsing
     * so malformed frames can be inspected too. */
    if (ctx == &sei_ctx_motor0) {
        for (uint8_t i = 0; i < max_len; i++) {
            g_sei_last_rx_raw[i] = (i < rx_len) ? buf[i] : 0U;
        }
        g_sei_last_rx_len = rx_len;
    }

    enable_global_irq(irq_m);
    return rx_len;
}


/* Parse an ID0 response: CF + SF + ABS_3, little-endian ABS.
 *
 * TAMA-STD explicitly defines the ID0 reply as five bytes.  CRC is optional on
 * the wire (and the supplied protocol contains contradictory CRC descriptions),
 * so a valid five-byte ID0 reply must not be rejected by the FOC path merely
 * because it has no sixth byte.  If a sixth byte is present we still record a
 * matching CRC, but CF/SF/length and the 17-bit ABS range are the basic frame
 * validity criterion.
 *
 * A turnaround byte can precede the frame; scan for a plausible ID0 header.
 * SF reserves bits 0..3 and 6..7 as zero, which rejects most accidental byte
 * alignments without imposing an unsupported CRC requirement. */
static hpm_mcl_stat_t sei_parse_abs(const uint8_t *buf, uint8_t rx_len,
                                     uint32_t *abs_pos, uint8_t *alm,
                                     uint8_t *crc_mask, int8_t *frame_off)
{
    if (crc_mask)  *crc_mask  = 0;
    if (frame_off) *frame_off = -1;
    if (rx_len < 5) {
        return mcl_fail;  /* too short to contain CF+SF+ABS */
    }

    for (int i = 0; i + 5 <= (int)rx_len; i++) {
        if ((buf[i] == SEI_CMD_READ_ABS) && ((buf[i + 1] & 0xCFU) == 0U)) {
            uint32_t candidate = (uint32_t)buf[i + 2] |
                                 ((uint32_t)buf[i + 3] << 8) |
                                 ((uint32_t)buf[i + 4] << 16);
            /* The configured encoder is 17-bit single-turn.  A frame with
             * plausible CF/SF but non-zero reserved ABS bits must never
             * enter commutation or the speed estimator. */
            if (candidate >= SEI_SINGLE_TURN_RESOLUTION) {
                continue;
            }
            *abs_pos = candidate;
            *alm = buf[i + 1];
            /* bit0: an optional CRC byte agrees; bit1: protocol-valid 5-byte ID0. */
            if (crc_mask) {
                *crc_mask = 0x2U;
                if ((i + 6 <= (int)rx_len) &&
                    (sei_crc8_poly(&buf[i], 5, SEI_CRC_POLY) == buf[i + 5])) {
                    *crc_mask |= 0x1U;
                }
            }
            if (frame_off) *frame_off = (int8_t)i;
            return mcl_success;
        }
    }
    return mcl_fail;
}

uint32_t motor_sei_get_read_frequency_hz(void)
{
    return SEI_READ_FREQUENCY_HZ;
}

/* The UART-DMA request still has a short DE/TX critical section in the FOC
 * ISR.  The 2 kHz layout below is the four-axis 1 rps validated arrangement:
 * it preserves every axis' mean rate while avoiding the original 0/2/4/6
 * phase coupling.  4 kHz intentionally retains its conservative round-robin
 * layout until its own power-stage validation is complete. */
static inline uint32_t sei_foc_slot(uint32_t motor_idx)
{
    uint32_t slot;
#if (SEI_GET_THETA_DECIMATE == 1U)
    (void)motor_idx;
    slot = 0U;
#elif (SEI_GET_THETA_DECIMATE == 2U)
    slot = motor_idx & 1U;
#elif (SEI_GET_THETA_DECIMATE == 4U)
    slot = motor_idx;
#else
    static const uint8_t slot_2khz[MOTOR_AXIS_CAPACITY] = {0U, 1U, 0U, 4U};
    slot = slot_2khz[motor_idx];
#endif
    return slot;
}

/* Bound a chain sample against the time since the last ACCEPTED position.
 * 1 ms cap prevents a growing timeout from legitimising arbitrary jumps;
 * 2 kHz frames normally span eight FOC ticks. Never bypass this gate by
 * accepting two mutually close but displaced candidate frames. */
static uint32_t sei_chain_delta_limit(uint32_t elapsed_ticks)
{
    if (elapsed_ticks == 0U) elapsed_ticks = 1U;
    /* Frames carry no timestamp. A recovered stream after a lost/corrupt byte
     * can still publish a sample one read interval late. Account for that
     * bounded acquisition phase, not an unbounded retry allowance. */
    if (elapsed_ticks < SEI_CHAIN_DELTA_WINDOW_TICKS) elapsed_ticks += SEI_GET_THETA_DECIMATE;
    if (elapsed_ticks > SEI_CHAIN_DELTA_WINDOW_TICKS) elapsed_ticks = SEI_CHAIN_DELTA_WINDOW_TICKS;
    return (SEI_SINGLE_TURN_RESOLUTION * SH60_SEI_MAX_SPEED_RPS * elapsed_ticks) / MOTOR_CONTROL_FREQUENCY_HZ + SEI_POSITION_JITTER_MARGIN_COUNTS;
}

static int32_t sei_chain_short_delta(uint32_t count, uint32_t previous)
{
    int32_t delta = (int32_t)count - (int32_t)previous;
    if (delta > (int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) delta -= SEI_SINGLE_TURN_RESOLUTION;
    if (delta < -(int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) delta += SEI_SINGLE_TURN_RESOLUTION;
    return delta;
}

/* Unlike the one-frame gate, a confirmed recovered trajectory needs the real
 * elapsed-time budget. Bound it by the SAME stale trip deadline; candidates
 * cannot refresh last_valid_cycle or legitimise recovery after timeout.
 * Keep below half a turn: an absolute single-turn frame cannot disambiguate
 * longer travel. This is not an unconditional two-close-frames re-anchor. */
static uint32_t sei_chain_recovery_limit(uint32_t elapsed_ticks)
{
    if (elapsed_ticks > SEI_DMA_CHAIN_STALE_TICKS) elapsed_ticks = SEI_DMA_CHAIN_STALE_TICKS;
    /* Match the existing one-read acquisition-phase allowance. */
    elapsed_ticks += SEI_GET_THETA_DECIMATE;
    uint32_t limit = (SEI_SINGLE_TURN_RESOLUTION * SH60_SEI_MAX_SPEED_RPS *
                     elapsed_ticks) / MOTOR_CONTROL_FREQUENCY_HZ + SEI_POSITION_JITTER_MARGIN_COUNTS;
    uint32_t half = SEI_SINGLE_TURN_RESOLUTION / 2U - 1U;
    return (limit < half) ? limit : half;
}

static hpm_mcl_stat_t sei_read_abs_uart(sei_ctx_t *ctx, uint32_t *abs_pos, uint8_t *alm)
{
    uint8_t rx_buf[8];
    for (uint32_t attempt = 0; attempt < SEI_READ_RETRY; attempt++) {
        uint8_t rx_len = sei_transceive_raw(ctx, SEI_CMD_READ_ABS, rx_buf, sizeof(rx_buf));
        if (rx_len >= 5) {
            uint8_t crc_mask;
            int8_t frame_off;
            hpm_mcl_stat_t ret = sei_parse_abs(rx_buf, rx_len, abs_pos, alm, &crc_mask, &frame_off);
            /* Keep the proven blocking transport byte-for-byte conservative:
             * its historical 2 kHz FOC path accepted only an ID0 frame whose
             * CRC is present and correct.  The DMA experiments added support
             * for a protocol-valid 5-byte payload, but applying that relaxed
             * rule here lets a stale/misaligned UART capture become a valid
             * electrical angle.  That is unsafe for commutation and manifests
             * as a false high speed with Iq at its limit. */
#if (SEI_READ_MODE == SEI_READ_MODE_BLOCKING)
            if ((ret == mcl_success) && ((crc_mask & 0x1U) != 0U)) {
#else
            if ((ret == mcl_success) && (crc_mask != 0U)) {
#endif
                /* CRC-8 is weak (1/256 mis-match); at ~2kHz that still yields
                 * occasional bad frames. Reject single-read jumps beyond what
                 * the motor can physically do and retry.
                 * The 17-bit absolute count wraps 131071 -> 0, so compute the
                 * SHORTEST signed delta around the wrap (fold into +/- half
                 * revolution) before comparing magnitude. A naive |a-b| would
                 * see a ~131071 jump at every zero-crossing and reject all
                 * frames there, freezing the angle until the motor spins almost
                 * a full revolution (a runaway loop at speed). */
                if (ctx->theta_valid) {
                    int32_t d = (int32_t)*abs_pos - (int32_t)ctx->prev_abs_count;
                    if (d > (int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) {
                        d -= (int32_t)SEI_SINGLE_TURN_RESOLUTION;
                    } else if (d < -(int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) {
                        d += (int32_t)SEI_SINGLE_TURN_RESOLUTION;
                    }
                    if (d < 0) {
                        d = -d;
                    }
                    if ((uint32_t)d > SEI_MAX_ABS_DELTA_PER_READ) {
                        g_sei_stats[SEI_STAT_REJECTED]++;
                        g_sei_abs_delta_reject_cnt++;
                        /* A long communication interruption can make a real
                         * rotor displacement exceed the single-read limit.
                         * The old code rejected every subsequent frame
                         * against the stale count forever.  Re-acquire only
                         * after two consecutive candidate positions agree
                         * within one normal inter-read displacement; this
                         * retains corruption rejection while guaranteeing
                         * recovery. */
                        int32_t candidate_delta = (int32_t)*abs_pos -
                                                  (int32_t)ctx->large_delta_candidate;
                        if (candidate_delta > (int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) {
                            candidate_delta -= (int32_t)SEI_SINGLE_TURN_RESOLUTION;
                        } else if (candidate_delta < -(int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) {
                            candidate_delta += (int32_t)SEI_SINGLE_TURN_RESOLUTION;
                        }
                        if (candidate_delta < 0) {
                            candidate_delta = -candidate_delta;
                        }
                        if ((ctx->large_delta_streak != 0U) &&
                            ((uint32_t)candidate_delta <= SEI_MAX_ABS_DELTA_PER_READ)) {
                            ctx->large_delta_streak++;
                        } else {
                            ctx->large_delta_candidate = *abs_pos;
                            ctx->large_delta_streak = 1U;
                        }
                        if (ctx->large_delta_streak < 2U) {
                            continue;   /* need a second coherent frame */
                        }
                        ctx->large_delta_streak = 0U;
                        ctx->abs_resynced = true;
                    }
                    if ((uint32_t)d > g_sei_abs_delta_max) {
                        g_sei_abs_delta_max = (uint32_t)d;
                    }
                }
                ctx->prev_abs_count = *abs_pos;
                ctx->large_delta_streak = 0U;
                ctx->theta_valid = true;
                return mcl_success;
            } else {
                g_sei_stats[SEI_STAT_REJECTED]++;
            }
        }
    }
    g_sei_stats[SEI_STAT_TIMEOUTS]++;
    return mcl_fail;
}

#if (SEI_READ_MODE == SEI_READ_MODE_UART_DMA)
static void sei_dma_cancel(sei_ctx_t *ctx)
{
    if (ctx->dma_pending) {
        dma_disable_channel(SEI_DMA_CONTROLLER, ctx->dma_channel);
        ctx->dma_pending = false;
    }
    ctx->dma_age_ticks = 0U;
#if defined(HPM_IP_FEATURE_UART_TX_IDLE_DETECT) && (HPM_IP_FEATURE_UART_TX_IDLE_DETECT == 1)
    uart_disable_irq(ctx->uart_base, uart_intr_tx_line_idle);
    uart_clear_txline_idle_flag(ctx->uart_base);
#endif
    uart_set_signal_level(ctx->uart_base, uart_signal_rts, uart_signal_level_low);
    uart_clear_rx_fifo(ctx->uart_base);
}

static void sei_dma_init_channel(sei_ctx_t *ctx)
{
    uint32_t dmamux_channel = DMA_SOC_CHN_TO_DMAMUX_CHN(SEI_DMA_CONTROLLER,
                                                         ctx->dma_channel);
    dmamux_config(SEI_DMA_DMAMUX, dmamux_channel, ctx->dma_request, true);
    sei_dma_cancel(ctx);
}

static bool sei_dma_start_read(sei_ctx_t *ctx, uint32_t motor_idx)
{
    dma_handshake_config_t dma_cfg;

    if (ctx->dma_pending) {
        return false;
    }
    uart_clear_rx_fifo(ctx->uart_base);
    dma_default_handshake_config(SEI_DMA_CONTROLLER, &dma_cfg);
    dma_cfg.ch_index = ctx->dma_channel;
    dma_cfg.src = (uint32_t)&ctx->uart_base->RBR;
    dma_cfg.src_fixed = true;
    dma_cfg.dst = core_local_mem_to_sys_address(BOARD_RUNNING_CORE,
                                                (uint32_t)&sei_dma_rx_buf[motor_idx][0]);
    dma_cfg.dst_fixed = false;
    dma_cfg.data_width = DMA_TRANSFER_WIDTH_BYTE;
    dma_cfg.size_in_byte = SEI_DMA_FRAME_BYTES;
    dma_cfg.interrupt_mask = DMA_INTERRUPT_MASK_ALL;
    if (dma_setup_handshake(SEI_DMA_CONTROLLER, &dma_cfg, true) != status_success) {
        g_sei_stats[SEI_STAT_TIMEOUTS]++;
        g_sei_dma_stats[motor_idx][SEI_DMA_STAT_SETUP_FAILURES]++;
        return false;
    }

#if (SEI_DMA_DE_TURNAROUND_POLL != 1U) && defined(HPM_IP_FEATURE_UART_TX_IDLE_DETECT) && (HPM_IP_FEATURE_UART_TX_IDLE_DETECT == 1)
    uart_clear_txline_idle_flag(ctx->uart_base);
#if (SEI_DMA_DE_TURNAROUND_POLL == 0U)
    uart_enable_irq(ctx->uart_base, uart_intr_tx_line_idle);
#endif
#endif
    uart_set_signal_level(ctx->uart_base, uart_signal_rts, uart_signal_level_high);
    uart_write_byte(ctx->uart_base, SEI_CMD_READ_ABS);
#if (SEI_DMA_DE_TURNAROUND_POLL != 0U)
    /* At 2.5 Mbaud one 8N1 command occupies 4 us.  The encoder may begin its
     * reply about 5 us after the request, while a four-axis ADC3 ISR can defer
     * a same-priority TX-idle IRQ past that point.  RX DMA is already armed;
     * make the only time-critical DE edge deterministic. */
#if (SEI_DMA_DE_TURNAROUND_POLL == 1U)
#if (SEI_READ_MODE == SEI_READ_MODE_BLOCKING)
    /* Preserve the original RS485 turnaround budget for the established
     * 2 kHz CPU-read path.  The shorter DMA-chain delay is not protocol
     * compatible with this synchronous receiver path. */
    board_delay_us(SEI_BLOCKING_RESPONSE_DELAY_US);
#else
    board_delay_us(SEI_RESPONSE_DELAY_US);
#endif
#elif defined(HPM_IP_FEATURE_UART_TX_IDLE_DETECT) && (HPM_IP_FEATURE_UART_TX_IDLE_DETECT == 1)
    /* This keeps DE asserted only until the stop bit is actually on the
     * wire.  The bounded loop protects the 16 kHz FOC deadline if the UART
     * state machine is unexpectedly stalled. */
    for (uint32_t wait_us = 0U;
         (wait_us < (SEI_RESPONSE_DELAY_US + 2U)) &&
         !uart_is_txline_idle(ctx->uart_base);
         wait_us++) {
        board_delay_us(1U);
    }
    uart_clear_txline_idle_flag(ctx->uart_base);
#else
    board_delay_us(SEI_RESPONSE_DELAY_US);
#endif
    uart_set_signal_level(ctx->uart_base, uart_signal_rts, uart_signal_level_low);
    g_sei_dma_stats[motor_idx][SEI_DMA_STAT_DE_TURNAROUNDS]++;
#endif
    ctx->dma_pending = true;
    ctx->dma_age_ticks = 0U;
    g_sei_dma_remaining[motor_idx] = SEI_DMA_FRAME_BYTES;
    g_sei_stats[SEI_STAT_QUERIES]++;
    g_sei_dma_stats[motor_idx][SEI_DMA_STAT_QUERIES]++;
    return true;
}

static void sei_dma_handle_tx_idle(sei_ctx_t *ctx)
{
#if defined(HPM_IP_FEATURE_UART_TX_IDLE_DETECT) && (HPM_IP_FEATURE_UART_TX_IDLE_DETECT == 1)
    if (uart_is_txline_idle(ctx->uart_base)) {
        uart_clear_txline_idle_flag(ctx->uart_base);
        uart_disable_irq(ctx->uart_base, uart_intr_tx_line_idle);
        uart_set_signal_level(ctx->uart_base, uart_signal_rts, uart_signal_level_low);
        g_sei_dma_stats[ctx->motor_idx][SEI_DMA_STAT_DE_TURNAROUNDS]++;
    }
#else
    (void)ctx;
#endif
}

/* Each UART owns its own RS485 DE and receives independently.  The handlers
 * do only the turnaround operation; frame transfer and parsing stay in DMA
 * and the FOC-side snapshot path respectively. */
SDK_DECLARE_EXT_ISR_M(UART_MOTOR0_IRQ, isr_sei_uart_motor0)
void isr_sei_uart_motor0(void) { sei_dma_handle_tx_idle(&sei_ctx_motor0); }
SDK_DECLARE_EXT_ISR_M(UART_MOTOR1_IRQ, isr_sei_uart_motor1)
void isr_sei_uart_motor1(void) { sei_dma_handle_tx_idle(&sei_ctx_motor1); }
SDK_DECLARE_EXT_ISR_M(UART_MOTOR2_IRQ, isr_sei_uart_motor2)
void isr_sei_uart_motor2(void) { sei_dma_handle_tx_idle(&sei_ctx_motor2); }
SDK_DECLARE_EXT_ISR_M(UART_MOTOR3_IRQ, isr_sei_uart_motor3)
void isr_sei_uart_motor3(void) { sei_dma_handle_tx_idle(&sei_ctx_motor3); }

static bool sei_dma_poll_read(sei_ctx_t *ctx, uint32_t motor_idx,
                              uint32_t *abs_pos, uint8_t *alm)
{
    if (!ctx->dma_pending) {
        return false;
    }
    g_sei_dma_remaining[motor_idx] =
        dma_get_remaining_transfer_size(SEI_DMA_CONTROLLER, ctx->dma_channel);
    if (g_sei_dma_remaining[motor_idx] == 0U) {
        uint8_t rx_buf[SEI_DMA_FRAME_BYTES];
        uint8_t crc_mask;
        int8_t frame_off;
        hpm_mcl_stat_t ret;

        dma_disable_channel(SEI_DMA_CONTROLLER, ctx->dma_channel);
        ctx->dma_pending = false;
        g_sei_dma_stats[motor_idx][SEI_DMA_STAT_COMPLETED]++;
        for (uint32_t i = 0; i < SEI_DMA_FRAME_BYTES; i++) {
            rx_buf[i] = sei_dma_rx_buf[motor_idx][i];
        }
        ret = sei_parse_abs(rx_buf, SEI_DMA_FRAME_BYTES, abs_pos, alm,
                            &crc_mask, &frame_off);
        if ((ret == mcl_success) && (crc_mask != 0U)) {
            if (ctx->theta_valid) {
                int32_t delta = (int32_t)*abs_pos - (int32_t)ctx->prev_abs_count;
                if (delta > (int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) {
                    delta -= (int32_t)SEI_SINGLE_TURN_RESOLUTION;
                } else if (delta < -(int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) {
                    delta += (int32_t)SEI_SINGLE_TURN_RESOLUTION;
                }
                if ((uint32_t)((delta < 0) ? -delta : delta) > SEI_MAX_ABS_DELTA_PER_READ) {
                    g_sei_stats[SEI_STAT_REJECTED]++;
                    g_sei_abs_delta_reject_cnt++;
                    /* A DMA consumer used to return here forever: after one
                     * corrupted sample the real rotor could move farther than
                     * the plausibility window on every subsequent read, so
                     * the old reference was never replaced.  Match the
                     * proven blocking-path recovery: two coherent candidates
                     * rebase the estimate, but one isolated bad frame remains
                     * unable to inject a speed impulse. */
                    int32_t candidate_delta = (int32_t)*abs_pos -
                                              (int32_t)ctx->large_delta_candidate;
                    if (candidate_delta > (int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) {
                        candidate_delta -= (int32_t)SEI_SINGLE_TURN_RESOLUTION;
                    } else if (candidate_delta < -(int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) {
                        candidate_delta += (int32_t)SEI_SINGLE_TURN_RESOLUTION;
                    }
                    if (candidate_delta < 0) {
                        candidate_delta = -candidate_delta;
                    }
                    if ((ctx->large_delta_streak != 0U) &&
                        ((uint32_t)candidate_delta <= SEI_MAX_ABS_DELTA_PER_READ)) {
                        ctx->large_delta_streak++;
                    } else {
                        ctx->large_delta_candidate = *abs_pos;
                        ctx->large_delta_streak = 1U;
                    }
                    if (ctx->large_delta_streak < 2U) {
                        return false;
                    }
                    ctx->large_delta_streak = 0U;
                    ctx->abs_resynced = true;
                }
            }
            ctx->prev_abs_count = *abs_pos;
            ctx->large_delta_streak = 0U;
            ctx->theta_valid = true;
            g_sei_stats[SEI_STAT_ACCEPTED]++;
            g_sei_dma_stats[motor_idx][SEI_DMA_STAT_ACCEPTED]++;
            return true;
        }
        g_sei_stats[SEI_STAT_REJECTED]++;
        return false;
    }

    ctx->dma_age_ticks++;
    if (ctx->dma_age_ticks >= SEI_DMA_TIMEOUT_TICKS) {
        sei_dma_cancel(ctx);
        g_sei_stats[SEI_STAT_TIMEOUTS]++;
        g_sei_dma_stats[motor_idx][SEI_DMA_STAT_TIMEOUTS]++;
    }
    return false;
}
#endif /* SEI_READ_MODE_UART_DMA */

#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
/* RX runs continuously. A 6-byte descriptor matches one SH60 ID0 reply;
 * the two descriptors form a ring, so no FOC tick ever reconfigures XDMA. */
static bool sei_dma_chain_init_rx(sei_ctx_t *ctx)
{
    dma_channel_config_t cfg;
    uint32_t m = ctx->motor_idx;
    uint32_t ch = ctx->dma_channel;
    uint32_t b0 = core_local_mem_to_sys_address(BOARD_RUNNING_CORE,
        (uint32_t)&sei_dma_chain_rx_buf[m][0][0]);
    uint32_t b1 = core_local_mem_to_sys_address(BOARD_RUNNING_CORE,
        (uint32_t)&sei_dma_chain_rx_buf[m][1][0]);
    uint32_t d0 = core_local_mem_to_sys_address(BOARD_RUNNING_CORE,
        (uint32_t)&sei_dma_chain_rx_desc[m][0]);
    uint32_t d1 = core_local_mem_to_sys_address(BOARD_RUNNING_CORE,
        (uint32_t)&sei_dma_chain_rx_desc[m][1]);

    dma_default_channel_config(SEI_DMA_CONTROLLER, &cfg);
    cfg.priority = DMA_CHANNEL_PRIORITY_HIGH;
    cfg.src_width = DMA_TRANSFER_WIDTH_BYTE;
    cfg.dst_width = DMA_TRANSFER_WIDTH_BYTE;
    cfg.src_addr = (uint32_t)&ctx->uart_base->RBR;
    cfg.dst_addr = b0;
    cfg.size_in_byte = SEI_DMA_CHAIN_BLOCK_BYTES;
    cfg.src_addr_ctrl = DMA_ADDRESS_CONTROL_FIXED;
    cfg.dst_addr_ctrl = DMA_ADDRESS_CONTROL_INCREMENT;
    cfg.src_mode = DMA_HANDSHAKE_MODE_HANDSHAKE;
    cfg.src_burst_size = DMA_NUM_TRANSFER_PER_BURST_1T;
    cfg.interrupt_mask = DMA_INTERRUPT_MASK_ALL;
    cfg.linked_ptr = d1;
    if (dma_config_linked_descriptor(SEI_DMA_CONTROLLER, &sei_dma_chain_rx_desc[m][0],
                                     ch, &cfg) != status_success) {
        if (g_sei_dma_channel_error[m] == 0U) g_sei_dma_channel_error[m] = SEI_CHAIN_ERROR_RX_DESC0_BASE + m;
        return false;
    }
    g_sei_dma_chain_state |= SEI_CHAIN_STATE_CHANNEL_BIT(SEI_CHAIN_STATE_RX_DESC0_SHIFT, m);
    cfg.dst_addr = b1;
    cfg.linked_ptr = d0;
    if (dma_config_linked_descriptor(SEI_DMA_CONTROLLER, &sei_dma_chain_rx_desc[m][1],
                                     ch, &cfg) != status_success) {
        if (g_sei_dma_channel_error[m] == 0U) g_sei_dma_channel_error[m] = SEI_CHAIN_ERROR_RX_DESC1_BASE + m;
        return false;
    }
    g_sei_dma_chain_state |= SEI_CHAIN_STATE_CHANNEL_BIT(SEI_CHAIN_STATE_RX_DESC1_SHIFT, m);
    /* The base configuration transfers buffer 0 once, then desc1->desc0... */
    cfg.dst_addr = b0;
    cfg.linked_ptr = d1;
    dmamux_config(SEI_DMA_DMAMUX,
                  DMA_SOC_CHN_TO_DMAMUX_CHN(SEI_DMA_CONTROLLER, ch),
                  ctx->dma_request, true);
    if (dma_setup_channel(SEI_DMA_CONTROLLER, ch, &cfg, true) != status_success) {
        if (g_sei_dma_channel_error[m] == 0U) g_sei_dma_channel_error[m] = SEI_CHAIN_ERROR_RX_CHANNEL_BASE + m;
        return false;
    }
    g_sei_dma_chain_state |= SEI_CHAIN_STATE_CHANNEL_BIT(SEI_CHAIN_STATE_RX_CHANNEL_SHIFT, m);
    ctx->dma_active_buf = 0U;
    ctx->dma_last_consumed_buf = 0xFFU;
    ctx->dma_chain_stream.count = 0U;
    ctx->dma_chain_candidate_valid = false;
    if (!sei_abs_stream_selftest()) { g_sei_dma_chain_error = SEI_CHAIN_ERROR_PROTOCOL_SELFTEST; return false; }
    return true;
}

/* A GPTMR request handshakes the DMA destination side.  The memory word/byte
 * remains the DMA source; the timer is deliberately used instead of UART TX
 * so it releases exactly one command byte (or DE GPIO write) per sample. */
static bool sei_dma_chain_setup_pulse(uint32_t pulse_idx, uint8_t ch, uint32_t request,
                                      const void *src, uint32_t dst,
                                      uint8_t width)
{
    dma_channel_config_t cfg;
    uint32_t desc;

    if (pulse_idx >= (sizeof(sei_dma_chain_pulse_desc) /
                      sizeof(sei_dma_chain_pulse_desc[0]))) {
        return false;
    }
    desc = core_local_mem_to_sys_address(BOARD_RUNNING_CORE,
        (uint32_t)&sei_dma_chain_pulse_desc[pulse_idx]);
    dma_default_channel_config(SEI_TIMER_DMA_CONTROLLER, &cfg);
    cfg.priority = DMA_CHANNEL_PRIORITY_HIGH;
    cfg.src_width = width;
    cfg.dst_width = width;
    cfg.src_addr = core_local_mem_to_sys_address(BOARD_RUNNING_CORE, (uint32_t)src);
    cfg.dst_addr = dst;
    cfg.size_in_byte = 1U << width;
    cfg.src_addr_ctrl = DMA_ADDRESS_CONTROL_FIXED;
    cfg.dst_addr_ctrl = DMA_ADDRESS_CONTROL_FIXED;
    /* GPTMR is the HDMA destination request.  Keeping the source normal and
     * the destination handshaked releases exactly one DE/TX write per event. */
    cfg.src_mode = DMA_HANDSHAKE_MODE_NORMAL;
    cfg.dst_mode = DMA_HANDSHAKE_MODE_HANDSHAKE;
    cfg.src_burst_size = DMA_NUM_TRANSFER_PER_BURST_1T;
    cfg.en_infiniteloop = false;
    cfg.interrupt_mask = DMA_INTERRUPT_MASK_ALL;
    cfg.linked_ptr = desc;
    if (dma_config_linked_descriptor(SEI_TIMER_DMA_CONTROLLER,
                                     &sei_dma_chain_pulse_desc[pulse_idx],
                                     ch, &cfg) != status_success) {
        return false;
    }
    /* Match the SDK GPTMR-DMA ordering: arm the DMA descriptor, connect the
     * mux, then expose the channel to the first timer request. */
    if (dma_setup_channel(SEI_TIMER_DMA_CONTROLLER, ch, &cfg, false) != status_success) {
        return false;
    }
    dmamux_config(SEI_DMA_DMAMUX,
                  DMA_SOC_CHN_TO_DMAMUX_CHN(SEI_TIMER_DMA_CONTROLLER, ch), request, true);
    dma_enable_channel(SEI_TIMER_DMA_CONTROLLER, ch);
    return true;
}

static uint8_t sei_dma_chain_tx_channel(uint32_t motor_idx)
{
    static const uint8_t tx_channel[MOTOR_AXIS_CAPACITY] = {
        SEI_DMA_TX_CH_MOTOR0, SEI_DMA_TX_CH_MOTOR1,
        SEI_DMA_TX_CH_MOTOR2, SEI_DMA_TX_CH_MOTOR3
    };
    return tx_channel[motor_idx];
}

/* Called after all UARTs have been initialized and their synchronous angle
 * alignment has completed.  RX descriptors must not own UART RBR during
 * alignment: MCL takes blocking encoder reads there to establish
 * theta_initial.  Once the four axes are aligned this function arms all RX
 * ping-pong rings, then starts the three GPTMR-driven DE/TX channels.
 * Their phase drift is zero because they share GPTMR2's clock. */
void motor_sei_dma_chain_start(void)
{
    gptmr_channel_config_t timer_cfg;
    uint32_t timer_hz;
    uint32_t ticks_per_us;
    uint32_t period;

    if (sei_dma_chain_started) {
        return;
    }
    g_sei_dma_chain_first_valid_mask = 0U;
    g_sei_dma_chain_startup_status = SEI_CHAIN_STARTUP_NOT_REQUESTED;
    for (uint32_t bank = 0U; bank < SEI_DE_GPIO_BANK_COUNT; bank++)
        sei_dma_chain_de_mask[bank] = 0U;
    bool have_axis = false;
    for (uint32_t m = 0U; m < MOTOR_AXIS_CAPACITY; m++) {
        sei_ctx_t *ctx = s_sei_channel[m].ctx;
        if (!ctx->uart_initialized) {
            continue;
        }
        if (!sei_dma_chain_init_rx(ctx)) {
            /* A broken UART/RX channel must not prevent other axes starting. */
            if (g_sei_dma_chain_error) return; /* shared stream self-test */
            continue;
        }
        have_axis = true;
        const sei_channel_config_t *cfg = &s_sei_channel[m];
        bool mapped = false;
        for (uint32_t bank = 0U; bank < SEI_DE_GPIO_BANK_COUNT; bank++) {
            if (cfg->de_gpio_port == s_sei_de_bank[bank].gpio_port) {
                sei_dma_chain_de_mask[bank] |= 1UL << cfg->de_gpio_pin;
                mapped = true;
                break;
            }
        }
        if (!mapped) {
            g_sei_dma_chain_error = SEI_CHAIN_ERROR_DE_BANK;
            return;
        }
    }
    if (!have_axis) {
        if (g_sei_dma_chain_error == 0U) g_sei_dma_chain_error = SEI_CHAIN_ERROR_NO_UART;
        return;
    }
    for (uint32_t bank = 0U; bank < SEI_DE_GPIO_BANK_COUNT; bank++) {
        const sei_de_bank_config_t *cfg = &s_sei_de_bank[bank];
        if (!sei_dma_chain_setup_pulse(bank, cfg->high_dma_channel, SEI_CHAIN_DE_HIGH_DMA_REQUEST,
                &sei_dma_chain_de_mask[bank], (uint32_t)&SEI_DE_GPIO->DO[cfg->gpio_port].SET,
                DMA_TRANSFER_WIDTH_WORD)) {
            if (!g_sei_dma_chain_error) g_sei_dma_chain_error = SEI_CHAIN_ERROR_DE_HIGH_BASE + bank;
            return;
        }
        g_sei_dma_chain_state |= 1UL << (SEI_CHAIN_STATE_DE_HIGH_SHIFT + bank);
        if (!sei_dma_chain_setup_pulse(SEI_DE_GPIO_BANK_COUNT + bank, cfg->low_dma_channel, SEI_CHAIN_DE_LOW_DMA_REQUEST,
                &sei_dma_chain_de_mask[bank], (uint32_t)&SEI_DE_GPIO->DO[cfg->gpio_port].CLEAR,
                DMA_TRANSFER_WIDTH_WORD)) {
            if (!g_sei_dma_chain_error) g_sei_dma_chain_error = SEI_CHAIN_ERROR_DE_LOW_BASE + bank;
            return;
        }
        g_sei_dma_chain_state |= 1UL << (SEI_CHAIN_STATE_DE_LOW_SHIFT + bank);
    }
    for (uint32_t m = 0U; m < MOTOR_AXIS_CAPACITY; m++) {
        sei_ctx_t *ctx = s_sei_channel[m].ctx;
        if (!ctx->uart_initialized || g_sei_dma_channel_error[m]) {
            continue;
        }
        if (!sei_dma_chain_setup_pulse(SEI_DMA_DE_PULSE_COUNT + m, sei_dma_chain_tx_channel(m), SEI_CHAIN_TX_DMA_REQUEST,
                                       &sei_dma_chain_cmd[m], (uint32_t)&ctx->uart_base->THR,
                                       DMA_TRANSFER_WIDTH_BYTE)) {
            if (g_sei_dma_channel_error[m] == 0U) g_sei_dma_channel_error[m] = SEI_CHAIN_ERROR_TX_BASE + m;
            continue;
        }
        g_sei_dma_chain_state |= (1UL << (SEI_CHAIN_STATE_TX_SHIFT + m));
    }
    clock_add_to_group(SEI_CHAIN_TIMER_CLK, BOARD_RUNNING_CORE & 0x1U);
    timer_hz = clock_get_frequency(SEI_CHAIN_TIMER_CLK);
    ticks_per_us = (timer_hz + MOTOR_US_PER_SECOND - 1U) / MOTOR_US_PER_SECOND;
    period = timer_hz / SEI_READ_FREQUENCY_HZ;
    if ((period == 0U) || (SEI_CHAIN_DE_RELEASE_US * ticks_per_us >= period)) {
        if (g_sei_dma_chain_error == 0U) g_sei_dma_chain_error = SEI_CHAIN_ERROR_TIMER;
        return;
    }
    g_sei_dma_chain_state |= SEI_CHAIN_STATE_TIMER_VALID;
    gptmr_channel_get_default_config(SEI_CHAIN_TIMER, &timer_cfg);
    timer_cfg.debug_mode = false;
    timer_cfg.dma_request_event = gptmr_dma_request_on_cmp0;
    timer_cfg.reload = period;
    timer_cfg.cmp[1] = period;
    timer_cfg.cmp[0] = SEI_CHAIN_DE_ASSERT_US * ticks_per_us;
    (void)gptmr_channel_config(SEI_CHAIN_TIMER, SEI_CHAIN_TIMER_DE_HIGH_CH,
                                &timer_cfg, false);
    g_sei_dma_chain_state |= SEI_CHAIN_STATE_DE_HIGH_TIMER;
    timer_cfg.cmp[0] = (SEI_CHAIN_DE_SETUP_US + SEI_CHAIN_DE_ASSERT_US) * ticks_per_us;
    (void)gptmr_channel_config(SEI_CHAIN_TIMER, SEI_CHAIN_TIMER_TX_CH,
                                &timer_cfg, false);
    g_sei_dma_chain_state |= SEI_CHAIN_STATE_TX_TIMER;
    timer_cfg.cmp[0] = SEI_CHAIN_DE_RELEASE_US * ticks_per_us;
    (void)gptmr_channel_config(SEI_CHAIN_TIMER, SEI_CHAIN_TIMER_DE_LOW_CH,
                                &timer_cfg, false);
    g_sei_dma_chain_state |= SEI_CHAIN_STATE_DE_LOW_TIMER;
    gptmr_channel_reset_count(SEI_CHAIN_TIMER, SEI_CHAIN_TIMER_DE_HIGH_CH);
    gptmr_channel_reset_count(SEI_CHAIN_TIMER, SEI_CHAIN_TIMER_TX_CH);
    gptmr_channel_reset_count(SEI_CHAIN_TIMER, SEI_CHAIN_TIMER_DE_LOW_CH);
    gptmr_start_counter(SEI_CHAIN_TIMER, SEI_CHAIN_TIMER_DE_HIGH_CH);
    gptmr_start_counter(SEI_CHAIN_TIMER, SEI_CHAIN_TIMER_TX_CH);
    gptmr_start_counter(SEI_CHAIN_TIMER, SEI_CHAIN_TIMER_DE_LOW_CH);
    sei_dma_chain_started = true;
    g_sei_dma_chain_state |= SEI_CHAIN_STATE_STARTED;
}

bool motor_sei_dma_chain_wait_first_samples(uint32_t required_channel_mask,
                                            uint32_t timeout_us)
{
    uint32_t elapsed_us = 0U;
    sei_ctx_t *const contexts[MOTOR_AXIS_CAPACITY] = {&sei_ctx_motor0, &sei_ctx_motor1,
                                  &sei_ctx_motor2, &sei_ctx_motor3};

    /* The public mask has four meaningful bits.  An empty mask is a caller
     * error: accepting it would let a PWM-enable path bypass the RS485 gate. */
    required_channel_mask &= MOTOR_HARDWARE_AXIS_MASK;
    if ((required_channel_mask == 0U) || !sei_dma_chain_started) {
        g_sei_dma_chain_startup_status = SEI_CHAIN_STARTUP_ERROR;
        return false;
    }
    g_sei_dma_chain_startup_status = SEI_CHAIN_STARTUP_WAITING;
    while (elapsed_us < timeout_us) {
        uint32_t valid_mask = 0U;

        /* The normal producer is the 16 kHz ADC ISR.  Calling the bounded
         * consumer here as well makes startup independent of ISR phasing and
         * does not issue any UART/DE transaction from the CPU. */
        /* The same consumer runs in FOC IRQ context. Protect the foreground
         * consume + snapshot together; never hold the mask across a delay. */
        uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
        motor_sei_dma_bench_service();
        if (g_sei_dma_chain_error != 0U) {
            enable_global_irq(irq_state);
            g_sei_dma_chain_startup_status = SEI_CHAIN_STARTUP_ERROR;
            return false;
        }
        for (uint32_t m = 0U; m < MOTOR_AXIS_CAPACITY; m++) {
            if (contexts[m]->dma_chain_sample_valid) {
                valid_mask |= (1UL << m);
            }
        }
        g_sei_dma_chain_first_valid_mask = valid_mask;
        enable_global_irq(irq_state);
        if ((valid_mask & required_channel_mask) == required_channel_mask) {
            g_sei_dma_chain_startup_status = SEI_CHAIN_STARTUP_PASSED;
            return true;
        }
        board_delay_us(MOTOR_STARTUP_POLL_INTERVAL_US);
        elapsed_us += MOTOR_STARTUP_POLL_INTERVAL_US;
    }
    g_sei_dma_chain_startup_status = SEI_CHAIN_STARTUP_TIMEOUT;
    return false;
}

static uint8_t sei_last_accepted_frame[MOTOR_AXIS_CAPACITY][6];

static void sei_diag_commit(volatile motor_rs485_bad_event_t *out,
                            const motor_rs485_bad_event_t *event, uint32_t reason)
{
    /* event.reason is zero during copying; publish only after all fields. */
    memcpy((void *)out, event, sizeof(*event));
    MOTOR_IPC_MEM_BARRIER();
    out->reason = reason;
}

static void sei_diag_bad(sei_ctx_t *ctx, uint32_t reason,
                         const uint8_t *block, const uint8_t *frame,
                         uint32_t candidate, int32_t delta, uint32_t limit,
                         uint32_t left, uint32_t left_after,
                         uint32_t dst, uint32_t dst_after)
{
#if MOTOR_RS485_FIRST_BAD_DIAG_ENABLE
    uint32_t m = ctx->motor_idx;
    volatile motor_rs485_bad_diag_t *diag = &motor_ipc_shm_get()->rs485_bad_diag[m];
    if (!(g_rs485_active_encoder_mask & (1U << m)) || diag->stop_cycle) return;
    if (reason == 1U) diag->protocol_count++;
    if (reason == 2U) diag->delta_count++;
    if (reason == 3U) diag->race_count++;
    if (diag->first.reason && diag->episode.reason) return;
    motor_rs485_bad_event_t event = {0};
    event.cycle = g_sei_foc_cycle;
    event.age_ticks = g_sei_foc_cycle - ctx->dma_chain_last_valid_cycle;
    event.previous = ctx->prev_abs_count;
    event.candidate = candidate;
    event.delta = delta;
    event.limit = limit;
    event.rx = g_sei_dma_stats[m][SEI_DMA_STAT_QUERIES];
    event.ok = g_sei_dma_stats[m][SEI_DMA_STAT_ACCEPTED];
    event.left_before = left; event.left_after = left_after;
    event.dst_before = dst; event.dst_after = dst_after;
    if (block) memcpy(event.block, block, 6U);
    if (frame) {
        memcpy(event.frame, frame, 6U);
        for (uint32_t i = 0U; i < 5U; i++) event.crc_calc ^= frame[i];
        event.crc_rx = frame[5];
    }
    event.frame_valid = (reason == 2U); /* Only a parsed delta-reject is valid. */
    memcpy(event.previous_frame, sei_last_accepted_frame[m], 6U);
    if (!diag->first.reason) sei_diag_commit(&diag->first, &event, reason);
    if (!diag->episode.reason) sei_diag_commit(&diag->episode, &event, reason);
#else
    (void)ctx; (void)reason; (void)block; (void)frame; (void)candidate;
    (void)delta; (void)limit; (void)left; (void)left_after; (void)dst; (void)dst_after;
#endif
}

void motor_sei_dma_diag_freeze(uint32_t channel_mask)
{
#if MOTOR_RS485_FIRST_BAD_DIAG_ENABLE
    sei_ctx_t *const contexts[MOTOR_AXIS_CAPACITY] = {&sei_ctx_motor0, &sei_ctx_motor1,
                                  &sei_ctx_motor2, &sei_ctx_motor3};
    for (uint32_t m = 0U; m < MOTOR_AXIS_CAPACITY; m++) {
        if (!(channel_mask & (1U << m))) continue;
        volatile motor_rs485_bad_diag_t *diag = &motor_ipc_shm_get()->rs485_bad_diag[m];
        if (diag->stop_cycle) continue;
        sei_ctx_t *ctx = contexts[m];
        /* Retain a specific diagnostic if a caller ever freezes a fresh frame
         * at sequence zero. Lifetime sample validity distinguishes a real
         * rollover from startup before the first frame. Preserve the original
         * first bad frame, but publish the actual stop trigger as the episode.
         * No printf or shared-structure layout change in this ISR path. */
        uint32_t age = g_sei_foc_cycle - ctx->dma_chain_last_valid_cycle;
        bool fresh_sequence_wrap = ctx->dma_chain_sample_valid &&
            ctx->dma_chain_sample_seq == 0U && age <= SEI_DMA_CHAIN_STALE_TICKS;
        if (fresh_sequence_wrap) {
            diag->episode.reason = 0U;
            sei_diag_bad(ctx, 5U, NULL, NULL, ctx->prev_abs_count, 0,
                         SEI_DMA_CHAIN_STALE_TICKS, 0U, 0U, 0U, 0U);
        } else if (!diag->episode.reason) {
            sei_diag_bad(ctx, 4U, NULL, NULL, 0U, 0, 0U, 0U, 0U, 0U, 0U);
        }
        diag->stop_age_ticks = g_sei_foc_cycle - ctx->dma_chain_last_valid_cycle;
        diag->rx_at_stop = g_sei_dma_stats[m][SEI_DMA_STAT_QUERIES];
        diag->ok_at_stop = g_sei_dma_stats[m][SEI_DMA_STAT_ACCEPTED];
        MOTOR_IPC_MEM_BARRIER();
        diag->stop_cycle = g_sei_foc_cycle;
    }
#else
    (void)channel_mask;
#endif
}

static void sei_dma_chain_consume(sei_ctx_t *ctx)
{
    if (!ctx->uart_initialized || g_sei_dma_channel_error[ctx->motor_idx]) {
        return;
    }
    uint32_t m = ctx->motor_idx;
    uint32_t dst = SEI_DMA_CONTROLLER->CHCTRL[ctx->dma_channel].DSTADDR;
    uint32_t left = dma_get_remaining_transfer_size(SEI_DMA_CONTROLLER, ctx->dma_channel);
    uint32_t b0 = core_local_mem_to_sys_address(BOARD_RUNNING_CORE,
        (uint32_t)&sei_dma_chain_rx_buf[m][0][0]);
    uint32_t b1 = core_local_mem_to_sys_address(BOARD_RUNNING_CORE,
        (uint32_t)&sei_dma_chain_rx_buf[m][1][0]);
    uint8_t active;
    uint8_t complete;
    uint8_t raw[SEI_DMA_CHAIN_BLOCK_BYTES];
    uint8_t parsed_frame[6] = {0}, trial[6] = {0};
    uint32_t abs_pos;

    if (left == 0U) {
        return; /* descriptor swap in progress: never expose a torn frame */
    }
    if ((dst >= b0) && (dst < (b0 + SEI_DMA_CHAIN_BLOCK_BYTES))) {
        active = 0U;
    } else if ((dst >= b1) && (dst < (b1 + SEI_DMA_CHAIN_BLOCK_BYTES))) {
        active = 1U;
    } else {
        return;
    }
    complete = active ^ 1U;
    ctx->dma_active_buf = active;
    g_sei_dma_remaining[m] = left;
    if (complete == ctx->dma_last_consumed_buf) {
        return;
    }
    for (uint32_t i = 0U; i < SEI_DMA_CHAIN_BLOCK_BYTES; i++) {
        raw[i] = sei_dma_chain_rx_buf[m][complete][i];
    }
    /* If DMA entered the copied buffer, the snapshot may be torn. Drop the
     * partial stream too; never join a suspect block to the next one. */
    uint32_t dst_after = SEI_DMA_CONTROLLER->CHCTRL[ctx->dma_channel].DSTADDR;
    uint32_t left_after = dma_get_remaining_transfer_size(SEI_DMA_CONTROLLER, ctx->dma_channel);
    uint32_t active_base = active ? b1 : b0;
    if ((left_after == 0U) || (left_after > left) ||
        (dst_after < active_base) || (dst_after >= active_base + SEI_DMA_CHAIN_BLOCK_BYTES)) {
        sei_diag_bad(ctx, 3U, raw, NULL, 0U, 0, 0U,
                     left, left_after, dst, dst_after);
        ctx->dma_chain_stream.count = 0U;
        /* A failed DMA snapshot is not a contradictory position sample.
         * Keep a previous CRC-valid candidate for bounded recovery below;
         * neither the candidate nor a dropped block refreshes freshness. */
        return;
    }
    ctx->dma_last_consumed_buf = complete;
    g_sei_dma_stats[m][SEI_DMA_STAT_QUERIES]++;
    g_sei_dma_stats[m][SEI_DMA_STAT_COMPLETED]++;
    bool frame_valid = false;
    for (uint32_t i = 0U; i < SEI_DMA_CHAIN_BLOCK_BYTES; i++) {
        /* Last attempted window is diagnostic only, not necessarily a frame. */
        if (i == SEI_DMA_CHAIN_BLOCK_BYTES - 1U && ctx->dma_chain_stream.count == 5U) {
            memcpy(trial, ctx->dma_chain_stream.bytes, 5U);
            trial[5] = raw[i];
        }
        if (sei_abs_stream_feed_capture(&ctx->dma_chain_stream, raw[i], &abs_pos, parsed_frame))
            frame_valid = true;
    }
    if (frame_valid) {
        uint32_t age = g_sei_foc_cycle - ctx->dma_chain_last_valid_cycle;
        uint32_t allowed_delta = sei_chain_delta_limit(age);
        /* A valid CRC does not authorise a discontinuous mechanical angle.
         * Use the same acceptance decision for commutation and position. */
        if (ctx->position_valid) {
            int32_t delta = sei_chain_short_delta(abs_pos, ctx->prev_abs_count);
            uint32_t magnitude = (uint32_t)((delta < 0) ? -delta : delta);
            {
            bool anomalous = ctx->dma_chain_candidate_valid ||
                (age > 2U * SEI_GET_THETA_DECIMATE) ||
                (magnitude > sei_chain_delta_limit(SEI_GET_THETA_DECIMATE));
            if (age > SEI_DMA_CHAIN_STALE_TICKS ||
                magnitude > sei_chain_recovery_limit(age)) {
                ctx->dma_chain_candidate_valid = false;
                sei_diag_bad(ctx, 2U, raw, parsed_frame, abs_pos, delta,
                             sei_chain_recovery_limit(age), left, left_after, dst, dst_after);
                g_sei_stats[SEI_STAT_REJECTED]++;
                g_sei_abs_delta_reject_cnt++;
                s_chain_delta_reject[m]++;
                return;
            }
            if (anomalous) {
                uint32_t candidate_age = g_sei_foc_cycle - ctx->dma_chain_candidate_cycle;
                int32_t step = sei_chain_short_delta(abs_pos, ctx->dma_chain_candidate_count);
                uint32_t step_magnitude = (uint32_t)((step < 0) ? -step : step);
                bool confirmed = ctx->dma_chain_candidate_valid && candidate_age != 0U &&
                    /* DMA block/parser gaps can exceed two read periods.
                     * Confirm two valid observations within the ORIGINAL
                     * stale deadline, not necessarily adjacent DMA blocks.
                     * The trusted-anchor bound above and step bound below
                     * still apply; candidates cannot extend the deadline. */
                    candidate_age <= SEI_DMA_CHAIN_STALE_TICKS &&
                    step_magnitude <= sei_chain_delta_limit(candidate_age);
                ctx->dma_chain_candidate_count = abs_pos;
                ctx->dma_chain_candidate_cycle = g_sei_foc_cycle;
                ctx->dma_chain_candidate_valid = !confirmed;
                if (!confirmed) {
                    sei_diag_bad(ctx, 2U, raw, parsed_frame, abs_pos, delta,
                                 sei_chain_delta_limit(SEI_GET_THETA_DECIMATE),
                                 left, left_after, dst, dst_after);
                    g_sei_stats[SEI_STAT_REJECTED]++;
                    g_sei_abs_delta_reject_cnt++;
                    s_chain_delta_reject[m]++;
                    return;
                }
                /* Both candidate continuity and bounded trusted-anchor travel
                 * passed. Publish the CURRENT real frame, never a delta jump
                 * manufactured from the quarantined candidate. */
                allowed_delta = sei_chain_recovery_limit(age);
            }
            }
            if (magnitude > allowed_delta) {
                sei_diag_bad(ctx, 2U, raw, parsed_frame, abs_pos, delta, allowed_delta,
                             left, left_after, dst, dst_after);
                g_sei_stats[SEI_STAT_REJECTED]++;
                g_sei_abs_delta_reject_cnt++;
                s_chain_delta_reject[m]++;
                return;
            }
        }
        /* Preserve the released multi-turn feedback and freshness contract. */
        if (!ctx->position_valid) {
            ctx->position_count = (int32_t)abs_pos;
            ctx->position_valid = true;
        } else {
            int32_t delta = (int32_t)abs_pos - (int32_t)ctx->position_prev_count;
            if (delta > (int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) delta -= (int32_t)SEI_SINGLE_TURN_RESOLUTION;
            if (delta < -(int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) delta += (int32_t)SEI_SINGLE_TURN_RESOLUTION;
            /* Already validated above; do not silently discard multi-turn
             * motion using a second, smaller fixed per-read threshold. */
            ctx->position_count += delta;
        }
        ctx->position_prev_count = abs_pos;
        ctx->dma_chain_last_valid_cycle = g_sei_foc_cycle;
        g_sei_last_abs_readback[m] = abs_pos;
        ctx->prev_abs_count = abs_pos;
        memcpy(sei_last_accepted_frame[m], parsed_frame, 6U);
#if MOTOR_RS485_FIRST_BAD_DIAG_ENABLE
        volatile motor_rs485_bad_diag_t *diag = &motor_ipc_shm_get()->rs485_bad_diag[m];
        if (!diag->stop_cycle) diag->episode.reason = 0U;
#endif
        ctx->large_delta_streak = 0U;
        g_sei_dma_stats[m][SEI_DMA_STAT_ACCEPTED]++;
        g_sei_stats[SEI_STAT_ACCEPTED]++;
        if (m == 0U) g_sei_last_abs_motor0 = abs_pos;
        if (m == 1U) g_sei_last_abs_motor1 = abs_pos;
        if (m == 2U) g_sei_last_abs_motor2 = abs_pos;
        if (m == 3U) g_sei_last_abs_motor3 = abs_pos;
        /* Publish only after the complete buffer has passed frame parsing.
         * The FOC callback compares this sequence with its own seen value,
         * therefore it never reads a buffer currently owned by XDMA. */
        ctx->dma_chain_sample_seq++;
        ctx->dma_chain_sample_valid = true;
    } else {
        /* No parsed frame is not evidence of a different mechanical angle.
         * Preserve the last valid candidate across byte resynchronisation;
         * its age and the unchanged trusted-anchor deadline remain bounded. */
        uint32_t p = (uint32_t)trial[2] | ((uint32_t)trial[3] << 8U) | ((uint32_t)trial[4] << 16U);
        sei_diag_bad(ctx, 1U, raw, trial, p, 0, 0U,
                     left, left_after, dst, dst_after);
        g_sei_stats[SEI_STAT_REJECTED]++;
    }
}

void motor_sei_dma_bench_service(void)
{
    if (!sei_dma_chain_started) {
        return;
    }
#if MOTOR_RS485_FIRST_BAD_DIAG_ENABLE
    static uint32_t previous_enabled;
    uint32_t enabled = g_rs485_active_encoder_mask;
    uint32_t rising = enabled & ~previous_enabled;
    for (uint32_t m = 0U; m < MOTOR_AXIS_CAPACITY; m++) {
        volatile motor_rs485_bad_diag_t *diag = &motor_ipc_shm_get()->rs485_bad_diag[m];
        if ((rising & (1U << m)) && !diag->stop_cycle)
            memset((void *)diag, 0, sizeof(*diag));
    }
    previous_enabled = enabled;
#endif
    /* W1C the GPTMR compare events.  DE/TX/RX data movement is entirely DMA;
     * this bounded consumer only releases the timer event and publishes a
     * completed ping-pong frame for the next FOC angle callback. */
    gptmr_clear_status(SEI_CHAIN_TIMER, SEI_CHAIN_TIMER_CMP0_FLAGS);
    sei_dma_chain_consume(&sei_ctx_motor0);
    sei_dma_chain_consume(&sei_ctx_motor1);
    sei_dma_chain_consume(&sei_ctx_motor2);
    sei_dma_chain_consume(&sei_ctx_motor3);
}

uint32_t motor_sei_dma_chain_stale_mask(uint32_t max_age_ticks)
{
    static sei_ctx_t *const ctx[MOTOR_AXIS_CAPACITY] = {
        &sei_ctx_motor0, &sei_ctx_motor1, &sei_ctx_motor2, &sei_ctx_motor3
    };
    uint32_t stale = 0U;
    for (uint32_t i = 0U; i < MOTOR_AXIS_CAPACITY; i++) {
        if (ctx[i]->uart_initialized &&
            ((!ctx[i]->dma_chain_sample_valid) ||
             ((g_sei_foc_cycle - ctx[i]->dma_chain_last_valid_cycle) > max_age_ticks))) {
            stale |= 1U << i;
        }
    }
    return stale;
}
void motor_sei_start_diag(uint32_t channel, uint32_t *rx, uint32_t *ok,
                          uint32_t *reject, uint32_t *age)
{
    static sei_ctx_t *const ctx[MOTOR_AXIS_CAPACITY] = {
        &sei_ctx_motor0, &sei_ctx_motor1, &sei_ctx_motor2, &sei_ctx_motor3
    };
    *rx = g_sei_dma_stats[channel][SEI_DMA_STAT_QUERIES];
    *ok = g_sei_dma_stats[channel][SEI_DMA_STAT_ACCEPTED];
    *reject = s_chain_delta_reject[channel];
    *age = g_sei_foc_cycle - ctx[channel]->dma_chain_last_valid_cycle;
}
#else
void motor_sei_dma_diag_freeze(uint32_t channel_mask)
{
    (void)channel_mask;
}

void motor_sei_dma_chain_start(void)
{
}
void motor_sei_start_diag(uint32_t channel, uint32_t *rx, uint32_t *ok,
                          uint32_t *reject, uint32_t *age)
{
    *rx = g_sei_dma_stats[channel][SEI_DMA_STAT_QUERIES];
    *ok = g_sei_dma_stats[channel][SEI_DMA_STAT_ACCEPTED];
    *reject = 0U;
    *age = 0U; /* Chain-only freshness/delta diagnostics are unavailable. */
}
#endif /* SEI_READ_MODE_DMA_CHAIN */

static hpm_mcl_stat_t motor_sei_init_channel(uint32_t channel)
{
    if (channel >= MOTOR_AXIS_CAPACITY) return mcl_fail;
    const sei_channel_config_t *cfg = &s_sei_channel[channel];
    sei_ctx_t *ctx = cfg->ctx;
    if (ctx->uart_initialized) return mcl_success;
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    g_sei_dma_chain_init_called |= 1UL << channel;
#endif
    memset(ctx, 0, sizeof(*ctx));
    sei_init_pins(cfg);
    ctx->uart_base = cfg->uart;
    ctx->uart_clk = cfg->clock;
    ctx->theta_direction = cfg->direction;
    ctx->motor_idx = channel;
    ctx->dma_channel = cfg->dma_channel;
    ctx->dma_request = cfg->dma_request;
    hpm_mcl_stat_t ret = uart_peripheral_init(ctx);
    if (ret == mcl_success) {
#if (SEI_READ_MODE == SEI_READ_MODE_UART_DMA)
        sei_dma_init_channel(ctx);
        intc_m_enable_irq_with_priority(cfg->irq, 1);
#elif (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
        g_sei_dma_chain_state |= SEI_CHAIN_STATE_CHANNEL_BIT(SEI_CHAIN_STATE_UART_SHIFT, channel);
#endif
        ctx->uart_initialized = true;
    }
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    if ((ret != mcl_success) && (g_sei_dma_channel_error[channel] == 0U))
        g_sei_dma_channel_error[channel] = SEI_CHAIN_ERROR_UART_INIT_BASE + channel;
#endif
    return ret;
}

hpm_mcl_stat_t motor_sei_init_motor0(void) { return motor_sei_init_channel(0U); }
hpm_mcl_stat_t motor_sei_init_motor1(void) { return motor_sei_init_channel(1U); }
hpm_mcl_stat_t motor_sei_init_motor2(void) { return motor_sei_init_channel(2U); }
hpm_mcl_stat_t motor_sei_init_motor3(void) { return motor_sei_init_channel(3U); }

void motor_sei_foc_begin_cycle(void)
{
    g_sei_foc_cycle++;
}

#if (SEI_READ_MODE == SEI_READ_MODE_UART_DMA)
/* FOC-side DMA consumer.  It never waits for UART state: a completed DMA
 * DMA frame updates the angle estimate, while an unfinished request simply
 * continues extrapolation.  A fresh request is launched only in that motor's
 * existing 2 kHz slot. */
static hpm_mcl_stat_t sei_foc_get_theta_dma(sei_ctx_t *ctx,
                                           volatile uint32_t *last_abs_pub,
                                           uint32_t motor_idx)
{
    uint32_t abs_pos;
    /* sei_dma_poll_read() advances prev_abs_count when it validates a frame.
     * Retain the preceding count here so a DMA-path speed peak can report the
     * exact two physical samples, just as the legacy blocking diagnostics do. */
    uint32_t prev_abs_count = ctx->prev_abs_count;
    uint8_t alm;
    bool got_sample = sei_dma_poll_read(ctx, motor_idx, &abs_pos, &alm);

    if (got_sample) {
        sei_dma_speed_diag_t *diag = (sei_dma_speed_diag_t *)&g_sei_dma_speed_diag[motor_idx];
        int32_t count_delta = (int32_t)abs_pos - (int32_t)prev_abs_count;
        if (count_delta > (int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) {
            count_delta -= (int32_t)SEI_SINGLE_TURN_RESOLUTION;
        } else if (count_delta < -(int32_t)(SEI_SINGLE_TURN_RESOLUTION / 2U)) {
            count_delta += (int32_t)SEI_SINGLE_TURN_RESOLUTION;
        }
        float abs_theta = (float)abs_pos *
            (ctx->theta_direction * 2.0f * MCL_PI / (float)SEI_SINGLE_TURN_RESOLUTION);
        if (last_abs_pub != NULL) {
            *last_abs_pub = abs_pos;
        }
        if (ctx->abs_resynced) {
            /* A synchronous main-thread read (notably the last read of angle
             * alignment) rebases last_raw_abs_theta.  The first asynchronous
             * DMA completion after it must establish a fresh baseline, not
             * divide the alignment/settling movement by one 16 kHz period. */
            ctx->est_speed = 0.0f;
            ctx->abs_resynced = false;
        } else if (ctx->theta_valid &&
                   (ctx->ticks_since_read >= (SEI_GET_THETA_DECIMATE - 1U))) {
            float dt = (float)(ctx->ticks_since_read + 1U) * SEI_FOC_PERIOD_S;
            if (dt > 1e-5f) {
                float d = sei_wrap_pi(abs_theta - ctx->last_raw_abs_theta);
                ctx->est_speed = d / dt;
                float a = (ctx->est_speed < 0.0f) ? -ctx->est_speed : ctx->est_speed;
                if (a > g_sei_est_speed_max) {
                    g_sei_est_speed_max = a;
                    g_sei_speed_peak_dt = dt;
                    g_sei_speed_peak_delta = d;
                    g_sei_speed_peak_ticks = ctx->ticks_since_read;
                    g_sei_speed_peak_read_div = ctx->read_div;
                    g_sei_speed_peak_abs_count = abs_pos;
                    g_sei_speed_peak_prev_abs_count = prev_abs_count;
                }
            }
        } else {
            ctx->est_speed = 0.0f;
        }
        diag->accepted_count++;
        diag->abs_count = abs_pos;
        diag->prev_abs_count = prev_abs_count;
        diag->count_delta = count_delta;
        diag->ticks_since_read = ctx->ticks_since_read;
        diag->read_div = ctx->read_div;
        diag->dma_age_ticks = ctx->dma_age_ticks;
        diag->est_speed = ctx->est_speed;
        if (fabsf(ctx->est_speed) > diag->peak_abs_speed) {
            diag->peak_abs_speed = fabsf(ctx->est_speed);
            diag->peak_abs_count = abs_pos;
            diag->peak_prev_abs_count = prev_abs_count;
            diag->peak_count_delta = count_delta;
            diag->peak_ticks_since_read = ctx->ticks_since_read;
        }
        /* Co-run forensics: expose the live speed estimate and log a compact
         * per-frame ring so a single debugger halt shows whether the FOC loop
         * ever saw real motion (non-zero est_speed) before a false overspeed. */
        g_sei_est_speed_exposed[motor_idx] = ctx->est_speed;
        {
            uint32_t h = g_sei_trace_head[motor_idx];
            uint32_t idx = h % SEI_TRACE_CAP;
            g_sei_trace_cycle[motor_idx][idx] = g_sei_foc_cycle;
            g_sei_trace_ticks[motor_idx][idx] = ctx->ticks_since_read;
            g_sei_trace_cnt_delta[motor_idx][idx] = count_delta;
            g_sei_trace_est[motor_idx][idx] = ctx->est_speed;
            g_sei_trace_head[motor_idx] = h + 1U;
        }
        ctx->last_raw_abs_theta = abs_theta;
        ctx->prev_theta = abs_theta;
        ctx->ticks_since_read = 0U;
    } else {
        ctx->ticks_since_read++;
        ctx->prev_theta += ctx->est_speed * SEI_FOC_PERIOD_S;
        ctx->prev_theta = sei_mod_range(ctx->prev_theta, 0.0f, (float)MCL_2PI);
    }

    if ((!ctx->dma_pending) &&
        ((g_sei_foc_cycle % SEI_GET_THETA_DECIMATE) == sei_foc_slot(motor_idx))) {
        (void)sei_dma_start_read(ctx, motor_idx);
    }
    ctx->read_div = g_sei_foc_cycle % SEI_GET_THETA_DECIMATE;
    return ctx->theta_valid ? mcl_success : mcl_fail;
}

void motor_sei_dma_bench_service(void)
{
    /* This is deliberately independent of hpm_mcl_encoder_process(): the
     * receive-only image must prove the four UART/DMA links without applying
     * alignment current or executing a motor loop.  All ready UARTs are
     * serviced in the same ADC3 16 kHz tick, so /1 genuinely requests all
     * four links at 16 kHz instead of leaving axes 1..3 in unmatched slots. */
    motor_sei_foc_begin_cycle();
    if (sei_ctx_motor0.uart_initialized) {
        (void)sei_foc_get_theta_dma(&sei_ctx_motor0, &g_sei_last_abs_motor0, 0U);
    }
    if (sei_ctx_motor1.uart_initialized) {
        (void)sei_foc_get_theta_dma(&sei_ctx_motor1, &g_sei_last_abs_motor1, 1U);
    }
    if (sei_ctx_motor2.uart_initialized) {
        (void)sei_foc_get_theta_dma(&sei_ctx_motor2, &g_sei_last_abs_motor2, 2U);
    }
    if (sei_ctx_motor3.uart_initialized) {
        (void)sei_foc_get_theta_dma(&sei_ctx_motor3, &g_sei_last_abs_motor3, 3U);
    }
}
#endif

#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
/* DMA-chain FOC-side angle accessor.  TX/DE/RX have already run without CPU
 * intervention; this only observes the validated ping-pong completion made
 * by motor_sei_dma_bench_service() at the beginning of the ADC ISR. */
static hpm_mcl_stat_t sei_foc_get_theta_dma_chain(sei_ctx_t *ctx,
                                                  volatile uint32_t *last_abs_pub)
{
    if (ctx->dma_chain_seen_seq != ctx->dma_chain_sample_seq) {
        uint32_t abs_pos = (last_abs_pub != NULL) ? *last_abs_pub : 0U;
        uint32_t sample_gap = ctx->dma_chain_sample_seq - ctx->dma_chain_seen_seq;
        /* MCL subtracts encoder->theta_initial itself.  Therefore this
         * callback must always publish the raw mechanical encoder angle, just
         * as the synchronous get_theta() path does; application position-zero
         * is a higher-level control reference and must not enter commutation. */
        float raw_abs_theta = (float)abs_pos *
            (ctx->theta_direction * 2.0f * MCL_PI / (float)SEI_SINGLE_TURN_RESOLUTION);

        ctx->dma_chain_seen_seq = ctx->dma_chain_sample_seq;
        g_sei_chain_newframe[ctx->motor_idx]++;
        /* An axis is deliberately absent from the shared ADC3 service while
         * another bridge is being aligned.  Its DMA producer still advances,
         * so its first later encoder_process() can observe thousands of
         * frames at once.  That is a rebase, never a one-FOC-tick velocity
         * sample; treating it as the latter injects a false high speed into
         * the speed PI immediately before the commissioning command. */
        if (ctx->theta_valid && !ctx->abs_resynced && (sample_gap == 1U)) {
            g_sei_chain_anchor_ok[ctx->motor_idx]++;
            /* Use the producer's FOC publication clock, not accessor-call
             * counts. At 16K four frames normally span four FOC intervals;
             * missing frames lengthen the actual window. Unsigned subtraction
             * also handles g_sei_foc_cycle rollover. The six-byte DMA block is
             * essential: it keeps publication aligned with physical replies. */
            ctx->dma_chain_speed_elapsed_ticks = ctx->dma_chain_last_valid_cycle -
                                                 ctx->dma_chain_speed_anchor_cycle;
            ctx->dma_chain_speed_ticks++;
            if (ctx->dma_chain_speed_ticks >= SEI_DMA_CHAIN_SPEED_DECIMATE) {
                /* dt = publication-cycle delta * FOC_period (no +1) spans
                 * the frames between two speed anchors at every read rate
                 * (4*62.5us=250us at 16 kHz, 8*62.5us=500us at 2 kHz). */
                float dt = (float)ctx->dma_chain_speed_elapsed_ticks *
                           SEI_FOC_PERIOD_S;
                float spd = 0.0f;
                float delta = 0.0f;
                if (dt > 1e-5f) {
                    delta = sei_wrap_pi(raw_abs_theta -
                                        ctx->dma_chain_speed_anchor_theta);
                    spd = delta / dt;
                }
                /* Keep the estimator's physical speed cap in addition to
                 * the count/time acceptance gate. Restart the window anchor
                 * after an outlier without injecting a zero-speed sample. */
                /* The angle gate has already bounded delta by elapsed time.
                 * A fixed window-angle limit falsely rejects longer valid
                 * windows after a skipped frame; retain the physical speed cap. */
                if ((spd > SEI_DMA_CHAIN_SPEED_CAP_RAD_S) ||
                    (spd < -SEI_DMA_CHAIN_SPEED_CAP_RAD_S)) {
                    /* Hold the prior estimate for one invalid window rather
                     * than injecting zero-speed torque into the PI. */
                } else {
                    ctx->est_speed = spd;
                }
                ctx->dma_chain_speed_anchor_theta = raw_abs_theta;
                ctx->dma_chain_speed_anchor_cycle = ctx->dma_chain_last_valid_cycle;
                ctx->dma_chain_speed_ticks = 0U;
                ctx->dma_chain_speed_elapsed_ticks = 0U;
            }
        } else {
            /* First frame, a synchronous alignment rebase, or an inactive
             * axis catching up with the producer: establish a baseline rather
             * than manufacturing a one-cycle speed impulse. */
            g_sei_chain_rebase_total[ctx->motor_idx]++;
            ctx->est_speed = 0.0f;
            ctx->abs_resynced = false;
            ctx->dma_chain_speed_anchor_theta = raw_abs_theta;
            ctx->dma_chain_speed_anchor_cycle = ctx->dma_chain_last_valid_cycle;
            ctx->dma_chain_speed_ticks = 0U;
            ctx->dma_chain_speed_elapsed_ticks = 0U;
        }
        ctx->last_raw_abs_theta = raw_abs_theta;
        ctx->prev_theta = sei_mod_range(raw_abs_theta, 0.0f, (float)MCL_2PI);
        ctx->ticks_since_read = 0U;
        ctx->theta_valid = true;
    } else {
        ctx->ticks_since_read++;
        ctx->prev_theta += ctx->est_speed * SEI_FOC_PERIOD_S;
        ctx->prev_theta = sei_mod_range(ctx->prev_theta, 0.0f, (float)MCL_2PI);
    }
    /* The GPTMR chain begins after MCL's four encoder initialisations.  There
     * can therefore be one ADC tick before the first UART reply completes.
     * Keep the zero/previous angle during that bounded priming interval: a
     * failure here makes MCL latch encoder_status_fail and print from every
     * later ISR, which both invalidates a timing test and is not a useful
     * response to an asynchronous transport's first-frame latency. */
    return mcl_success;
}

/* During the optional DMA-streaming alignment bench, the UART RX register is
 * owned by XDMA.  hpm_mcl_motor_angle_alignment() ends by asking get_theta()
 * for theta_initial from main context, so use the most recently validated
 * ping-pong sample rather than attempting a competing synchronous transfer. */
static hpm_mcl_stat_t sei_get_theta_dma_chain_for_alignment(sei_ctx_t *ctx,
                                                            volatile uint32_t *last_abs_pub)
{
    uint32_t abs_pos;
    float raw_abs_theta;

    if ((!ctx->dma_chain_sample_valid) || (last_abs_pub == NULL)) {
        return mcl_fail;
    }
    abs_pos = *last_abs_pub;
    raw_abs_theta = (float)abs_pos *
        (ctx->theta_direction * 2.0f * MCL_PI / (float)SEI_SINGLE_TURN_RESOLUTION);
    ctx->last_raw_abs_theta = raw_abs_theta;
    ctx->prev_theta = sei_mod_range(raw_abs_theta, 0.0f, (float)MCL_2PI);
    ctx->est_speed = 0.0f;
    ctx->ticks_since_read = 0U;
    ctx->dma_chain_speed_anchor_theta = raw_abs_theta;
    ctx->dma_chain_speed_anchor_cycle = ctx->dma_chain_last_valid_cycle;
    ctx->dma_chain_speed_ticks = 0U;
    ctx->dma_chain_speed_elapsed_ticks = 0U;
    ctx->dma_chain_seen_seq = ctx->dma_chain_sample_seq;
    ctx->abs_resynced = true;
    ctx->theta_valid = true;
    return mcl_success;
}
#endif

/* Shared decimation + linear interpolation for the FOC ISR get_theta() path.
 * A four-axis build assigns the four UARTs to slots 0, 2, 4 and 6 of the
 * eight-PWM-tick interval.  Thus each axis is still sampled at 2 kHz but no
 * FOC ISR ever waits for more than one RS485 response.  It interpolates the
 * returned electrical angle at the last measured speed between reads so
 * reads. A held (stale) angle would make MCL's per-tick speed estimate collapse
 * to ~0 (the encoder computes speed = angle_delta / ts every tick); interpolation
 * keeps the speed-loop feedback continuous. On a failed read we keep advancing at
 * the last estimated speed, so a rare bad frame never freezes the FOC or injects a
 * speed glitch. */
static hpm_mcl_stat_t sei_foc_get_theta(sei_ctx_t *ctx,
                                       volatile uint32_t *last_abs_pub,
                                       uint32_t motor_idx)
{
    /* During angle alignment the FOC ISR returns a placeholder (0) without
     * touching the RS485 bus, so read_div/prev_theta freeze at their pre-align
     * values. At the end of alignment MCL calls get_raw_theta() (main thread)
     * to establish theta_initial — that read MUST be a real RS485 read, else
     * the decimation/interpolation path returns the stale pre-align angle and
     * the electrical-angle zero point ends up offset (motor locks/hums). */
    bool force_read = g_sei_align_active[motor_idx];
    bool is_foc_read = g_sei_in_foc_isr[motor_idx];
#if (SEI_READ_MODE == SEI_READ_MODE_UART_DMA)
    if (is_foc_read && !force_read) {
        return sei_foc_get_theta_dma(ctx, last_abs_pub, motor_idx);
    }
#elif (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    if (is_foc_read && !force_read) {
        return sei_foc_get_theta_dma_chain(ctx, last_abs_pub);
    }
    if (force_read && sei_dma_chain_started) {
        return sei_get_theta_dma_chain_for_alignment(ctx, last_abs_pub);
    }
#endif
    bool do_read = force_read || !is_foc_read ||
                   ((g_sei_foc_cycle % SEI_GET_THETA_DECIMATE) == sei_foc_slot(motor_idx));
    ctx->read_div = g_sei_foc_cycle % SEI_GET_THETA_DECIMATE;

    if (do_read) {
        uint32_t abs_pos;
        uint8_t alm;
        if (sei_read_abs_uart(ctx, &abs_pos, &alm) == mcl_success) {
            if (last_abs_pub != NULL) {
                g_sei_stats[SEI_STAT_QUERIES]++;
                g_sei_stats[SEI_STAT_ACCEPTED]++;
                *last_abs_pub = abs_pos;
            }
            float abs_theta = (float)abs_pos *
                (ctx->theta_direction * 2.0f * MCL_PI / (float)SEI_SINGLE_TURN_RESOLUTION);
            if (force_read || ctx->abs_resynced) {
                /* Alignment just re-positioned the rotor (it was pulled to the
                 * d-axis by a large current), so the angle jumped by an
                 * arbitrary amount. Do NOT fold that jump into est_speed (it
                 * would inject a huge fake speed and make theta drift ~90deg
                 * right after alignment). Reset the interpolation state instead.
                 * Also reset read_div so the next real read lands a full
                 * DECIMATE ticks later — otherwise (if read_div happened to be
                 * 7) the next do_read sees ticks_since_read==0, dt=62.5us and
                 * est_speed explodes to ~40k rad/s, wrecking the speed loop. */
                ctx->last_raw_abs_theta = abs_theta;
                ctx->prev_theta = abs_theta;
                ctx->est_speed = 0.0f;
                ctx->ticks_since_read = 0U;
                ctx->read_div = 1U;   /* next call is an inter-read tick, so the
                                       * first real read lands DECIMATE ticks later */
                ctx->theta_valid = true;
                ctx->abs_resynced = false;
            } else {
                if (ctx->theta_valid &&
                    (ctx->ticks_since_read >= (SEI_GET_THETA_DECIMATE - 1U))) {
                    /* ticks_since_read counts the 7 inter-read (else) ticks;
                     * the do_read tick itself is also part of the interval, so
                     * the real span is ticks_since_read + 1 ticks (8 total). */
                    float dt = (float)(ctx->ticks_since_read + 1U) * SEI_FOC_PERIOD_S;
                    if (dt > 1e-5f) {
                        float d = sei_wrap_pi(abs_theta - ctx->last_raw_abs_theta);
                        ctx->est_speed = d / dt;
                        float a = (ctx->est_speed < 0.0f) ? -ctx->est_speed : ctx->est_speed;
                        if (a > g_sei_est_speed_max) {
                            g_sei_est_speed_max = a;
                            g_sei_speed_peak_dt = dt;
                            g_sei_speed_peak_delta = d;
                            g_sei_speed_peak_ticks = ctx->ticks_since_read;
                            g_sei_speed_peak_read_div = ctx->read_div;
                            g_sei_speed_peak_abs_count = abs_pos;
                            g_sei_speed_peak_prev_abs_count = ctx->prev_abs_count;
                        }
                    }
                } else {
                    /* A main-thread absolute-angle read, alignment hand-off or
                     * failed-read recovery can rebase ticks_since_read between
                     * two ISR reads.  The corresponding raw-angle difference
                     * is not a one-sample speed measurement.  Rebase silently
                     * rather than dividing that old difference by one PWM
                     * period and feeding a false speed impulse to the loop. */
                    ctx->est_speed = 0.0f;
                }
                ctx->last_raw_abs_theta = abs_theta;
                ctx->prev_theta = abs_theta;
                ctx->ticks_since_read = 0U;
                ctx->theta_valid = true;
            }
        } else {
            if (last_abs_pub != NULL) {
                g_sei_stats[SEI_STAT_QUERIES]++;
            }
        }
    } else {
        ctx->ticks_since_read++;
        ctx->prev_theta += ctx->est_speed * SEI_FOC_PERIOD_S;
        ctx->prev_theta = sei_mod_range(ctx->prev_theta, 0.0f, (float)MCL_2PI);
    }

    return (ctx->theta_valid) ? mcl_success : mcl_fail;
}

/* Speed output for encoder_method_user. The SEI est_speed is already a clean
 * average over one RS485-read interval (~500us); hand it straight to MCL. */
static hpm_mcl_stat_t sei_process_speed(sei_ctx_t *ctx, float theta,
                                        float *speed, float *theta_forecast)
{
    /* Alignment forces MCL's mechanical angle to zero while the DMA producer
     * continues to publish real rotor angles.  Feeding the pre-alignment
     * producer velocity through the user-speed callback in that interval
     * makes the encoder IIR retain a fictitious high speed; the resulting
     * theta forecast can bias the current loop exactly while PWM is released
     * for electrical-zero acquisition.  Alignment has its speed loop
     * disabled, so a zero speed is both the safe and physically meaningful
     * sample until the post-alignment raw-angle rebase completes. */
    if ((ctx->motor_idx < MOTOR_AXIS_CAPACITY) && g_sei_align_active[ctx->motor_idx]) {
        *speed = 0.0f;
        *theta_forecast = theta;
        return mcl_success;
    }
    *speed = ctx->est_speed;
    *theta_forecast = theta;
    return mcl_success;
}

hpm_mcl_stat_t motor_sei_process_speed_motor0(float theta, float *speed, float *theta_forecast)
{
    return sei_process_speed(&sei_ctx_motor0, theta, speed, theta_forecast);
}

hpm_mcl_stat_t motor_sei_process_speed_motor1(float theta, float *speed, float *theta_forecast)
{
    return sei_process_speed(&sei_ctx_motor1, theta, speed, theta_forecast);
}

hpm_mcl_stat_t motor_sei_process_speed_motor2(float theta, float *speed, float *theta_forecast)
{
    return sei_process_speed(&sei_ctx_motor2, theta, speed, theta_forecast);
}

hpm_mcl_stat_t motor_sei_process_speed_motor3(float theta, float *speed, float *theta_forecast)
{
    return sei_process_speed(&sei_ctx_motor3, theta, speed, theta_forecast);
}

hpm_mcl_stat_t motor_sei_get_theta_motor0(float *theta)
{
    /* Blocking transports cannot share UART with main-thread alignment.
     * DMA-chain mode only consumes published frames, so always return the
     * measured angle. The alignment helper releases force_theta BEFORE its
     * final 100 ms hold; a placeholder there rotates the holding vector by
     * -theta_initial and can corrupt the acquired electrical zero. */
#if (SEI_READ_MODE != SEI_READ_MODE_DMA_CHAIN)
    if (g_sei_align_active[0] && g_sei_in_foc_isr[0]) {
        *theta = 0.0f;
        return mcl_success;
    }
#endif
    hpm_mcl_stat_t st = sei_foc_get_theta(&sei_ctx_motor0, &g_sei_last_abs_motor0, 0);
    if (st != mcl_success) {
        return st;
    }
    *theta = sei_ctx_motor0.prev_theta;
    return mcl_success;
}

bool motor_sei_dma_chain_get_position_count(uint32_t channel, int64_t *count, float *direction)
{
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    static sei_ctx_t *const contexts[MOTOR_AXIS_CAPACITY] = {
        &sei_ctx_motor0, &sei_ctx_motor1, &sei_ctx_motor2, &sei_ctx_motor3,
    };
    if (channel >= MOTOR_AXIS_CAPACITY || count == NULL || direction == NULL || !contexts[channel]->position_valid)
        return false;
    /* RV32 cannot atomically load int64. Writer is the local FOC ISR;
     * mask local interrupts, preserving nesting, for a coherent snapshot.
     * Never expose this cached Core1 object directly to Core0. */
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    *count = contexts[channel]->position_count;
    *direction = contexts[channel]->theta_direction;
    enable_global_irq(irq_state);
    return true;
#else
    (void)channel; (void)count; (void)direction;
    return false;
#endif
}

/* Both ISR and foreground alignment read these callbacks. Always snapshot
 * the RV32 two-word count through the interrupt-safe accessor. */
#if SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN
static hpm_mcl_stat_t sei_dma_chain_absolute_theta(uint32_t channel, float *theta)
{
    int64_t count;
    float direction;
    if (!motor_sei_dma_chain_get_position_count(channel, &count, &direction)) return mcl_fail;
    *theta = (float)((double)count * direction * MOTOR_RADIANS_PER_TURN /
                     SEI_SINGLE_TURN_RESOLUTION) - sei_position_zero_for_channel(channel);
    return mcl_success;
}
#endif
hpm_mcl_stat_t motor_sei_get_abs_theta_motor0(float *theta)
{
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    return sei_dma_chain_absolute_theta(0U, theta);
#else
    uint32_t abs_pos;
    uint8_t alm;
#if (SEI_READ_MODE == SEI_READ_MODE_UART_DMA)
    sei_dma_cancel(&sei_ctx_motor0);
#endif
    if (sei_read_abs_uart(&sei_ctx_motor0, &abs_pos, &alm) == mcl_success) {
        g_sei_last_abs_motor0 = abs_pos;
        float abs_theta = (float)abs_pos *
            (sei_ctx_motor0.theta_direction * 2.0f * MCL_PI / (float)SEI_SINGLE_TURN_RESOLUTION);
        sei_ctx_motor0.last_raw_abs_theta = abs_theta;
        sei_ctx_motor0.prev_theta = abs_theta - abs_position_theta_motor0;
        /* This callback is used by the alignment code in the main thread.
         * It replaces the raw-angle sample used by the ISR interpolation path,
         * so it must rebase the complete interpolation state.  Resetting only
         * ticks_since_read leaves read_div at an arbitrary phase: the very next
         * ISR sample can then divide a real rotor delta by one PWM tick and
         * create a false multi-krad/s speed impulse. */
        sei_ctx_motor0.est_speed = 0.0f;
        sei_ctx_motor0.ticks_since_read = 0U;
        sei_ctx_motor0.read_div = 1U;
        sei_ctx_motor0.abs_resynced = true;
        sei_ctx_motor0.theta_valid = true;
    }
    if (!sei_ctx_motor0.theta_valid) {
        return mcl_fail;
    }
    *theta = sei_ctx_motor0.prev_theta;
    return mcl_success;
#endif
}

hpm_mcl_stat_t motor_sei_get_theta_motor1(float *theta)
{
#if (SEI_READ_MODE != SEI_READ_MODE_DMA_CHAIN)
    if (g_sei_align_active[1] && g_sei_in_foc_isr[1]) {
        *theta = 0.0f;
        return mcl_success;
    }
#endif
    hpm_mcl_stat_t st = sei_foc_get_theta(&sei_ctx_motor1, &g_sei_last_abs_motor1, 1);
    if (st != mcl_success) {
        return st;
    }
    *theta = sei_ctx_motor1.prev_theta;
    return mcl_success;
}

hpm_mcl_stat_t motor_sei_get_abs_theta_motor1(float *theta)
{
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    return sei_dma_chain_absolute_theta(1U, theta);
#else
    uint32_t abs_pos;
    uint8_t alm;
#if (SEI_READ_MODE == SEI_READ_MODE_UART_DMA)
    sei_dma_cancel(&sei_ctx_motor1);
#endif
    hpm_mcl_stat_t ret = sei_read_abs_uart(&sei_ctx_motor1, &abs_pos, &alm);
    if (ret != mcl_success) {
        return ret;
    }
    g_sei_last_abs_motor1 = abs_pos;
    sei_ctx_motor1.last_raw_abs_theta = (float)abs_pos *
        (sei_ctx_motor1.theta_direction * 2.0f * MCL_PI / (float)SEI_SINGLE_TURN_RESOLUTION);
    sei_ctx_motor1.prev_theta = sei_ctx_motor1.last_raw_abs_theta - abs_position_theta_motor1;
    sei_ctx_motor1.est_speed = 0.0f;
    sei_ctx_motor1.ticks_since_read = 0U;
    sei_ctx_motor1.abs_resynced = true;
    sei_ctx_motor1.theta_valid = true;
    *theta = sei_ctx_motor1.prev_theta;
    return mcl_success;
#endif
}

hpm_mcl_stat_t motor_sei_get_theta_motor2(float *theta)
{
#if (SEI_READ_MODE != SEI_READ_MODE_DMA_CHAIN)
    if (g_sei_align_active[2] && g_sei_in_foc_isr[2]) {
        *theta = 0.0f;
        return mcl_success;
    }
#endif
    hpm_mcl_stat_t st = sei_foc_get_theta(&sei_ctx_motor2, &g_sei_last_abs_motor2, 2);
    if (st != mcl_success) {
        return st;
    }
    *theta = sei_ctx_motor2.prev_theta;
    return mcl_success;
}

hpm_mcl_stat_t motor_sei_get_abs_theta_motor2(float *theta)
{
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    return sei_dma_chain_absolute_theta(2U, theta);
#else
    uint32_t abs_pos;
    uint8_t alm;
#if (SEI_READ_MODE == SEI_READ_MODE_UART_DMA)
    sei_dma_cancel(&sei_ctx_motor2);
#endif
    hpm_mcl_stat_t ret = sei_read_abs_uart(&sei_ctx_motor2, &abs_pos, &alm);
    if (ret != mcl_success) {
        return ret;
    }
    g_sei_last_abs_motor2 = abs_pos;
    sei_ctx_motor2.last_raw_abs_theta = (float)abs_pos *
        (sei_ctx_motor2.theta_direction * 2.0f * MCL_PI / (float)SEI_SINGLE_TURN_RESOLUTION);
    sei_ctx_motor2.prev_theta = sei_ctx_motor2.last_raw_abs_theta - abs_position_theta_motor2;
    sei_ctx_motor2.est_speed = 0.0f;
    sei_ctx_motor2.ticks_since_read = 0U;
    sei_ctx_motor2.abs_resynced = true;
    sei_ctx_motor2.theta_valid = true;
    *theta = sei_ctx_motor2.prev_theta;
    return mcl_success;
#endif
}

hpm_mcl_stat_t motor_sei_get_theta_motor3(float *theta)
{
#if (SEI_READ_MODE != SEI_READ_MODE_DMA_CHAIN)
    if (g_sei_align_active[3] && g_sei_in_foc_isr[3]) {
        *theta = 0.0f;
        return mcl_success;
    }
#endif
    hpm_mcl_stat_t st = sei_foc_get_theta(&sei_ctx_motor3, &g_sei_last_abs_motor3, 3);
    if (st != mcl_success) {
        return st;
    }
    *theta = sei_ctx_motor3.prev_theta;
    return mcl_success;
}

hpm_mcl_stat_t motor_sei_get_abs_theta_motor3(float *theta)
{
#if (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    return sei_dma_chain_absolute_theta(3U, theta);
#else
    uint32_t abs_pos;
    uint8_t alm;
#if (SEI_READ_MODE == SEI_READ_MODE_UART_DMA)
    sei_dma_cancel(&sei_ctx_motor3);
#endif
    hpm_mcl_stat_t ret = sei_read_abs_uart(&sei_ctx_motor3, &abs_pos, &alm);
    if (ret != mcl_success) {
        return ret;
    }
    g_sei_last_abs_motor3 = abs_pos;
    sei_ctx_motor3.last_raw_abs_theta = (float)abs_pos *
        (sei_ctx_motor3.theta_direction * 2.0f * MCL_PI / (float)SEI_SINGLE_TURN_RESOLUTION);
    sei_ctx_motor3.prev_theta = sei_ctx_motor3.last_raw_abs_theta - abs_position_theta_motor3;
    sei_ctx_motor3.est_speed = 0.0f;
    sei_ctx_motor3.ticks_since_read = 0U;
    sei_ctx_motor3.abs_resynced = true;
    sei_ctx_motor3.theta_valid = true;
    *theta = sei_ctx_motor3.prev_theta;
    return mcl_success;
#endif
}

/* ============================================================================
 * Diagnostic readout (raw abs_pos / CF / ALM / CRC / raw bytes exposed)
 * ========================================================================== */

static hpm_mcl_stat_t sei_read_abs_full_uart(sei_ctx_t *ctx, sei_encoder_readout_t *out)
{
    sei_encoder_readout_t zero = {0};
    *out = zero;

    uint8_t rx_buf[8];
    uint8_t rx_len = sei_transceive_raw(ctx, SEI_CMD_READ_ABS, rx_buf, sizeof(rx_buf));

    out->rx_len = rx_len;
    for (int i = 0; i < rx_len && i < 8; i++) {
        out->raw[i] = rx_buf[i];
    }

    int idx = (ctx == &sei_ctx_motor1) ? 1 :
              (ctx == &sei_ctx_motor2) ? 2 :
              (ctx == &sei_ctx_motor3) ? 3 : 0;
    sei_diag_t *d = &sei_diag[idx];
    d->cmd_cnt++;
    d->rx_len = rx_len;
    d->cf = (rx_len >= 1) ? rx_buf[0] : 0;
    for (int i = 0; i < rx_len && i < 8; i++) {
        d->raw[i] = rx_buf[i];
    }

    if (rx_len < 5) {
        d->no_reply_cnt++;
        out->stat = mcl_fail;
        return mcl_fail;
    }

    uint32_t abs_pos;
    uint8_t alm;
    uint8_t crc_mask;
    int8_t frame_off;
    hpm_mcl_stat_t ret = sei_parse_abs(rx_buf, rx_len, &abs_pos, &alm, &crc_mask, &frame_off);

    out->abs_pos  = abs_pos;
    out->alm      = alm;
    out->cf       = (frame_off >= 0) ? rx_buf[frame_off] : (rx_len >= 1 ? rx_buf[0] : 0);
    out->crc_mask = crc_mask;
    out->crc_recv = (frame_off >= 0) ? rx_buf[frame_off + 5] :
                    (rx_len >= 6)     ? rx_buf[5] : 0x00;
    out->crc_calc = (frame_off >= 0) ? sei_crc8_poly(&rx_buf[frame_off], 5, SEI_CRC_POLY) :
                    (rx_len >= 6)     ? sei_crc8_poly(rx_buf, 5, SEI_CRC_POLY) : 0x00;
    out->crc_ok   = (crc_mask != 0);
    out->stat     = ret;

    d->abs_pos  = abs_pos;
    d->alm      = alm;
    d->cf       = out->cf;
    d->crc_recv = out->crc_recv;
    d->crc_calc = out->crc_calc;
    d->crc_ok   = out->crc_ok ? 1U : 0U;
    d->crc_mask = crc_mask;

    if (out->crc_ok) {
        d->ok_cnt++;
    } else if ((frame_off >= 0) && (rx_len == (uint8_t)(frame_off + 5))) {
        d->ok_cnt++;
    } else {
        d->crc_fail_cnt++;
    }

    return ret;
}

hpm_mcl_stat_t motor_sei_get_readout_motor0(sei_encoder_readout_t *out)
{
    return sei_read_abs_full_uart(&sei_ctx_motor0, out);
}

hpm_mcl_stat_t motor_sei_get_readout_motor1(sei_encoder_readout_t *out)
{
    return sei_read_abs_full_uart(&sei_ctx_motor1, out);
}

hpm_mcl_stat_t motor_sei_get_readout_motor2(sei_encoder_readout_t *out)
{
    return sei_read_abs_full_uart(&sei_ctx_motor2, out);
}

hpm_mcl_stat_t motor_sei_get_readout_motor3(sei_encoder_readout_t *out)
{
    return sei_read_abs_full_uart(&sei_ctx_motor3, out);
}
#endif /* SH60 RS485 profile */
