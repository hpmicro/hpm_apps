#ifndef MOTOR_DRV_SDM_H
#define MOTOR_DRV_SDM_H

#include <stdint.h>
#include "bldc_foc.h"


#ifndef SDM_M0_MONITOR_ENABLE
#if (MOTOR_AXIS_COUNT > 0U) && (MOTOR0_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM)
#define SDM_M0_MONITOR_ENABLE 1
#else
#define SDM_M0_MONITOR_ENABLE 0
#endif
#endif

#ifndef SDM_M1_MONITOR_ENABLE
#if (MOTOR_AXIS_COUNT > 1U) && (MOTOR1_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM)
#define SDM_M1_MONITOR_ENABLE 1
#else
#define SDM_M1_MONITOR_ENABLE 0
#endif
#endif

#ifndef SDM_M2_MONITOR_ENABLE
#if (MOTOR_AXIS_COUNT > 2U) && (MOTOR2_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM)
#define SDM_M2_MONITOR_ENABLE 1
#else
#define SDM_M2_MONITOR_ENABLE 0
#endif
#endif

#ifndef SDM_M3_MONITOR_ENABLE
#if (MOTOR_AXIS_COUNT > 3U) && (MOTOR3_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM)
#define SDM_M3_MONITOR_ENABLE 1
#else
#define SDM_M3_MONITOR_ENABLE 0
#endif
#endif

#define SDM_TRACE_SIZE 256U
#if (MOTOR_AXIS_COUNT > 0U) && (MOTOR0_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM) && !SDM_M0_MONITOR_ENABLE
#error "M0 SDM feedback requires SDM_M0_MONITOR_ENABLE"
#endif
#if (MOTOR_AXIS_COUNT > 1U) && (MOTOR1_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM) && !SDM_M1_MONITOR_ENABLE
#error "M1 SDM feedback requires SDM_M1_MONITOR_ENABLE"
#endif
#if (MOTOR_AXIS_COUNT > 2U) && (MOTOR2_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM) && !SDM_M2_MONITOR_ENABLE
#error "M2 SDM feedback requires SDM_M2_MONITOR_ENABLE"
#endif
#if (MOTOR_AXIS_COUNT > 3U) && (MOTOR3_CURRENT_FEEDBACK == MOTOR_CURRENT_FEEDBACK_SDM) && !SDM_M3_MONITOR_ENABLE
#error "M3 SDM feedback requires SDM_M3_MONITOR_ENABLE"
#endif

/* SDM setup/calibration is owned by the common startup sequence, not ADC. ;SDM 初始化和校零由公共启动序列负责，不依赖 ADC。 */
hpm_mcl_stat_t motor_sdm_analog_init(void);

/**
 * @brief Fault bits: calibration, U stale, V stale, overflow, saturation, half-scale guard,
 * bit6: PWM cycle missing/duplicate while feedback is active.
 * bit7: SDM acquisition/processing exceeded one 16K control period.
 * Latched until reset. Counts are native 32-bit output for the common
 * SDM_FILTER_ORDER / SDM_OSR settings in motor_current_config.h.
 *        ;故障位包括校零、U/V 过期、溢出、饱和、半量程检查、周期缺样或重复、处理超时；故障锁存到复位，采样计数采用当前 OSR 和阶数的原生输出。
 */
enum {
    SDM_FAULT_CALIBRATION = 1U << 0U,
    SDM_FAULT_STALE_U = 1U << 1U,
    SDM_FAULT_STALE_V = 1U << 2U,
    SDM_FAULT_OVERFLOW = 1U << 3U,
    SDM_FAULT_SATURATION = 1U << 4U,
    SDM_FAULT_HALF_SCALE = 1U << 5U,
    SDM_FAULT_CYCLE_COUNT = 1U << 6U,
    SDM_FAULT_DEADLINE = 1U << 7U,
};
typedef struct {
    uint32_t selected_source, calibrated, active, fault_mask;
    int32_t zero_u, zero_v;
    uint32_t zero_samples_u, zero_samples_v;
    uint32_t stale_u, stale_v, max_stale_u, max_stale_v;
    uint32_t value_calls_u, value_calls_v;
} sdm_feedback_t;
extern volatile sdm_feedback_t g_sdm_m0_feedback;
extern volatile sdm_feedback_t g_sdm_m1_feedback;
extern volatile sdm_feedback_t g_sdm_m2_feedback;
extern volatile sdm_feedback_t g_sdm_m3_feedback;
/**
 * @brief Calibrate one axis with all PWM outputs inactive.
 *        ;所有 PWM 输出关闭时校准指定轴零偏。
 * @param [in] axis Logical axis index. ;逻辑轴索引。
 * @return true when the requested condition or operation succeeds. ;条件成立或操作成功时为 true。
 */
bool motor_sdm_calibrate_zero(uint32_t axis);
/**
 * @brief PWM-off only: arm/disarm one-result-per-sync reception on all 8 channels.
 * Source 15 is reserved SDM_PWM_SOC15, independent of PWM counter sync.
 *        ;仅在 PWM 关闭时配置每次同步接收一个结果；默认源 15 为保留的 SDM_PWM_SOC15，与 PWM 计数器同步源区分。
 */
void motor_sdm_pwm_receive_config(bool enable);
typedef struct {
    uint32_t cycles, complete, incomplete, duplicates;
    uint32_t received[MOTOR_CURRENT_CHANNEL_CAPACITY], missing[MOTOR_CURRENT_CHANNEL_CAPACITY], extra[MOTOR_CURRENT_CHANNEL_CAPACITY];
    uint32_t first_incomplete_cycle, last_incomplete_cycle;
} sdm_pwm_cycle_stats_t;
extern volatile sdm_pwm_cycle_stats_t g_sdm_pwm_cycle_stats;
/**
 * @brief Read-only first active-cycle fault evidence; never consumes FIFO on capture.
 * channel order: M0 U/V, M1 U/V, M2 U/V, M3 U/V. SDST reads are non-destructive.
 * This diagnoses CPU observation windows, not hardware sample timestamps.
 *        ;只读的首次活动周期故障证据，采集时不消费 FIFO；通道按各轴 U/V 排列，时间反映 CPU 观察窗口，不是硬件采样时间戳。
 */
typedef struct {
    uint32_t latched, cycle, active_mask, bad_mask;
    uint32_t begin_tick, previous_begin_tick, end_tick;
    uint32_t delta[MOTOR_CURRENT_CHANNEL_CAPACITY], status_before[MOTOR_CURRENT_CHANNEL_CAPACITY], status_after[MOTOR_CURRENT_CHANNEL_CAPACITY], fifo_count[MOTOR_CURRENT_CHANNEL_CAPACITY];
    uint32_t read_begin[MOTOR_CURRENT_CHANNEL_CAPACITY], read_end[MOTOR_CURRENT_CHANNEL_CAPACITY];
    uint32_t previous_isr_ticks, previous_ipc_ticks;
} sdm_cycle_fault_diag_t;
extern volatile sdm_cycle_fault_diag_t g_sdm_cycle_fault_diag;
/**
 * @brief Per-16 kHz-cycle SDM feedback control.  cycle_begin is called at the start of
 * the FOC ISR; pwm_cycle_check latches first-cycle faults; ready/start/stop/
 * valid/fault_mask are the per-axis runtime gate; value_get reads the latest
 * calibrated 32-bit SDM count for chn (M1/M2/M3 take chn, M0 has dedicated APIs
 * below).  Returns hpm_mcl_stat_t; motor0 dedicated entry points use bool.
 *        ;每个控制周期在入口采集并在周期检查时锁存故障；就绪、启动、停止、有效性和故障掩码按轴管理，返回最新校零后的原生 SDM 计数。
 */
void motor_sdm_cycle_begin(void);
/**
 * @brief Arm the configured SDM-ready control interrupt.
 *        ;建立所选 SDM 就绪控制中断。
 */
void motor_sdm_control_irq_enable(void);
/**
 * @brief Run the PWM deadline fallback for an incomplete SDM cycle.
 *        ;SDM 周期未完成时执行 PWM 截止时间保护。
 */
void motor_sdm_control_deadline(void);
typedef struct {
    uint32_t interrupts, ready_mask, completed, deadline_fallbacks, required_mask;
} sdm_control_irq_diag_t;
extern volatile sdm_control_irq_diag_t g_sdm_control_irq_diag;
/**
 * @brief Check and latch missing or duplicate samples for the current cycle.
 *        ;检查并锁存本周期缺样或重复采样。
 */
void motor_sdm_pwm_cycle_check(void);
/**
 * @brief Test whether an axis has accumulated the required ready cycles.
 *        ;检查指定轴是否积累了足够的就绪周期。
 * @param [in] axis Logical axis index. ;逻辑轴索引。
 * @return true when the requested condition or operation succeeds. ;条件成立或操作成功时为 true。
 */
bool motor_sdm_pwm_ready(uint32_t axis);
/**
 * @brief Validate and activate SDM feedback for one axis.
 *        ;验证并启用指定轴的 SDM 反馈。
 * @param [in] axis Logical axis index. ;逻辑轴索引。
 * @return true when the requested condition or operation succeeds. ;条件成立或操作成功时为 true。
 */
bool motor_sdm_feedback_start(uint32_t axis);
/**
 * @brief Deactivate SDM feedback without enabling motor motion.
 *        ;关闭指定轴 SDM 反馈，不启动电机运动。
 * @param [in] axis Logical axis index. ;逻辑轴索引。
 */
void motor_sdm_feedback_stop(uint32_t axis);
/**
 * @brief Test the calibration and fault validity of one SDM axis.
 *        ;检查指定轴 SDM 校零和故障有效性。
 * @param [in] axis Logical axis index. ;逻辑轴索引。
 * @return true when the requested condition or operation succeeds. ;条件成立或操作成功时为 true。
 */
bool motor_sdm_feedback_valid(uint32_t axis);
/**
 * @brief Query whether one SDM feedback path is active.
 *        ;查询指定轴 SDM 反馈是否处于活动状态。
 * @param [in] axis Logical axis index. ;逻辑轴索引。
 * @return true when the requested condition or operation succeeds. ;条件成立或操作成功时为 true。
 */
bool motor_sdm_feedback_active(uint32_t axis);
/**
 * @brief Read the latched SDM fault bits for one axis.
 *        ;读取指定轴锁存的 SDM 故障位。
 * @param [in] axis Logical axis index. ;逻辑轴索引。
 * @return Diagnostic value for the requested input. ;对应输入的诊断结果。
 */
uint32_t motor_sdm_feedback_fault_mask(uint32_t axis);
/**
 * @brief Get the latest calibrated native SDM value for axis 1.
 *        ;获取轴 1 最新校零后的原生 SDM 计数。
 * @param [in] chn U/V analog channel. ;U/V 模拟通道。
 * @param [out] value Calibrated native output count. ;校零后的原生输出计数。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sdm_m1_value_get(mcl_analog_chn_t chn, int32_t *value);
/**
 * @brief Get the latest calibrated native SDM value for axis 2.
 *        ;获取轴 2 最新校零后的原生 SDM 计数。
 * @param [in] chn U/V analog channel. ;U/V 模拟通道。
 * @param [out] value Calibrated native output count. ;校零后的原生输出计数。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sdm_m2_value_get(mcl_analog_chn_t chn, int32_t *value);
/**
 * @brief Get the latest calibrated native SDM value for axis 3.
 *        ;获取轴 3 最新校零后的原生 SDM 计数。
 * @param [in] chn U/V analog channel. ;U/V 模拟通道。
 * @param [out] value Calibrated native output count. ;校零后的原生输出计数。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sdm_m3_value_get(mcl_analog_chn_t chn, int32_t *value);
/* Motor0 uses dedicated no-axis-argument APIs (fixed channel mapping). ;M0 保留无轴参数的专用入口，通道通过硬件配置映射。 */
bool motor_sdm_m0_calibrate_zero(void);
/**
 * @brief Activate motor0 SDM feedback through the common axis gate.
 *        ;通过公共轴检查启用 M0 SDM 反馈。
 * @return true when the requested condition or operation succeeds. ;条件成立或操作成功时为 true。
 */
bool motor_sdm_m0_feedback_start(void);
/**
 * @brief Deactivate motor0 SDM feedback.
 *        ;关闭 M0 SDM 反馈。
 */
void motor_sdm_m0_feedback_stop(void);
/**
 * @brief Query motor0 SDM feedback validity.
 *        ;查询 M0 SDM 反馈有效性。
 * @return true when the requested condition or operation succeeds. ;条件成立或操作成功时为 true。
 */
bool motor_sdm_m0_feedback_valid(void);
/**
 * @brief Get the latest calibrated native SDM value for axis 0.
 *        ;获取轴 0 最新校零后的原生 SDM 计数。
 * @param [in] chn U/V analog channel. ;U/V 模拟通道。
 * @param [out] value Calibrated native output count. ;校零后的原生输出计数。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t motor_sdm_m0_value_get(mcl_analog_chn_t chn, int32_t *value);
typedef struct {
    int32_t sdm_u, sdm_v, adc_u, adc_v;
    uint32_t cycle;
} sdm_trace_sample_t;

typedef struct {
    uint32_t initialized, clock_hz, cycles, valid_u, valid_v;
    uint32_t fifo_overflow_u, fifo_overflow_v, saturation_u, saturation_v;
    uint32_t trace_count, trace_write, trace_enabled;
    int32_t last_u, last_v;
    sdm_trace_sample_t trace[SDM_TRACE_SIZE];
} sdm_monitor_t;

extern volatile sdm_monitor_t g_sdm_m0_monitor;
extern volatile sdm_monitor_t g_sdm_m1_monitor;
extern volatile sdm_monitor_t g_sdm_m2_monitor;
extern volatile sdm_monitor_t g_sdm_m3_monitor;
/**
 * @brief Per-axis SDM monitor ring-buffer: init once after analog_init; sample is
 * called from the FOC ISR when that axis uses SDM; trace_enable arms/disarms
 * the SDM-vs-ADC trace capture (shared across axes, enable=1 arms, 0 disarms).
 * Only built-in SDM_Mx_MONITOR_ENABLE=1 axes are active at run time.
 *        ;各轴 SDM 监视环形缓存在启动时初始化，FOC 中断按启用配置采样；跟踪开关统一控制比较采集，仅启用对应监视器的轴参与。
 */
void motor_sdm_m0_monitor_init(void);
/**
 * @brief Sample axis 0 SDM monitoring data in the FOC interrupt.
 *        ;在 FOC 中断采集轴 0 的 SDM 监视数据。
 */
void motor_sdm_m0_monitor_sample(void);
/**
 * @brief Set the shared SDM trace capture switch.
 *        ;设置共用 SDM 跟踪采集开关。
 * @param [in] enable Zero disables capture; nonzero enables capture. ;零关闭采集，非零开启采集。
 */
void motor_sdm_monitor_trace_enable(uint32_t enable);
/**
 * @brief Initialise the configured SDM monitor for axis 1.
 *        ;初始化轴 1 的已配置 SDM 监视器。
 */
void motor_sdm_m1_monitor_init(void);
/**
 * @brief Sample axis 1 SDM monitoring data in the FOC interrupt.
 *        ;在 FOC 中断采集轴 1 的 SDM 监视数据。
 */
void motor_sdm_m1_monitor_sample(void);
/**
 * @brief Set SDM trace capture through the axis 1 compatibility entry.
 *        ;通过轴 1 兼容入口设置 SDM 跟踪采集。
 * @param [in] enable Zero disables capture; nonzero enables capture. ;零关闭采集，非零开启采集。
 */
void motor_sdm_m1_monitor_trace_enable(uint32_t enable);
/**
 * @brief Initialise the configured SDM monitor for axis 2.
 *        ;初始化轴 2 的已配置 SDM 监视器。
 */
void motor_sdm_m2_monitor_init(void);
/**
 * @brief Sample axis 2 SDM monitoring data in the FOC interrupt.
 *        ;在 FOC 中断采集轴 2 的 SDM 监视数据。
 */
void motor_sdm_m2_monitor_sample(void);
/**
 * @brief Set SDM trace capture through the axis 2 compatibility entry.
 *        ;通过轴 2 兼容入口设置 SDM 跟踪采集。
 * @param [in] enable Zero disables capture; nonzero enables capture. ;零关闭采集，非零开启采集。
 */
void motor_sdm_m2_monitor_trace_enable(uint32_t enable);
/**
 * @brief Initialise the configured SDM monitor for axis 3.
 *        ;初始化轴 3 的已配置 SDM 监视器。
 */
void motor_sdm_m3_monitor_init(void);
/**
 * @brief Sample axis 3 SDM monitoring data in the FOC interrupt.
 *        ;在 FOC 中断采集轴 3 的 SDM 监视数据。
 */
void motor_sdm_m3_monitor_sample(void);
/**
 * @brief Set SDM trace capture through the axis 3 compatibility entry.
 *        ;通过轴 3 兼容入口设置 SDM 跟踪采集。
 * @param [in] enable Zero disables capture; nonzero enables capture. ;零关闭采集，非零开启采集。
 */
void motor_sdm_m3_monitor_trace_enable(uint32_t enable);

#endif
