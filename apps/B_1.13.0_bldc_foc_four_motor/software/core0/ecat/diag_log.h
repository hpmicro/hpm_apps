/*
 * Copyright (c) 2026 HPMicro
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Deferred diagnostic log for Core0; Core0 延迟诊断日志。
 *
 * Why this exists / 为什么需要它
 * -----------------------------
 * In the synchronous configurations (SM-Sync and DC) the CiA402 application
 * runs inside the EtherCAT ISR: PDI_Isr() -> ECAT_Application() ->
 * APPL_Application() -> CiA402_Application() -> CiA402_DummyMotionControl().
 * printf() must never be called there: it blocks on the UART (a ~150 byte line
 * is ~13 ms at 115200 baud against a 1 ms PDO cycle), which delays the next
 * SM event and inflates u16CycleExceededCounter. A diagnostic that can itself
 * cause a communication fault is worse than no diagnostic.
 * 同步配置（SM-Sync 与 DC）下 CiA402 应用跑在 EtherCAT 中断里。中断里绝不能
 * printf：它会在 UART 上阻塞（115200 波特下约 150 字节一行 ≈ 13 ms，而 PDO 周期
 * 只有 1 ms），推迟下一次 SM 事件并抬高 u16CycleExceededCounter。会自己制造通信
 * 故障的诊断比没有诊断更糟。
 *
 * The ISR side therefore only formats into a fixed slot and publishes it; the
 * Core0 main loop drains the slots and does the actual printing. Nothing is
 * printed while the axis behaves, so a long-run log contains only real events.
 * 因此中断侧只把内容格式化进定长槽位并发布，由 Core0 主循环取出后才真正打印。
 * 轴正常时不产生任何输出，长时间日志里只会留下真正的事件。
 */

#ifndef DIAG_LOG_H
#define DIAG_LOG_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Longest line that can be queued, including the trailing CR/LF and NUL.
 * 可入队的最长一行，含结尾 CR/LF 与 NUL。 */
#define DIAG_LOG_LINE_MAX   (160U)

/* Confirmed failures are reported once, not periodically while they persist.
 * Recovery is silent; the caller rearms only for a new fault episode.
 * 持续故障仅首次确认时输出，恢复静默，新故障才重新记录。 */
/**
 * @brief A transport stop can publish first/episode snapshots for all four axes
 * at once. Keep that bounded burst plus the existing enable/fault logs.
 *        ;通信停机可同时发布各轴首故障和当前异常快照；缓冲区容量需覆盖该有界突发及既有日志。
 */
#define DIAG_LOG_SLOTS      (64U)

/**
 * @brief Queue one pre-formatted line. ISR-safe. ;入队一行已格式化的文本，中断安全。
 *
 * @param [in] line Text to queue; a trailing CR/LF is appended by the caller.
 *                  ;待入队文本，结尾 CR/LF 由调用方提供。
 * @param [in] len  Number of bytes in @p line, excluding any NUL.
 *                  ;@p line 的字节数，不含 NUL。
 */
void diag_log_emit(const char *line, uint32_t len);

/**
 * @brief Format and queue one line. ISR-safe. ;格式化并入队一行，中断安全。
 *
 * Formatting costs far less than the blocking UART write it replaces, and it
 * only ever runs on an event that is already abnormal.
 * 格式化的开销远小于它替代掉的那次阻塞式 UART 写，而且只在已经异常的事件上发生。
 */
void diag_log_printf(const char *fmt, ...);

/**
 * @brief Print every queued line. Main-loop context only.
 *        ;打印所有已入队的行，仅主循环上下文。
 *
 * @return Number of lines printed. ;已打印行数。
 */
uint32_t diag_log_drain(void);

/**
 * @brief Lines dropped because the queue lapped. ;因队列写满而被丢弃的行数。
 */
uint32_t diag_log_lost(void);

/**
 * @brief Axis numbers are zero-based M0..M3; encoder ch is NOT an axis mapping.
 * Failure-only helpers. Core1 publishes structured data, Core0 prints it.
 *        ;轴号从 M0 起算，编码器通道号不等于轴号；Core1 发布结构化失败信息，Core0 负责打印。
 */
void diag_log_init_failure_service(void);
/**
 * @brief Queue the stop phase and encoded reason for diagnostics.
 *        ;将停机阶段及原因编码加入诊断日志。
 * @param [in] phase Stop phase text. ;停机阶段文本。
 * @param [in] reason Stable diagnostic reason code. ;稳定的诊断原因编码。
 */
void diag_log_motor_stop(const char *phase, uint32_t reason);
/**
 * @brief Decode an enable-rejection reason as read-only text.
 *        ;将使能拒绝原因转换为只读说明文本。
 * @param [in] reason Stable diagnostic reason code. ;稳定的诊断原因编码。
 * @return Diagnostic value for the requested input. ;对应输入的诊断结果。
 */
const char *diag_log_enable_reason(uint32_t reason);
/**
 * @brief Decode an RS485 diagnostic reason as read-only text.
 *        ;将 RS485 诊断原因转换为只读说明文本。
 * @param [in] reason Stable diagnostic reason code. ;稳定的诊断原因编码。
 * @return Diagnostic value for the requested input. ;对应输入的诊断结果。
 */
const char *diag_log_rs485_reason(uint32_t reason);
/**
 * @brief Caller resets count when a condition clears/changes. Saturation prevents
 * a long-lived fault from wrapping its counter and being reported again.
 *        ;条件清除或改变时由调用者清零；计数饱和以防长期故障回卷后重复报告。
 */
bool diag_log_confirm_once(uint32_t *count, uint32_t dwell);

/**
 * @brief First EtherCAT synchronisation fault per MCU boot. Published in noncached
 * RAM, independently of UART capture. No normal/periodic diagnostic output.
 * Cycle differences are unsigned CPU cycles, not microseconds.
 *        ;每次 MCU 启动仅记录首次 EtherCAT 同步故障，保存于非缓存 RAM；周期差单位为 CPU 时钟周期，不是微秒。
 */
#define ECAT_DIAG_PORT_COUNT (4U) /* ESC hardware ports, independent of motor axes. ;ESC 硬件端口数量，与电机轴数独立。 */

typedef struct {
    uint32_t pdi_count, sm_count, sync_count;
    uint32_t pdi_last, sm_last, sync_last;
    uint32_t pdi_gap, sm_gap, sync_gap;
    uint32_t pdi_max_gap, sm_max_gap, sync_max_gap;
    uint32_t pdi_ticks, sync_ticks, pdi_max_ticks, sync_max_ticks;
    uint32_t miss_count, miss_cycle, miss_sm_age, miss_sync_age;
} ecat_sync_trace_t;
typedef struct {
    uint32_t valid, code, cycle, flags;
    uint32_t sm_missed_out, sm_missed_in, cycle_exceeded_out, cycle_exceeded_in;
    uint32_t limit, sm_sync_count, sm_sync_value;
    uint32_t sync0_wd_count, sync0_wd_value, sync1_wd_count, sync1_wd_value;
    uint32_t sync_type_out, sync_type_in, cycle_ns, sync0_ns;
    uint32_t al_status, dl_status, dc_diff;
    uint32_t rx_errors[ECAT_DIAG_PORT_COUNT], lost_links[ECAT_DIAG_PORT_COUNT];
    ecat_sync_trace_t trace;
} ecat_sync_fault_t;
extern volatile ecat_sync_trace_t g_ecat_sync_trace;
extern volatile ecat_sync_fault_t g_ecat_sync_fault;
static inline uint32_t ecat_diag_cycle(void)
{
    uint32_t v;
    __asm volatile("rdcycle %0" : "=r"(v));
    return v;
}
static inline void ecat_diag_event(volatile uint32_t *count,
    volatile uint32_t *last, volatile uint32_t *gap, volatile uint32_t *max_gap,
    uint32_t now)
{
    if (*count != 0U) {
        uint32_t d = now - *last;
        *gap = d;
        if (d > *max_gap) *max_gap = d;
    }
    *last = now;
    ++*count;
}
/**
 * @brief Capture the first EtherCAT synchronisation failure.
 *        ;采集首次 EtherCAT 同步失败证据。
 * @param [in] code EtherCAT error code. ;EtherCAT 错误码。
 */
void ecat_sync_diag_capture(uint32_t code);
/**
 * @brief Report captured EtherCAT synchronisation evidence from the foreground.
 *        ;在前台报告已采集的 EtherCAT 同步证据。
 */
void ecat_sync_diag_service(void);

#ifdef __cplusplus
}
#endif

#endif /* DIAG_LOG_H */
