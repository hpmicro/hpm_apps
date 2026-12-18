/*
 * Copyright (c) 2025 hpmicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef MOTOR_SEI_DRV_H
#define MOTOR_SEI_DRV_H

#include "board.h"
#include "hpm_gpio_drv.h"
#include <stdbool.h>
#include "motor_control_config.h"
#include "hpm_mcl_loop.h"
/**
 * @brief Encoder plausibility policy in native single-turn COUNTS (not radians).
 * delta bound = rated speed * elapsed time + this margin.
 * 128 is the inherited reply/FOC phase-jitter allowance, not a power-of-two
 * requirement. Its original measured derivation is not recorded. Retain it
 * for this encoder; requalify for resolution, speed and transport changes.
 * 127 tightens the gate by one count; 256 doubles ONLY this allowance.
 *        ;编码器位移上限为额定速度乘时间再加计数裕量。128 是历史时序容差而非对齐要求，原始测量推导未记录；换分辨率、速度或通信时序时需重验证。
 */
#define SEI_POSITION_JITTER_MARGIN_COUNTS 128U
#define SEI_CHAIN_DELTA_WINDOW_MS 1U
#define SEI_CHAIN_DELTA_WINDOW_TICKS (MOTOR_CONTROL_FREQUENCY_HZ * SEI_CHAIN_DELTA_WINDOW_MS / MOTOR_MS_PER_SECOND)
/* Shared deadline for FOC stale-trip and bounded encoder re-acquisition. ;FOC 过期保护与编码器有界恢复共用期限。 */
#define SEI_DMA_CHAIN_STALE_TIMEOUT_MS 10U
#define SEI_DMA_CHAIN_STALE_TICKS (MOTOR_CONTROL_FREQUENCY_HZ * SEI_DMA_CHAIN_STALE_TIMEOUT_MS / MOTOR_MS_PER_SECOND)
/* ============================================================================
 * SEI (Ruiying 锐鹰) Encoder Configuration
 * Based on 锐鹰通信协议说明 (TAMA-STD) 230731
 * ========================================================================== */

#define SEI_BAUDRATE                (2500000UL)
#define SEI_BIT_TIME_US             0.4f
#define SEI_HALF_BIT_TIME_US        0.2f
#define SEI_CRC_POLY                (0x01U)   /* P(x)=X^8+1 per 锐鹰TAMA-STD 230731 */
#define SEI_CMD_READ_ABS            (0x02U)   /* ID0: 请求ABS信息 */
#define SEI_SINGLE_TURN_RESOLUTION  (131072UL) /* 17-bit single-turn ;17 位单圈分辨率。 */
#define SEI_MULTI_TURN_RESOLUTION   (4096UL)   /* 12-bit multi-turn ;12 位多圈分辨率。 */
/**
 * @brief Motor pole pairs. NOTE: the MCL encoder process itself multiplies get_theta()
 * by pole_num (hpm_mcl_encoder.c), so get_theta() must return the MECHANICAL
 * angle (0..2pi per mechanical rev) — do NOT pre-multiply by pole pairs here
 * (that would double the electrical angle and break commutation). SEI_POLE_PAIRS
 * is kept for reference and must equal motor0.cfg.mcl.physical.motor.pole_num.
 *        ;回调返回机械角度，MCL 根据极对数换算电角度；禁止预先再乘极对数，否则换相角错误，参考极对数应与电机配置一致。
 */
#define SEI_POLE_PAIRS              (5U)
/**
 * @brief Encoder mechanical-angle direction for FOC commutation.  Hardware evidence
 * shows +1 is the physical angle direction for the present W/V/U harness.
 * The speed-command polarity is handled separately in bldc_foc.h so it cannot
 * corrupt the commutation angle.  It may be overridden at CMake configure time
 * with -DSEI_THETA_DIRECTION=<1|-1> for a different harness.
 *        ;编码器机械角极性与速度命令极性分别配置；当前线束验证为正方向，更换安装方向可通过工程宏覆盖。
 */
#ifndef SEI_THETA_DIRECTION
#define SEI_THETA_DIRECTION         (1.0f)
#endif
/**
 * @brief Each RS485 motor may have an independently reversed encoder installation.
 * Defaults deliberately inherit the proven motor0 direction.
 *        ;各轴编码器可独立反向安装，默认继承已验证的公共方向。
 */
#ifndef SEI_THETA_DIRECTION_MOTOR0
#define SEI_THETA_DIRECTION_MOTOR0  SEI_THETA_DIRECTION
#endif
#ifndef SEI_THETA_DIRECTION_MOTOR1
#define SEI_THETA_DIRECTION_MOTOR1  SEI_THETA_DIRECTION
#endif
#ifndef SEI_THETA_DIRECTION_MOTOR2
#define SEI_THETA_DIRECTION_MOTOR2  SEI_THETA_DIRECTION
#endif
#ifndef SEI_THETA_DIRECTION_MOTOR3
#define SEI_THETA_DIRECTION_MOTOR3  SEI_THETA_DIRECTION
#endif
#define SEI_RESPONSE_DELAY_US       5          /* ID0 是单字节请求；回复首字节在数微秒后到达。
                                                  * 不要在 16kHz FOC ISR 内空等 50us。 */
/**
 * @brief The original, verified blocking transaction waited 50 us after the ID0
 * request.  DMA-chain bring-up shortened SEI_RESPONSE_DELAY_US to 5 us, but
 * applying that change to the blocking 2 kHz path changes its bus timing and
 * can make its returned angle/speed invalid.  Keep the legacy delay separate
 * so transport experiments cannot silently change the released path.
 *        ;阻塞事务保持原有请求后 50 微秒等待；与 DMA 链的较短响应等待独立，避免改变传输实验参数时影响既有路径。
 */
#ifndef SEI_BLOCKING_RESPONSE_DELAY_US
#define SEI_BLOCKING_RESPONSE_DELAY_US (50U)
#endif
#ifndef SEI_DMA_DE_TURNAROUND_POLL
/**
 * @brief 0: TX-line-idle IRQ lowers DE (original asynchronous DMA method).
 * 1: lower DE after the fixed one-byte turnaround time.
 * 2: poll TX-line-idle for a bounded few microseconds, then lower DE.
 *        ;DE 换向方式：0 使用 TX 空闲中断，1 使用固定单字节等待，2 有界轮询 TX 空闲后拉低。
 */
#define SEI_DMA_DE_TURNAROUND_POLL  (2U)
#endif
#define SEI_RX_TIMEOUT_US           1000

/**
 * @brief RS485 read transport selection.
 * BLOCKING keeps the proven commissioning path: the selected FOC slot waits
 * for the UART response. UART_DMA starts the transaction from the FOC slot,
 * switches DE from the UART TX-idle IRQ, and lets XDMA receive the frame.
 * The following FOC ticks consume only an already-completed DMA snapshot.
 *        ;编码器传输方式：阻塞模式在指定 FOC 时隙等待回复；UART DMA 模式启动事务并在发送空闲时换向，后续控制周期消费已完成的快照。
 */
#define SEI_READ_MODE_BLOCKING       (0U)
#define SEI_READ_MODE_UART_DMA       (1U)
/**
 * @brief Timer-triggered TX/DE DMA plus UART RX linked-DMA ping-pong buffers.  This
 * is the production read transport for this project.
 *        ;生产方案采用定时器触发 TX/DE DMA 与 UART RX 链式双缓冲。
 */
#define SEI_READ_MODE_DMA_CHAIN      (2U)
#ifndef SEI_READ_MODE
#define SEI_READ_MODE                SEI_READ_MODE_DMA_CHAIN
#endif


#if defined(__cplusplus)
extern "C" {
#endif

/**
 * @brief First-sample startup gate state; values are stable for diagnostic tools.
 *        ;首帧启动检查状态，数值保持与现有诊断工具兼容。
 */
typedef enum {
    SEI_CHAIN_STARTUP_NOT_REQUESTED = 0U, /**< Not requested. ;尚未请求检查。 */
    SEI_CHAIN_STARTUP_WAITING = 1U,       /**< Waiting for validated frames. ;等待有效首帧。 */
    SEI_CHAIN_STARTUP_PASSED = 2U,        /**< All requested channels passed. ;所需通道全部通过。 */
    SEI_CHAIN_STARTUP_TIMEOUT = 3U,       /**< Deadline expired. ;等待超时。 */
    SEI_CHAIN_STARTUP_ERROR = 4U          /**< Invalid request, stopped chain or shared DMA error. ;请求无效、链未启动或公共 DMA 错误。 */
} sei_chain_startup_status_t;

/**
 * @brief Diagnostic readout
 * Exposes the raw fields of a SEI ID0 (ABS) response so the encoder can be
 * verified independently of the FOC loop (CRC, ALM, raw count, etc.).
 *        ;诊断读取接口；独立核对 ID0 返回的 CRC、报警和原始位置，不依赖 FOC 闭环。
 */
typedef struct {
    uint32_t abs_pos;     /* 17-bit single-turn absolute count (0 .. 131071) ;17 位单圈原始绝对计数，范围 0～131071。 */
    uint8_t  alm;         /* SF status / ALM byte returned by the encoder ;编码器返回的 SF 状态及报警字节。 */
    uint8_t  crc_recv;    /* CRC byte received from the encoder (rx_buf[5]) ;编码器返回的 CRC 字节，位于接收帧第 5 字节。 */
    uint8_t  crc_calc;    /* CRC computed locally over CF+SF+ABS (rx_buf[0..4]) ;根据 CF、SF 和三字节位置计算的 CRC。 */
    bool     crc_ok;      /* true if any known CRC variant matched ;匹配任一支持的 CRC 变体时为 true。 */
    uint8_t  cf;          /* CF echo byte (should be 0x02) ;CF 命令回显，正常为 0x02。 */
    uint8_t  rx_len;      /* number of bytes actually received (5 or 6) ;实际接收字节数。 */
    uint8_t  raw[8];      /* raw received bytes (for debugging) ;用于诊断的原始接收字节。 */
    uint8_t  crc_mask;    /* which CRC variant matched (see sei_parse_abs) ;CRC 变体匹配掩码，参见帧解析函数。 */
    hpm_mcl_stat_t stat;  /* mcl_success if read completed & parseable ;读取完成且帧可解析时返回 mcl_success。 */
} sei_encoder_readout_t;

/**
 * @brief Read encoder channel 0 diagnostics without starting motion.
 *        ;读取编码器物理通道 0 的诊断数据，不启动运动。
 * @param [out] out Diagnostic output, must be non-null. ;诊断输出，必须为非空指针。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_get_readout_motor0(sei_encoder_readout_t *out);
/**
 * @brief Read encoder channel 1 diagnostics without starting motion.
 *        ;读取编码器物理通道 1 的诊断数据，不启动运动。
 * @param [out] out Diagnostic output, must be non-null. ;诊断输出，必须为非空指针。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_get_readout_motor1(sei_encoder_readout_t *out);
/**
 * @brief Read encoder channel 2 diagnostics without starting motion.
 *        ;读取编码器物理通道 2 的诊断数据，不启动运动。
 * @param [out] out Diagnostic output, must be non-null. ;诊断输出，必须为非空指针。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_get_readout_motor2(sei_encoder_readout_t *out);
/**
 * @brief Read encoder channel 3 diagnostics without starting motion.
 *        ;读取编码器物理通道 3 的诊断数据，不启动运动。
 * @param [out] out Diagnostic output, must be non-null. ;诊断输出，必须为非空指针。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_get_readout_motor3(sei_encoder_readout_t *out);

/* Last accepted absolute position per RS485 channel; diagnostics only. ;各物理 RS485 通道最后接受的绝对位置，仅用于诊断。 */
extern volatile uint32_t g_sei_last_abs_motor0;
extern volatile uint32_t g_sei_last_abs_motor1;
extern volatile uint32_t g_sei_last_abs_motor2;
extern volatile uint32_t g_sei_last_abs_motor3;
/* Stable diagnostic array indices; preserve order for existing readers. ;稳定的诊断数组索引，保持顺序以兼容已有读取工具。 */
enum {
    SEI_STAT_QUERIES, SEI_STAT_REJECTED, SEI_STAT_TIMEOUTS,
    SEI_STAT_ACCEPTED, SEI_STAT_COUNT
};
enum {
    SEI_DMA_STAT_QUERIES, SEI_DMA_STAT_COMPLETED, SEI_DMA_STAT_ACCEPTED,
    SEI_DMA_STAT_SETUP_FAILURES, SEI_DMA_STAT_TIMEOUTS,
    SEI_DMA_STAT_DE_TURNAROUNDS, SEI_DMA_STAT_COUNT
};
extern volatile uint32_t g_sei_stats[SEI_STAT_COUNT];
/**
 * @brief DMA transport evidence, indexed [motor][counter].  Stored in non-cacheable
 * RAM so J-Link reads are coherent while the FOC ISR is active:
 * [0]=queries started, [1]=DMA frame transfers completed,
 * [2]=valid frames accepted, [3]=DMA setup failures,
 * [4]=DMA timeouts, [5]=TX-idle DE turnarounds.
 *        ;按物理通道和统计项索引的非缓存 DMA 计数，依次统计请求、完成、接受、配置失败、超时和 DE 换向，便于中断运行时一致读取。
 */
extern volatile uint32_t g_sei_dma_stats[MOTOR_AXIS_CAPACITY][SEI_DMA_STAT_COUNT];
extern volatile uint32_t g_sei_dma_remaining[MOTOR_AXIS_CAPACITY];
/**
 * @brief DMA-chain bring-up evidence.  This is intentionally separate from frame
 * counters so a stopped chain can be diagnosed with J-Link without UART
 * prints: bits 0..3/4..7/8..11 = RX desc0/desc1/channel for M0..M3;
 * bits 12..15 = UART init completed for M0..M3;
 * bits 16..19 = DE-high/DE-low pulse channels; bits 20..23 = TX pulse
 * channels; bit 24 = timer parameters valid; bits 25..27 = GPTMR channels
 * configured; bit 30 = all chains started.  error is zero on success.
 *        ;DMA 链启动证据；位 0～3、4～7、8～11 分别表示两组 RX 描述符和接收通道，12～15 为 UART，16～23 为 DE/TX，24～27 为定时器阶段，30 为启动完成。
 */
extern volatile uint32_t g_sei_dma_chain_state;
extern volatile uint32_t g_sei_dma_chain_error;
/* Freeze first-error evidence before the ADC ISR clears active masks. ;在公共控制中断清除活动掩码前冻结首错误证据。 */
void motor_sei_dma_diag_freeze(uint32_t channel_mask);
extern volatile uint32_t g_sei_dma_chain_init_called;
extern volatile uint32_t g_sei_dma_chain_uart_status[MOTOR_AXIS_CAPACITY];
/**
 * @brief Axes which have passed the first-frame startup gate in the current DMA
 * chain session.  This is an observable commissioning latch, not a request
 * counter: a bit is set only after CRC and physical-delta validation.
 *        ;通过 CRC 和物理位移检查的首帧通道锁存位，不是请求计数，也不直接使能电机。
 */
extern volatile uint32_t g_sei_dma_chain_first_valid_mask;
/**
 * @brief 0=not requested, 1=waiting, 2=passed, 3=timeout, 4=DMA setup/runtime
 * error.  Kept in non-cacheable RAM for post-startup J-Link evidence.
 *        ;首帧检查状态，具体值见 sei_chain_startup_status_t；保留 uint32 存储以兼容诊断读取。
 */
extern volatile uint32_t g_sei_dma_chain_startup_status;
/**
 * @brief Public API (per-motor, matches motor_sei_drv.c implementation)
 *        ;按轴公开接口，与驱动实现对应。
 */

/**
 * @brief Per-axis RS485/SEI encoder bring-up.  Call once per enabled axis before
 * motor_sei_dma_chain_start(); four entries are identical except the UART
 * channel.  Returns hpm_mcl_stat_t; must be called from main context with PWM
 * off.
 *        ;每个启用轴在启动 DMA 链前初始化一次；从主线程且 PWM 关闭时调用，成功返回 mcl_success。
 */
hpm_mcl_stat_t motor_sei_init_motor0(void);
/* Actual per-encoder transaction rate selected by this driver's build. ;当前构建选择的单编码器实际事务频率。 */
uint32_t motor_sei_get_read_frequency_hz(void);
/**
 * @brief Initialise physical encoder channel 1 with PWM inactive.
 *        ;在 PWM 关闭时初始化编码器物理通道 1。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_init_motor1(void);
/**
 * @brief Initialise physical encoder channel 2 with PWM inactive.
 *        ;在 PWM 关闭时初始化编码器物理通道 2。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_init_motor2(void);
/**
 * @brief Initialise physical encoder channel 3 with PWM inactive.
 *        ;在 PWM 关闭时初始化编码器物理通道 3。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_init_motor3(void);

/**
 * @brief Per-axis MCL get_theta callback: fills *theta with the mechanical angle
 * (0..2pi, raw, before zero-subtraction) for the latest valid RS485 frame.
 * Returns mcl_success on a fresh frame, error on timeout/CRC fault.
 *        ;MCL 取角回调返回最新有效帧的原始机械角，尚未减零偏；读取失败时返回错误。
 */
hpm_mcl_stat_t motor_sei_get_theta_motor0(float *theta);
/**
 * @brief Get encoder channel 1 raw mechanical angle in radians.
 *        ;获取编码器物理通道 1 的原始机械角，单位 rad。
 * @param [out] theta Mechanical angle in radians. ;机械角，单位 rad。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_get_theta_motor1(float *theta);
/**
 * @brief Get encoder channel 2 raw mechanical angle in radians.
 *        ;获取编码器物理通道 2 的原始机械角，单位 rad。
 * @param [out] theta Mechanical angle in radians. ;机械角，单位 rad。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_get_theta_motor2(float *theta);
/**
 * @brief Get encoder channel 3 raw mechanical angle in radians.
 *        ;获取编码器物理通道 3 的原始机械角，单位 rad。
 * @param [out] theta Mechanical angle in radians. ;机械角，单位 rad。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_get_theta_motor3(float *theta);

/**
 * @brief Alignment vs FOC-ISR RS485 bus arbitration
 * When a motor is being angle-aligned on the main thread, the FOC ISR for that
 * motor must NOT transceive the shared half-duplex RS485 bus (the two contexts
 * corrupt each other's frames -> UART FIFO overflow -> alignment hangs). The
 * FOC ISR sets g_sei_in_foc_isr[m] while it is inside encoder_process(); the
 * alignment routine sets g_sei_align_active[m] around its call. The get_theta
 * callback for motor m returns a harmless placeholder when BOTH are set (the
 * SDK forces theta=0 during alignment, overriding the placeholder, and the
 * encoder status stays "run" instead of freezing on a get_theta failure).
 *        ;主线程对齐和 FOC 中断共用半双工 RS485 总线，必须避免同时收发；对齐期间中断回调提供 SDK 强制角所需的占位值。
 */
extern volatile bool g_sei_align_active[MOTOR_AXIS_CAPACITY];
extern volatile uint32_t g_sei_dma_channel_error[MOTOR_AXIS_CAPACITY];
extern volatile bool g_sei_in_foc_isr[MOTOR_AXIS_CAPACITY];
#if BLDC_FOC_RS485_OFFLINE_TEST
extern volatile uint32_t g_sei_align_capture_raw[MOTOR_AXIS_CAPACITY];
extern volatile uint32_t g_sei_align_capture_frames[MOTOR_AXIS_CAPACITY];
extern volatile uint32_t g_sei_align_capture_cycle[MOTOR_AXIS_CAPACITY];
#endif

/**
 * @brief Start one shared 16 kHz FOC cycle.  In four-axis operation this lets the
 * encoder callbacks put their synchronous UART transactions in different
 * slots, so the worst-case ISR read time remains one RS485 transaction.
 *        ;开始一个公共 FOC 周期，按配置为各轴安排同步事务时隙。
 */
void motor_sei_foc_begin_cycle(void);

/**
 * @brief Receive-only commissioning helper.  Invoke this once from the real 16 kHz
 * trigger ISR after all four motor_sei_init_motorN() calls completed.  It
 * starts/consumes all four independent UART RX DMA transactions, but does not
 * touch an MCL encoder or motor-control loop.
 *        ;从实际控制中断消费已初始化通道的接收 DMA，不直接执行编码器控制环或改变电机运动。
 */
void motor_sei_dma_bench_service(void);
/**
 * @brief Return stale physical encoder-channel bits for a bounded age.
 *        ;返回超过指定时效的编码器物理通道掩码。
 * @param [in] max_age_ticks Maximum age in control-loop ticks. ;允许的最大年龄，单位控制环周期。
 * @return Diagnostic value for the requested input. ;对应输入的诊断结果。
 */
uint32_t motor_sei_dma_chain_stale_mask(uint32_t max_age_ticks);
/* Physical UART channel; age in 16 kHz FOC ticks. Diagnostics only. ;参数为物理 UART 通道，年龄单位为 FOC 周期，仅用于诊断。 */
void motor_sei_start_diag(uint32_t channel, uint32_t *rx, uint32_t *ok,
                          uint32_t *reject, uint32_t *age);
/**
 * @brief Must be called after the selected motor_sei_init_motorN() calls.  It starts
 * only UARTs that were initialized, which supports single-axis commissioning.
 *        ;初始化所需通道后调用，仅启动已初始化 UART，支持单轴调试。
 */
void motor_sei_dma_chain_start(void);
/* Commissioning only, PWM OFF and before starting encoder DMA. ;仅供调试，在 PWM 关闭且编码器 DMA 尚未启动时调用。 */
void motor_sei_static_cpu_probe(void);
/**
 * @brief Startup gate for the timer/DMA chain.  This is intentionally usable from
 * main context while all PWM bridges are software-forced inactive: it waits
 * until every requested physical channel has published at least one CRC/delta-validated
 * ping-pong frame.
 *        ;主线程的首帧启动检查，仅在所有桥臂强制关闭时调用；等待所有请求物理通道至少接受一个通过 CRC 和位移检查的帧。
  * @param [in] required_channel_mask Required physical UART channel mask. ;所需物理 UART 通道掩码。
 * @param [in] timeout_us Foreground polling budget in microseconds. ;前台轮询预算，单位微秒。
 * @return true after every required channel has a validated frame. ;所需通道全部取得有效首帧时返回 true。
 * @note Call from the foreground with every bridge forced inactive. The shared
 *       DMA consumer and snapshot are protected from FOC IRQ preemption; delays
 *       occur after restoring the caller's interrupt state.
 *       仅在所有桥臂强制关闭时从前台调用；消费和快照避免中断抢占，延时前恢复调用者的中断状态。
 */
bool motor_sei_dma_chain_wait_first_samples(uint32_t required_channel_mask,
                                            uint32_t timeout_us);

/**
 * @brief Per-axis absolute mechanical angle (after zero offset), for the CSP/CSV
 * position-feedback path.  Returns mcl_success when the DMA chain has a fresh
 * validated frame for this axis; otherwise leaves *theta untouched and reports
 * staleness via g_sei_dma_chain_stale_mask().
 *        ;位置反馈路径返回减去零偏后的绝对机械角；DMA 链需有新鲜有效帧，失败时保留输出参数不变。
 */
hpm_mcl_stat_t motor_sei_get_abs_theta_motor0(float *theta);
/**
 * @brief ISR-side validated chain position, before float conversion/zero subtraction.
 * channel is physical RS485 channel; direction is the raw angle polarity.
 * No UART transaction, no DMA/encoder state mutation.
 *        ;中断侧验证后的整数位置，尚未转换浮点或扣零；参数为物理通道及原始角极性，不发起 UART 事务，也不修改 DMA 状态。
 */
bool motor_sei_dma_chain_get_position_count(uint32_t channel, int64_t *count, float *direction);
/**
 * @brief Get channel 1 absolute mechanical position after zero subtraction.
 *        ;获取通道 1 扣除零偏后的绝对机械位置。
 * @param [out] theta Mechanical angle in radians. ;机械角，单位 rad。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_get_abs_theta_motor1(float *theta);
/**
 * @brief Get channel 2 absolute mechanical position after zero subtraction.
 *        ;获取通道 2 扣除零偏后的绝对机械位置。
 * @param [out] theta Mechanical angle in radians. ;机械角，单位 rad。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_get_abs_theta_motor2(float *theta);
/**
 * @brief Get channel 3 absolute mechanical position after zero subtraction.
 *        ;获取通道 3 扣除零偏后的绝对机械位置。
 * @param [out] theta Mechanical angle in radians. ;机械角，单位 rad。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_get_abs_theta_motor3(float *theta);

/**
 * @brief Speed output for MCL encoder_method_user (process_by_user callback).
 * Returns the SEI-estimated mechanical speed (rad/s), averaged over the configured
 * read/speed-estimation window. Its delay depends on the selected rate;
 * this avoids the per-tick theta_delta spikes of
 * encoder_method_m on the decimated/interpolated SEI angle.
 *        ;MCL 用户编码器处理回调返回机械速度 rad/s；按配置读数和速度估计窗口更新，避免抽取角度导致的逐周期速度尖峰。
 */
hpm_mcl_stat_t motor_sei_process_speed_motor0(float theta, float *speed, float *theta_forecast);
/**
 * @brief Provide channel 1 speed and angle forecast to MCL.
 *        ;向 MCL 提供通道 1 的速度和角度预测。
 * @param [in] theta Mechanical angle in radians. ;机械角，单位 rad。
 * @param [out] speed Mechanical speed output in rad/s. ;机械速度输出，单位 rad/s。
 * @param [out] theta_forecast Forecast mechanical angle output in radians. ;预测机械角输出，单位 rad。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_process_speed_motor1(float theta, float *speed, float *theta_forecast);
/**
 * @brief Provide channel 2 speed and angle forecast to MCL.
 *        ;向 MCL 提供通道 2 的速度和角度预测。
 * @param [in] theta Mechanical angle in radians. ;机械角，单位 rad。
 * @param [out] speed Mechanical speed output in rad/s. ;机械速度输出，单位 rad/s。
 * @param [out] theta_forecast Forecast mechanical angle output in radians. ;预测机械角输出，单位 rad。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_process_speed_motor2(float theta, float *speed, float *theta_forecast);
/**
 * @brief Provide channel 3 speed and angle forecast to MCL.
 *        ;向 MCL 提供通道 3 的速度和角度预测。
 * @param [in] theta Mechanical angle in radians. ;机械角，单位 rad。
 * @param [out] speed Mechanical speed output in rad/s. ;机械速度输出，单位 rad/s。
 * @param [out] theta_forecast Forecast mechanical angle output in radians. ;预测机械角输出，单位 rad。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sei_process_speed_motor3(float theta, float *speed, float *theta_forecast);

#if defined(__cplusplus)
}
#endif

#endif /* MOTOR_SEI_DRV_H */
