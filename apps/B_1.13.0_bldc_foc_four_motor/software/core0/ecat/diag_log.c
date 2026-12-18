#include "motor_axis_policy.h"
/*
 * Copyright (c) 2026 HPMicro
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Deferred diagnostic log implementation; 延迟诊断日志实现。
 *
 * Producer context: the EtherCAT ISR (CiA402_DummyMotionControl and the shim
 * helpers it calls) and, in FreeRun, the Core0 main loop.  Consumer context:
 * the Core0 main loop.  The two never print concurrently - the producer only
 * formats, the consumer only prints.
 * 生产方上下文：EtherCAT 中断（CiA402_DummyMotionControl 及其调用的 shim 辅助函数），
 * 以及在 FreeRun 下的 Core0 主循环。消费方上下文：Core0 主循环。两者不会并发打印——
 * 生产方只做格式化，消费方只做输出。
 */

#include "diag_log.h"
#include "motor_ipc_shm.h"
#include "hpm_common.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Nest-safe MIE save/restore, same discipline as
 * motor_ipc_shm.c::motor_ipc_critical_enter().  Entering from an ISR is
 * already MIE=0, so the saved state is 0 and no interrupt is re-enabled - the
 * section therefore cannot be preempted from inside itself.
 * 嵌套安全的 MIE 保存/恢复，与 motor_ipc_shm.c 的临界区同一套纪律。从中断进入时
 * MIE 本就是 0，保存值为 0、不会重新开中断，因此该区间不会自我抢占。 */
#define DIAG_MSTATUS_MIE_BIT    (1U << 3)

static uint32_t diag_crit_enter(void)
{
    uint32_t saved;

    __asm volatile("csrr %0, mstatus" : "=r"(saved));
    __asm volatile("csrci mstatus, 8");
    __asm volatile("" ::: "memory");
    return saved;
}

static void diag_crit_exit(uint32_t saved)
{
    __asm volatile("" ::: "memory");
    if ((saved & DIAG_MSTATUS_MIE_BIT) != 0U) {
        __asm volatile("csrsi mstatus, 8");
    }
}

static char     s_slot[DIAG_LOG_SLOTS][DIAG_LOG_LINE_MAX];
static uint16_t s_slot_len[DIAG_LOG_SLOTS];

/* Totals rather than indices: the producer publishes a line by writing the
 * slot and then advancing s_prod, so a consumer that samples s_prod cannot
 * observe a half-written slot.  s_lost is only touched from the consumer, so
 * it needs no protection of its own beyond the section below.
 * 用累计数而非下标：生产方先写槽位再递增 s_prod，因此采样 s_prod 的消费方不会看到
 * 半写好的槽位。s_lost 只由消费方改写，除下方临界区外不需要额外保护。 */
static volatile uint32_t s_prod;
static volatile uint32_t s_cons;
static uint32_t s_lost;

ATTR_PLACE_AT_NONCACHEABLE_BSS volatile ecat_sync_trace_t g_ecat_sync_trace;
ATTR_PLACE_AT_NONCACHEABLE_BSS volatile ecat_sync_fault_t g_ecat_sync_fault;

void ecat_sync_diag_service(void)
{
    static bool printed;
    if (printed || g_ecat_sync_fault.valid != 1U) return;
    printed = true;
    /* Main-loop only; no formatting/UART work in the capture path. */
    const volatile ecat_sync_fault_t *f = &g_ecat_sync_fault;
    diag_log_printf("[FAIL] EtherCAT sync: first fault AL=0x%lX; slave leaving OP, snapshot frozen\r\n", (unsigned long)f->code);
    diag_log_printf("[ECAT-SYNC] miss=%lu/%lu limit=%lu exceed=%lu/%lu sm=%lu/%lu flags=0x%lX\r\n",
        (unsigned long)f->sm_missed_out, (unsigned long)f->sm_missed_in, (unsigned long)f->limit,
        (unsigned long)f->cycle_exceeded_out, (unsigned long)f->cycle_exceeded_in,
        (unsigned long)f->sm_sync_count, (unsigned long)f->sm_sync_value, (unsigned long)f->flags);
    diag_log_printf("[ECAT-TIME] cycles gapSM/Sync=%lu/%lu max=%lu/%lu ISR-PDI/Sync-max=%lu/%lu\r\n",
        (unsigned long)f->trace.sm_gap, (unsigned long)f->trace.sync_gap,
        (unsigned long)f->trace.sm_max_gap, (unsigned long)f->trace.sync_max_gap,
        (unsigned long)f->trace.pdi_max_ticks, (unsigned long)f->trace.sync_max_ticks);
    diag_log_printf("[ECAT-MISS] events=%lu ageSM/Sync=%lu/%lu cycle_ns=%lu sync_ns=%lu dl=0x%lX dc=0x%lX\r\n",
        (unsigned long)f->trace.miss_count, (unsigned long)f->trace.miss_sm_age,
        (unsigned long)f->trace.miss_sync_age, (unsigned long)f->cycle_ns,
        (unsigned long)f->sync0_ns, (unsigned long)f->dl_status, (unsigned long)f->dc_diff);
}

void diag_log_emit(const char *line, uint32_t len)
{
    uint32_t saved;
    uint32_t idx;

    if (line == NULL) {
        return;
    }
    if (len >= DIAG_LOG_LINE_MAX) {
        len = DIAG_LOG_LINE_MAX - 1U;
    }
    if (len == 0U) {
        return;
    }

    saved = diag_crit_enter();
    idx   = s_prod % DIAG_LOG_SLOTS;
    memcpy(s_slot[idx], line, len);
    s_slot_len[idx] = (uint16_t)len;
    s_prod++;
    diag_crit_exit(saved);
}

void diag_log_printf(const char *fmt, ...)
{
    char     line[DIAG_LOG_LINE_MAX];
    va_list  ap;
    int      n;

    if (fmt == NULL) {
        return;
    }

    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);

    if (n <= 0) {
        return;
    }
    if (n >= (int)sizeof(line)) {
        n = (int)sizeof(line) - 1;
    }

    diag_log_emit(line, (uint32_t)n);
}

uint32_t diag_log_drain(void)
{
    uint32_t printed = 0U;

    for (;;) {
        char     tmp[DIAG_LOG_LINE_MAX];
        uint16_t len;
        uint32_t saved;
        uint32_t idx;

        saved = diag_crit_enter();

        if (s_cons == s_prod) {
            diag_crit_exit(saved);
            break;
        }

        /* The producer lapped the consumer: skip forward and account for the
         * lines that no longer exist, rather than reprinting a newer line as
         * if it were the old one.
         * 生产方已绕圈：向前跳过并记录已不存在的行，而不是把更新的行当成旧行重打。 */
        if ((s_prod - s_cons) > DIAG_LOG_SLOTS) {
            s_lost += (s_prod - s_cons) - DIAG_LOG_SLOTS;
            s_cons  = s_prod - DIAG_LOG_SLOTS;
        }

        idx = s_cons % DIAG_LOG_SLOTS;
        len = s_slot_len[idx];
        if (len >= DIAG_LOG_LINE_MAX) {
            len = DIAG_LOG_LINE_MAX - 1U;
        }
        memcpy(tmp, s_slot[idx], len);
        tmp[len] = '\0';
        s_cons++;

        diag_crit_exit(saved);

        /* Print outside the section: the UART write is the slow part and must
         * not block a producer.
         * 在临界区之外打印：UART 写入是慢路径，不能阻塞生产方。 */
        printf("%s", tmp);
        printed++;
    }

    return printed;
}

uint32_t diag_log_lost(void)
{
    return s_lost;
}

bool diag_log_confirm_once(uint32_t *count, uint32_t dwell)
{
    if (*count >= dwell) return false;
    ++*count;
    return *count == dwell;
}

const char *diag_log_enable_reason(uint32_t reason)
{
    static const char *const names[] = {
        [MOTOR_ENABLE_REJECT_NONE] = "none",
        [MOTOR_ENABLE_REJECT_ALIGNMENT] = "alignment not passed",
        [MOTOR_ENABLE_REJECT_STARTUP] = "startup not ready or stopped",
        [MOTOR_ENABLE_REJECT_FOC] = "FOC fault latched",
        [MOTOR_ENABLE_REJECT_PROTECTION_READY] = "hardware protection not ready",
        [MOTOR_ENABLE_REJECT_PROTECTION_ARMED] = "axis hardware protection not armed",
        [MOTOR_ENABLE_REJECT_SDM_INVALID] = "SDM feedback invalid",
        [MOTOR_ENABLE_REJECT_SDM_SYNC] = "SDM PWM-sync sample not ready",
        [MOTOR_ENABLE_REJECT_PWM] = "PWM enable refused",
        [MOTOR_ENABLE_REJECT_AXIS_LATCH] = "axis fault latched; reinitialize required",
    };
    return reason < sizeof(names)/sizeof(names[0]) ? names[reason] : "unknown enable rejection";
}

const char *diag_log_rs485_reason(uint32_t reason)
{
    static const char *const names[] = {"none", "no valid protocol/CRC frame",
        "angle delta rejected or recovery candidate pending", "DMA buffer changed during copy",
        "no accepted frame before timeout",
        "accepted-frame sequence wrapped to zero; fresh frame falsely marked stale"};
    return reason < sizeof(names)/sizeof(names[0]) ? names[reason] : "unknown RX failure";
}

void diag_log_motor_stop(const char *phase, uint32_t reason)
{
    if (!reason) return;
    uint32_t group = reason & MOTOR_STOP_CLASS_MASK;
    if (reason >= MOTOR_STOP_ALIGNMENT_BASE && reason < MOTOR_STOP_ALIGNMENT_BASE + MOTOR_AXIS_COUNT) {
        diag_log_printf("[FAIL] M%lu %s: alignment failed; startup blocked, PWM off (stop=0x%lX)\r\n",
            (unsigned long)(reason-MOTOR_STOP_ALIGNMENT_BASE), phase, (unsigned long)reason);
    } else if (reason == MOTOR_STOP_ENCODER_FIRST || reason == MOTOR_STOP_PROTECTION || reason == MOTOR_STOP_DIAGNOSTIC) {
        const char *why = reason == MOTOR_STOP_ENCODER_FIRST ? "encoder first valid sample timeout" :
            reason == MOTOR_STOP_PROTECTION ? "hardware protection ready/armed timeout" : "diagnostic stop requested";
        diag_log_printf("[FAIL] all axes %s: %s (stop=0x%lX)\r\n", phase, why, (unsigned long)reason);
    } else if (group == MOTOR_STOP_DMA_CHAIN) {
        diag_log_printf("[FAIL] all axes %s: RS485 DMA-chain error=0x%lX (stop=0x%lX)\r\n",
            phase, (unsigned long)(reason & MOTOR_STOP_DETAIL_MASK), (unsigned long)reason);
    } else if (group >= MOTOR_STOP_ENCODER_STALE && group <= MOTOR_STOP_MECHANICAL_ZERO) {
        const char *why = group == MOTOR_STOP_ENCODER_STALE ? "encoder accepted-frame timeout" :
            group == MOTOR_STOP_CURRENT ? "current-feedback/PWM fault" :
            group == MOTOR_STOP_SDM_ZERO ? "SDM zero calibration failed" :
            group == MOTOR_STOP_SDM_SYNC ? "SDM PWM-sync ready timeout" :
            group == MOTOR_STOP_MECHANICAL_ZERO ? "mechanical zero acquisition failed" : "unknown stop mask";
        for (uint32_t i=0U; i<MOTOR_AXIS_CAPACITY; i++) if (reason & (1U<<i))
            diag_log_printf("[FAIL] %s%lu %s: %s; all axes blocked (stop=0x%lX)\r\n",
                group == MOTOR_STOP_ENCODER_STALE ? "encoder-ch" : "M", (unsigned long)i,
                phase, why, (unsigned long)reason);
    } else {
        diag_log_printf("[FAIL] all axes %s: unknown stop reason=0x%lX\r\n", phase, (unsigned long)reason);
    }
}

void diag_log_init_failure_service(void)
{
    static uint32_t seen;
    motor_ipc_shared_t *s = motor_ipc_shm_get();
    static uint32_t reported_axes;
    static const char *const axis_causes[] = {"none", "encoder missing at startup",
        "alignment failed", "mechanical zero unavailable", "SDM zero calibration failed",
        "SDM synchronized sample unavailable", "current feedback invalid",
        "encoder frames stale", "PWM hardware fault", "FOC fault",
        "runtime PWM FAULT interlock; status is originating axis mask"};
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
        uint32_t reason = s->axis_fault[axis].reason;
        if (!reason || (reported_axes & (1U << axis))) continue;
        MOTOR_IPC_MEM_BARRIER();
        diag_log_printf("[AXIS-FAIL] M%lu: %s; only this axis blocked; reinitialize required (reason=%lu stage=%lu status=0x%lX tick=%lu pwm=0x%lX)\r\n",
            (unsigned long)axis,
            reason < sizeof(axis_causes)/sizeof(axis_causes[0]) ? axis_causes[reason] : "unknown axis fault",
            (unsigned long)reason, (unsigned long)s->axis_fault[axis].stage,
            (unsigned long)s->axis_fault[axis].status, (unsigned long)s->axis_fault[axis].cycle,
            (unsigned long)s->axis_fault[axis].pwm_irq);
        reported_axes |= 1U << axis;
    }
    uint32_t seq = s->init_failure.sequence;
    if (!seq || seq == seen || (seq & 1U)) return;
    MOTOR_IPC_MEM_BARRIER();
    uint32_t axis=s->init_failure.axis, stage=s->init_failure.stage;
    uint32_t reason=s->init_failure.reason, status=s->init_failure.status, quality=s->init_failure.quality;
    uint32_t probe_phase=s->init_failure.probe_phase;
    uint32_t before=s->init_failure.frames_before, after=s->init_failure.frames_after;
    float response=s->init_failure.response, returned=s->init_failure.return_error;
    float tail=s->init_failure.tail_delta, current=s->init_failure.peak_current;
    MOTOR_IPC_MEM_BARRIER();
    if (seq != s->init_failure.sequence) return;
    seen=seq;
    static const char *const stages[] = {"unknown", "hardware-protection", "SDM-zero-calibration",
        "SDM-PWM-sync", "encoder-first-sample", "alignment-PWM-enable",
        "alignment-three-stage", "alignment-quality-check", "mechanical-zero", "alignment-preposition"};
    static const char *const qualities[] = {"SDK/PWM failure; no quality result", "passed",
        "encoder read invalid or frame not updating", "rotor not settled",
        "probe angle response out of range", "return angle error too large", "current invalid or above probe limit"};
    const char *where=stage < sizeof(stages)/sizeof(stages[0]) ? stages[stage] : stages[0];
    const char *cause = stage==MOTOR_INIT_PROTECTION ? "hardware protection ready/armed timeout" :
        stage==MOTOR_INIT_SDM_ZERO ? "SDM offset calibration did not pass" :
        stage==MOTOR_INIT_SDM_SYNC ? "SDM synchronized sample not ready before timeout" :
        stage==MOTOR_INIT_ENCODER_FIRST ? "no valid first encoder sample before timeout" :
        stage==MOTOR_INIT_ALIGN_ENABLE ? "PWM enable callback refused" :
        stage==MOTOR_INIT_ALIGN_SDK ? "MCL three-stage alignment returned failure" :
        stage==MOTOR_INIT_MECHANICAL_ZERO ? "position feedback unavailable for zero acquisition" :
        (stage==MOTOR_INIT_ALIGN_VERIFY || stage==MOTOR_INIT_ALIGN_PREPOSITION) ?
        (quality < sizeof(qualities)/sizeof(qualities[0]) ? qualities[quality] : "unknown quality failure") : "unknown initialization failure";
    if (stage==MOTOR_INIT_ALIGN_VERIFY && probe_phase==6U && !quality)
        cause="commutation zero capture callback failed";
    if (axis < MOTOR_AXIS_COUNT)
        diag_log_printf("[INIT-FAIL] M%lu init failed at %s: %s (status=%lu stop=0x%lX)\r\n",
            (unsigned long)axis, where, cause,
            (unsigned long)status, (unsigned long)reason);
    else diag_log_printf("[INIT-FAIL] all axes init failed at %s (status=%lu stop=0x%lX)\r\n",
        where, (unsigned long)status, (unsigned long)reason);
    diag_log_motor_stop("init", reason);
    if (stage==MOTOR_INIT_ALIGN_VERIFY || stage==MOTOR_INIT_ALIGN_PREPOSITION) {
        static const char *const steps[] = {"preposition/unknown", "zero-field hold",
            "probe-field hold", "probe response check", "return-field hold", "return error check", "commutation zero capture"};
        diag_log_printf("[ALIGN-PHASE] M%lu failed during %s\r\n", (unsigned long)axis,
            probe_phase < sizeof(steps)/sizeof(steps[0]) ? steps[probe_phase] : steps[0]);
        diag_log_printf("[ALIGN-DETAIL] M%lu response=%.4f return=%.4f tail=%.5f rad(elec) peak=%.3fA frames=%lu->%lu\r\n",
            (unsigned long)axis, (double)response, (double)returned, (double)tail,
            (double)current, (unsigned long)before, (unsigned long)after);
    }
}
