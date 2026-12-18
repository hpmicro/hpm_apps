#ifndef MOTOR_CURRENT_CONFIG_H
#define MOTOR_CURRENT_CONFIG_H
#include "motor_profile_select.h"
#include "motor_control_config.h"
#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Current feedback is independent of the motor/encoder profile.
 * Change only MOTOR_CURRENT_FEEDBACK_SELECTED, then rebuild BOTH cores
 * (Core1 first). Build scripts may explicitly override this same selector.
 *        ;电流反馈与电机、编码器档位独立；修改统一选择项后先编 Core1 再编 Core0，构建工具可显式覆盖。
 */
#define MOTOR_CURRENT_FEEDBACK_ADC 0U
#define MOTOR_CURRENT_FEEDBACK_SDM 1U
#ifndef MOTOR_CURRENT_FEEDBACK_SELECTED
#define MOTOR_CURRENT_FEEDBACK_SELECTED MOTOR_CURRENT_FEEDBACK_ADC
#endif
#if (MOTOR_CURRENT_FEEDBACK_SELECTED != MOTOR_CURRENT_FEEDBACK_ADC) && \
    (MOTOR_CURRENT_FEEDBACK_SELECTED != MOTOR_CURRENT_FEEDBACK_SDM)
#error "MOTOR_CURRENT_FEEDBACK_SELECTED must be ADC or SDM"
#endif
#ifdef MOTOR_CURRENT_ADC_BOARD_VARIANT
#error "Obsolete MOTOR_CURRENT_ADC_BOARD_VARIANT: regenerate the project using MOTOR_CURRENT_FEEDBACK_SELECTED"
#endif
#define MOTOR0_CURRENT_FEEDBACK MOTOR_CURRENT_FEEDBACK_SELECTED
#define MOTOR1_CURRENT_FEEDBACK MOTOR_CURRENT_FEEDBACK_SELECTED
#define MOTOR2_CURRENT_FEEDBACK MOTOR_CURRENT_FEEDBACK_SELECTED
#define MOTOR3_CURRENT_FEEDBACK MOTOR_CURRENT_FEEDBACK_SELECTED
/**
 * @brief All four axes use the same current-feedback selection above.
 * As in V1.0, ADC boards use motor0 / ADC3 as the sole four-axis tick.
 * All-SDM defaults to PWM0 CMP21; optional SDM-ready IRQ mode is below.
 * Neither SDM mode needs a dummy current ADC clock.
 * Health ADC channels never select the control tick source.
 *        ;所有启用轴使用统一电流反馈；ADC 由 M0/ADC3 提供公共控制中断，SDM 默认使用 PWM0 CMP21 或可选的就绪中断，健康 ADC 不参与选择。
 */
#define MOTOR_CURRENT_ALL_SDM \
    ((MOTOR0_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM) && \
     (MOTOR1_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM) && \
     (MOTOR2_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM) && \
     (MOTOR3_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM))
/**
 * @brief SDM needs hardware protection armed before zero calibration/alignment,
 * regardless of encoder. Keep the released QEI+ADC startup policy.
 *        ;SDM 校零和对齐前必须建立硬件保护，与编码器类型无关；QEI+ADC 保持发布时的启动策略。
 */
#define MOTOR_PROTECTION_BEFORE_ALIGNMENT \
    ((BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) || MOTOR_CURRENT_ALL_SDM)
/**
 * @brief 0: original PWM control tick. 1: all eight SDM FIFOs ready -> FOC.
 * PWM compare remains a deadline guard in mode 1, not the normal FOC source.
 * ADC boards always retain the ADC completion interrupt.
 *        ;0 使用原 PWM 控制节拍，1 等待所需 SDM FIFO 就绪后计算 FOC；PWM 比较事件保留为超时保护，ADC 方案继续使用完成中断。
 */
#ifndef MOTOR_SDM_CONTROL_IRQ_ENABLE
#define MOTOR_SDM_CONTROL_IRQ_ENABLE 0
#endif
#if (MOTOR_SDM_CONTROL_IRQ_ENABLE != 0) && (MOTOR_SDM_CONTROL_IRQ_ENABLE != 1)
#error "MOTOR_SDM_CONTROL_IRQ_ENABLE must be 0 or 1"
#endif
#define MOTOR_CONTROL_TICK_USES_SDM (MOTOR_CURRENT_ALL_SDM && MOTOR_SDM_CONTROL_IRQ_ENABLE)
/* Also denotes current-ADC exclusion; keep existing ADC guards unchanged. ;同时标记排除电流 ADC，供既有 ADC 条件编译使用。 */
#define MOTOR_CONTROL_TICK_USES_PWM MOTOR_CURRENT_ALL_SDM
/* CA-IS1306M25G V1.07: CLKIN=5..20 MHz across AVDD=3..5.5 V.
 * User clock knob; OSR is independent and need not change with this value.
 * Default Sinc3/OSR128: recommend requested 8..16 MHz, default 10 MHz.
 * Only change SDM_CLOCK_HZ within a validated fixed-OSR range.
 * This is a latency/noise compromise, not a measured optimum for every board.
 * 通用连续采样：抽取输出频率 = fCLK / OSR（滤波器建立后），不必除以 3。
 * 本项目当前约束：每次 PWM SYNC 开启采集，跳过前两个输出、取第三个；
 * 因此采集预算约为 3*OSR/fCLK，必须小于本项目的 62.5 us 电流环周期。
 * 这个 3 来自当前驱动的丢弃数量，不是 SDM 通用采样率要求，也不是
 * Sinc3 每个输出都需要三倍 OSR；其他连续采样方案应另行评估建立时间。
 * At fixed OSR128, 5 MHz is NOT valid for THIS project's PWM-sync acquisition:
 * skipping two outputs plus one valid output takes 3*128/5MHz=76.8 us.
 * Minimum theoretical ACTUAL clock >6.144 MHz; use >=7 MHz for headroom.
 * Current project mode ONLY: fCLK/(3*OSR) > 16 kHz.
 * General settled continuous-output rate remains fCLK/OSR.
 * OSR64 permits 5MHz in the timing calculation, but a 16.667MHz/OSR64
 * bench saw missing samples; arbitrary combinations need target validation.
 * GPTMR uses integer ticks, so an arbitrary requested Hz is not exact.
 * Driver selects the nearest rated, timing-valid, duty-valid frequency;
 * g_sdm_mN_monitor.clock_hz reports ACTUAL Hz (100MHz root: 18->16.667MHz).
 * Four axes share these settings; RS485 read frequency is independent. */
/**
 * @brief Clock acceptance settings for the shipped CA-IS1306M25G setup.
 * Replace these together with the front-end datasheet when porting hardware.
 * Duty is high-time/period in permille (450 = 45%, 575 = 57.5%).
 * Duty bounds preserve the existing driver policy; their original measured
 * derivation is not recorded. Check the actual front-end datasheet when
 * porting; these are not universal SDM electrical limits.
 *        ;当前 CA-IS1306M25G 前端的时钟接受参数；占空比单位为千分比，450/575 表示 45%/57.5%。保留既有门限，移植时按实际器件资料验证，不视为所有 SDM 的通用电气限制。
 */
#define SDM_INPUT_CLOCK_MIN_HZ 5000000UL
#define SDM_INPUT_CLOCK_MAX_HZ 20000000UL
#define SDM_CLOCK_DUTY_SCALE 1000U
#define SDM_CLOCK_DUTY_MIN_PERMILLE 450U
#define SDM_CLOCK_DUTY_MAX_PERMILLE 575U
#define SDM_CLOCK_MIN_PERIOD_TICKS 2U /* at least one high and one low tick ;周期至少包含一个高电平和一个低电平计数。 */
#if (SDM_INPUT_CLOCK_MIN_HZ == 0U) || (SDM_INPUT_CLOCK_MIN_HZ > SDM_INPUT_CLOCK_MAX_HZ)
#error "Invalid SDM front-end input clock range"
#endif
#if (SDM_CLOCK_DUTY_MIN_PERMILLE == 0U) || (SDM_CLOCK_DUTY_MIN_PERMILLE > SDM_CLOCK_DUTY_MAX_PERMILLE) || (SDM_CLOCK_DUTY_MAX_PERMILLE >= SDM_CLOCK_DUTY_SCALE)
#error "Invalid SDM front-end duty range"
#endif
#define SDM_CLOCK_HZ 10000000UL
#define SDM_FILTER_ORDER 3U
#define SDM_OSR 128U
#define SDM_INITIAL_OUTPUTS_TO_SKIP 2U
#define SDM_OUTPUTS_PER_ACQUISITION (SDM_INITIAL_OUTPUTS_TO_SKIP + 1U)
#define SDM_ADC_EQUIVALENT_GAIN_DENOMINATOR (16384.0f)
/**
 * @brief Zero calibration: settle for 1000 polls, then allow up to 20000 polls.
 * Poll interval is 10 us; values are shared by all eight phase channels.
 *        ;校零前等待 1000 次轮询，再允许最多 20000 次轮询；间隔 10 微秒，所有启用相通道共用。
 */
#define SDM_ZERO_SETTLE_POLLS 1000U
#define SDM_ZERO_MAX_POLLS 20000U
#define SDM_ZERO_POLL_INTERVAL_US 10U
#define SDM_CHANNELS_PER_MODULE 4U
#define SDM_SAMPLE_ON_FALLING_EDGE 0U /* 1: commissioning setup/hold-margin probe. ;置 1 仅用于建立、保持时间裕量的调试验证。 */
#if (SDM_CLOCK_HZ < SDM_INPUT_CLOCK_MIN_HZ) || (SDM_CLOCK_HZ > SDM_INPUT_CLOCK_MAX_HZ)
#error "CA-IS1306M25G clock must be in 5..20 MHz across its full supply range"
#endif
#if SDM_FILTER_ORDER == 1U
#define SDM_NATIVE_FULL_SCALE SDM_OSR
#elif SDM_FILTER_ORDER == 2U
#define SDM_NATIVE_FULL_SCALE (SDM_OSR * SDM_OSR)
#elif SDM_FILTER_ORDER == 3U
#define SDM_NATIVE_FULL_SCALE (SDM_OSR * SDM_OSR * SDM_OSR)
#else
#error "SDM_FILTER_ORDER must be 1, 2 or 3"
#endif
#if (SDM_OSR < 1U) || (SDM_OSR > 256U)
#error "SDM_OSR must be in 1..256"
#endif
/* 本项目当前 PWM 同步、跳过两个初始输出的采集模式专用检查。
 * 不是 SDM 连续采样的通用限制；连续采样建立后的输出频率为 fCLK/OSR。
 * Current driver skips two initial outputs on each acquisition before taking
 * one valid output; reserve 3*OSR/fCLK within the fixed 16 kHz PWM period. */
#if (SDM_OUTPUTS_PER_ACQUISITION * SDM_OSR * MOTOR_CONTROL_FREQUENCY_HZ) >= SDM_CLOCK_HZ
#error "SDM three-output acquisition budget must be below the 62.5 us PWM period"
#endif
/**
 * @brief CIC DC gain OSR^order, output_offset=0. Rev A's phase-inline SDM and
 * low-side ADC have different analog input spans, not equal full scales.
 * The common hardware conversion is OSR^order/16384 (16 at Sinc3/OSR64,
 * 128 at Sinc3/OSR128); replacing 16384 with ADC midpoint 2048 is not valid.
 * This is not a per-board fitted gain.
 *        ;CIC 直流增益为 OSR 的阶数次幂，偏移为零；相内 SDM 与低侧 ADC 的输入量程不同，换算分母是 16384，不能用 ADC 中点 2048 代替。
 */
#define SDM_COUNTS_PER_ADC_COUNT ((float)SDM_NATIVE_FULL_SCALE / SDM_ADC_EQUIVALENT_GAIN_DENOMINATOR)
#define SDM_TRACE_DECIMATION 8U
/**
 * @brief Default 10 MHz / OSR128: general settled decimation rate = 78.125 kHz.
 * THIS project's PWM-sync/skip-two mode takes one valid result per 16 kHz
 * PWM cycle, with acquisition budget ~38.4 us (not a general SDM limit);
 * ideal CIC group delay 3*(128-1)/(2*10 MHz)=19.05 us.
 * Changing only the clock preserves DC gain, but changes delay and noise.
 *        ;默认 10 MHz/OSR128 的稳定输出率为 78.125 kHz；本工程每次 PWM 同步跳过两个初始结果，仅取一个有效样本，预算约 38.4 微秒，理想群延迟约 19.05 微秒。
 */
#define SDM_PWM_RECEIVE_ENABLE 1U
#define MOTOR_PWM_SYNC_ENABLE SDM_PWM_RECEIVE_ENABLE
#define SDM_PWM_READY_CYCLES 2U
#define SDM_PWM_READY_TIMEOUT_US 1000U
#if SDM_PWM_RECEIVE_ENABLE && !MOTOR_PWM_SYNC_ENABLE
#error "Common SDM trigger requires all four PWM counters synchronized"
#endif
#define SDM_PWM_SYNC_SOURCE 15U
#if SDM_PWM_SYNC_SOURCE > 15U
#error "SDM_PWM_SYNC_SOURCE must select an SDM_PWM_SOC0..15 input"
#endif
/**
 * @brief Common nominal hardware gain, not a fit to one particular board.
 * Zero offsets are measured afresh with all PWM off at initialization.
 *        ;通用标称硬件增益，非单板拟合值；每次初始化在 PWM 关闭时重新测量零偏。
 */
#define SDM_M0_COUNTS_PER_ADC_COUNT_U SDM_COUNTS_PER_ADC_COUNT
#define SDM_M0_COUNTS_PER_ADC_COUNT_V SDM_COUNTS_PER_ADC_COUNT
#define SDM_M1_COUNTS_PER_ADC_COUNT_U SDM_COUNTS_PER_ADC_COUNT
#define SDM_M1_COUNTS_PER_ADC_COUNT_V SDM_COUNTS_PER_ADC_COUNT
#define SDM_M2_COUNTS_PER_ADC_COUNT_U SDM_COUNTS_PER_ADC_COUNT
#define SDM_M2_COUNTS_PER_ADC_COUNT_V SDM_COUNTS_PER_ADC_COUNT
#define SDM_M3_COUNTS_PER_ADC_COUNT_U SDM_COUNTS_PER_ADC_COUNT
#define SDM_M3_COUNTS_PER_ADC_COUNT_V SDM_COUNTS_PER_ADC_COUNT
#define SDM_ZERO_SAMPLES 1024U
/**
 * @brief Preserve the original calibration limits as fractions of full scale.
 * Numerators were specified against a 2^24 reference: 100000/2^24
 * (0.596%) zero offset and 50000/2^24 (0.298%) peak-to-peak noise.
 * The +denominator-1 implements integer ceiling, not extra tolerance.
 * These are legacy acceptance thresholds; qualify them for another front-end.
 *        ;保留历史满量程比例门限：偏移 100000/2^24、峰峰噪声 50000/2^24，约 0.596%/0.298%；加分母减一用于向上取整，换前端时需重新验证。
 */
#define SDM_ZERO_LIMIT_REFERENCE_COUNTS (1ULL << 24U)
#define SDM_ZERO_OFFSET_LIMIT_REFERENCE_COUNTS 100000ULL
#define SDM_ZERO_SPAN_LIMIT_REFERENCE_COUNTS 50000ULL
#define SDM_ZERO_MAX_ABS_COUNT ((SDM_NATIVE_FULL_SCALE * SDM_ZERO_OFFSET_LIMIT_REFERENCE_COUNTS + SDM_ZERO_LIMIT_REFERENCE_COUNTS - 1ULL) / SDM_ZERO_LIMIT_REFERENCE_COUNTS)
#define SDM_ZERO_MAX_SPAN_COUNT ((SDM_NATIVE_FULL_SCALE * SDM_ZERO_SPAN_LIMIT_REFERENCE_COUNTS + SDM_ZERO_LIMIT_REFERENCE_COUNTS - 1ULL) / SDM_ZERO_LIMIT_REFERENCE_COUNTS)
#define SDM_STALE_TRIP_TICKS 8U

#if (MOTOR0_CURRENT_FEEDBACK != MOTOR_CURRENT_FEEDBACK_ADC) && \
    (MOTOR0_CURRENT_FEEDBACK != MOTOR_CURRENT_FEEDBACK_SDM)
#error "Invalid M0 current feedback selection"
#endif
#if (MOTOR1_CURRENT_FEEDBACK > MOTOR_CURRENT_FEEDBACK_SDM) || \
    (MOTOR2_CURRENT_FEEDBACK > MOTOR_CURRENT_FEEDBACK_SDM) || \
    (MOTOR3_CURRENT_FEEDBACK > MOTOR_CURRENT_FEEDBACK_SDM)
#error "Invalid M1/M2/M3 current feedback selection"
#endif

static inline bool motor_current_uses_sdm(uint32_t axis)
{
    return axis < MOTOR_AXIS_COUNT && MOTOR_CURRENT_FEEDBACK_SELECTED == MOTOR_CURRENT_FEEDBACK_SDM;
}

/* Standalone bench ownership/motion switches default off in motor_control_config.h. ;独立台架控制和运动开关定义在 motor_control_config.h，默认关闭。 */
#endif
