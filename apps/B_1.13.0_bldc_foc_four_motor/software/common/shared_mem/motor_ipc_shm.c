/*
 * Copyright (c) 2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Dual-core shared-memory IPC implementation.
 *
 * This file is compiled by both core0 and core1.  Each core uses only the
 * API subset it needs:
 *   - core0: motor_ipc_shm_init/wait/set/get
 *   - core1: motor_ipc_shm_core1_init/signal_ready/poll
 */

#ifdef CORE1_BUILD
#include "motor_profile_config.h"
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
/* The inline position/CSR helpers must be parsed at the same optimization
 * level as the 1 ms ISR hand-off. Core0 and the QEI profile are unchanged. */
#pragma GCC optimize ("O3")
#endif
#endif
#include "motor_ipc_shm.h"
#include "feature_config.h"
#include "motor_position_math.h"
/* Provides read_csr/clear_csr/set_csr (riscv/riscv_core.h) and
 * CSR_MSTATUS/CSR_MSTATUS_MIE_MASK (hpm_csr_regs.h) for the nest-safe critical
 * section below.  Core1 sees these transitively via bldc_foc.h, but Core0 does
 * not, so the include must be explicit and unconditional.
 * 为下方嵌套安全临界区提供 read_csr/clear_csr/set_csr（riscv/riscv_core.h）以及
 * CSR_MSTATUS/CSR_MSTATUS_MIE_MASK（hpm_csr_regs.h）。Core1 经 bldc_foc.h 传递包含可见，
 * Core0 不可见，故必须显式、无条件包含。 */
#include "hpm_csr_drv.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

#ifdef CORE1_BUILD
#include "bldc_foc_core1.h"
#include "bldc_foc.h"
#include "motor_drv_encoder.h"
#if BLDC_FOC_ENCODER_TYPE == BLDC_FOC_ENCODER_TYPE_QEI
#include "motor_qei_drv.h"
#endif
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#include "motor_sei_drv.h"
#endif
#include "motor_drv_adc.h"
#include "motor_drv_pwm.h"
#include "motor_drv_sdm.h"
#if defined(HPMSOC_HAS_HPMSDK_QEIV2)
#include "hpm_qeiv2_drv.h"
#endif
#endif

#define MOTOR_IPC_INVALID_ID(m) ((m) >= MOTOR_IPC_MAX_MOTORS)

#ifdef CORE1_BUILD
volatile uint8_t g_motor_ipc_cycle_flag = 0U;
static uint32_t s_last_ecat_app_count, s_last_ecat_pdo_count;
static uint32_t s_commanded_enable_mask;

/* Core1-local feedback scratch.  These used to live in the shared block, but
 * Core0 never read them: motor_ipc_shm_get_speed/get_position() take the
 * coherent monitor_fb ping-pong snapshot instead.  Keeping them off the shared
 * region removes a second, unsynchronised copy of the same information.
 * Core1 本地反馈暂存。原先放在共享区，但 Core0 从不读取：motor_ipc_shm_get_speed/get_position() 走的是 monitor_fb 乒乓快照。移出共享区可去掉同一信息的第二份无同步副本。 */
static float s_actual_speed[MOTOR_AXIS_CAPACITY];
static float s_actual_position[MOTOR_AXIS_CAPACITY];
#endif

/* Staged Core0 command image.  It is written by the CiA402 set_* helpers, which
 * the EtherCAT synchronisation ISR reaches through PDO_OutputMapping(), and it
 * is copied out by motor_ipc_shm_publish_commands(), which also runs from the
 * Core0 main loop (motor_monitor_proxy_service).  Hence volatile, and hence the
 * publish path must keep one writer at a time.
 * 暂存的 Core0 命令镜像。写入方是 CiA402 的 set_* 辅助函数（EtherCAT 同步中断经 PDO_OutputMapping 到达），拷贝方 motor_ipc_shm_publish_commands() 也会从 Core0 主循环调用（motor_monitor_proxy_service）。故需要 volatile，发布路径也必须保证同一时刻只有一个写入方。 */
static volatile motor_ipc_command_t s_command_stage;

/* Core0 owns this compact real-time staging image.  It is intentionally
 * separate from s_command_stage, whose Monitor configuration makes it too
 * large and too slow for the ADC ISR control hand-off. */
static volatile motor_ipc_rt_command_t s_rt_command_stage;
static uint32_t s_rt_cmd_write_slot;
#ifndef CORE1_BUILD
static motor_ipc_rt_feedback_t s_rt_feedback_cache;
static uint32_t s_rt_feedback_seen_sequence;
static uint32_t s_fault_seen_count;
#endif


/* Nest-safe critical section: saves the previous MIE state instead of
 * unconditionally enabling interrupts, so it is equally correct when entered
 * from an ISR.  Bounded work only — a command-image copy or a single PID
 * configuration stage.
 * 嵌套安全的临界区：保存原 MIE 状态而不是无条件开中断，因此在中断上下文中同样正确。仅覆盖有界工作——一次命令镜像拷贝或一次 PID 配置暂存。 */
static uint32_t motor_ipc_critical_enter(void)
{
    uint32_t saved = read_csr(CSR_MSTATUS) & CSR_MSTATUS_MIE_MASK;
    clear_csr(CSR_MSTATUS, CSR_MSTATUS_MIE_MASK);
    MOTOR_IPC_MEM_BARRIER();
    return saved;
}

static void motor_ipc_critical_exit(uint32_t saved)
{
    MOTOR_IPC_MEM_BARRIER();
    if (saved != 0U) {
        set_csr(CSR_MSTATUS, CSR_MSTATUS_MIE_MASK);
    }
}

/* The selected HPM6E RISC-V core is RV32IMAC, so an aligned uint32_t atomic
 * exchange/CAS maps to a bounded hardware AMO.  Never replace these with a
 * local interrupt mask: that only serialises one core and cannot protect a
 * cross-core ownership transition. */
static uint32_t motor_ipc_atomic_load(const volatile uint32_t *p)
{
    return __atomic_load_n((const uint32_t *)p, __ATOMIC_ACQUIRE);
}

static void motor_ipc_atomic_store(volatile uint32_t *p, uint32_t v)
{
    __atomic_store_n((uint32_t *)p, v, __ATOMIC_RELEASE);
}

static bool motor_ipc_atomic_cas(volatile uint32_t *p, uint32_t *expected,
                                 uint32_t desired)
{
    return __atomic_compare_exchange_n((uint32_t *)p, expected, desired,
                                       false, __ATOMIC_ACQ_REL,
                                       __ATOMIC_ACQUIRE);
}

static motor_ipc_shared_t *motor_ipc_shm_ptr(void)
{
    return motor_ipc_shm_get();
}

bool motor_ipc_shm_is_core0_valid(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    MOTOR_IPC_MEM_BARRIER();
    return (shm->protocol_magic == MOTOR_IPC_PROTOCOL_MAGIC) &&
           (shm->protocol_version == MOTOR_IPC_PROTOCOL_VERSION) &&
           (shm->core0_valid != 0U);
}

/* ------------------------- core0 API ------------------------- */

void motor_ipc_shm_init(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    static uint32_t s_boot_epoch;

    /* Invalidate first, then make the entire shared block deterministic.
     * Core1 is held by Core0 during normal start-up, but this ordering is
     * also safe if a debugger leaves an older Core1 running temporarily. */
    shm->protocol_magic = 0U;
    shm->core0_valid = 0U;
    MOTOR_IPC_MEM_BARRIER();
    memset((void *)shm, 0, sizeof(*shm));
    for (uint32_t i = 0U; i < MOTOR_IPC_RT_SLOT_COUNT; i++) {
        shm->rt_cmd[i].state = MOTOR_IPC_SLOT_FREE;
        shm->rt_fb[i].state = MOTOR_IPC_SLOT_FREE;
    }
    MOTOR_IPC_MEM_BARRIER();
    shm->protocol_version = MOTOR_IPC_PROTOCOL_VERSION;
    shm->boot_epoch = ++s_boot_epoch;
    shm->core0_valid = 1U;
    MOTOR_IPC_MEM_BARRIER();
    shm->protocol_magic = MOTOR_IPC_PROTOCOL_MAGIC;
    MOTOR_IPC_MEM_BARRIER();
#ifndef CORE1_BUILD
    /* These are Core0-local images; cast away volatile only for reset. */
    memset((void *)&s_command_stage, 0, sizeof(s_command_stage));
    memset((void *)&s_rt_command_stage, 0, sizeof(s_rt_command_stage));
    memset(&s_rt_feedback_cache, 0, sizeof(s_rt_feedback_cache));
    s_rt_cmd_write_slot = 0U;
    s_rt_feedback_seen_sequence = 0U;
    s_fault_seen_count = 0U;
#endif
}

void motor_ipc_shm_wait_for_ready(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();

    while (!motor_ipc_shm_is_core0_valid() || shm->core1_ready == 0U) {
        MOTOR_IPC_MEM_BARRIER();
    }
    MOTOR_IPC_MEM_BARRIER();
}

void motor_ipc_shm_set_speed(uint8_t motor_id, float speed)
{
    if (MOTOR_IPC_INVALID_ID(motor_id)) {
        return;
    }

    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    s_command_stage.target_speed[motor_id] = speed;
    s_rt_command_stage.target_speed[motor_id] = speed;
    shm->target_speed[motor_id] = speed;
    MOTOR_IPC_MEM_BARRIER();
}

void motor_ipc_shm_set_position(uint8_t motor_id, int32_t position)
{
    if (MOTOR_IPC_INVALID_ID(motor_id)) {
        return;
    }

    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    s_command_stage.target_position[motor_id] = (float)position;
    s_rt_command_stage.target_position[motor_id] = position;
    shm->target_position[motor_id] = (float)position;
    MOTOR_IPC_MEM_BARRIER();
}

void motor_ipc_shm_set_speed_enable(uint8_t motor_id, bool enable)
{
    if (MOTOR_IPC_INVALID_ID(motor_id)) {
        return;
    }

    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    s_command_stage.target_speed_enable[motor_id] = enable ? 1U : 0U;
    s_rt_command_stage.target_speed_enable[motor_id] = enable ? 1U : 0U;
    shm->target_speed_enable[motor_id] = enable ? 1U : 0U;
    MOTOR_IPC_MEM_BARRIER();
}

void motor_ipc_shm_set_position_enable(uint8_t motor_id, bool enable)
{
    if (MOTOR_IPC_INVALID_ID(motor_id)) {
        return;
    }

    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    s_command_stage.target_position_enable[motor_id] = enable ? 1U : 0U;
    s_rt_command_stage.target_position_enable[motor_id] = enable ? 1U : 0U;
    shm->target_position_enable[motor_id] = enable ? 1U : 0U;
    MOTOR_IPC_MEM_BARRIER();
}

void motor_ipc_shm_set_loop_mode(uint8_t motor_id, bool position_mode)
{
    if (MOTOR_IPC_INVALID_ID(motor_id)) {
        return;
    }

    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    uint32_t speed_en = position_mode ? 0U : 1U;
    uint32_t pos_en   = position_mode ? 1U : 0U;

    /* Same reasoning as motor_ipc_shm_publish_commands(): this is reached from
     * the EtherCAT ISR and from the Core0 main loop, so the mutually exclusive
     * pair must be updated as one critical section.  Publishing only half of it
     * leaves core1 with both loops off (axis freezes) or both on (wrong loop).
     * ;同 publish_commands：中断与主循环两个写入方，这一对必须整体更新。 */
    uint32_t saved = motor_ipc_critical_enter();
    s_command_stage.target_speed_enable[motor_id]    = speed_en;
    s_command_stage.target_position_enable[motor_id] = pos_en;
    s_rt_command_stage.target_speed_enable[motor_id]    = speed_en;
    s_rt_command_stage.target_position_enable[motor_id] = pos_en;
    shm->target_speed_enable[motor_id]               = speed_en;
    shm->target_position_enable[motor_id]            = pos_en;
    MOTOR_IPC_MEM_BARRIER();
    motor_ipc_critical_exit(saved);
}

void motor_ipc_shm_set_loop_disabled(uint8_t motor_id)
{
    if (MOTOR_IPC_INVALID_ID(motor_id)) {
        return;
    }

    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();

    /* Clear the mutually exclusive pair as one critical section, for the same
     * reason as motor_ipc_shm_set_loop_mode(): motor_disable() is reached from
     * the Core0 main loop while the set_* helpers run in the EtherCAT ISR, so
     * two separate stores could be published as a torn pair.
     * ;与 set_loop_mode 同理，在同一个临界区内整体清掉这一对互斥标志：
     * ;motor_disable() 来自 Core0 主循环，而 set_* 辅助函数运行于 EtherCAT 中断，
     * ;分两次写可能发布出撕裂的一对。 */
    uint32_t saved = motor_ipc_critical_enter();
    s_command_stage.target_speed_enable[motor_id]    = 0U;
    s_command_stage.target_position_enable[motor_id] = 0U;
    s_rt_command_stage.target_speed_enable[motor_id]    = 0U;
    s_rt_command_stage.target_position_enable[motor_id] = 0U;
    shm->target_speed_enable[motor_id]               = 0U;
    shm->target_position_enable[motor_id]            = 0U;
    MOTOR_IPC_MEM_BARRIER();
    motor_ipc_critical_exit(saved);
}

uint8_t motor_ipc_shm_get_loop_mode(uint8_t motor_id)
{
    uint32_t speed_en;
    uint32_t pos_en;
    uint32_t saved;
    motor_ipc_shared_t *shm;

    if (MOTOR_IPC_INVALID_ID(motor_id)) {
        return MOTOR_IPC_LOOP_INVALID;
    }

    shm = motor_ipc_shm_ptr();

    /* Read the pair inside the writers' critical section: two independent reads
     * could themselves observe the tear they are meant to detect.
     * ;在写入方的临界区内读取这一对标志：两次独立读取本身就可能读到它要检测的那个
     * ;撕裂状态。 */
    saved    = motor_ipc_critical_enter();
    speed_en = shm->target_speed_enable[motor_id];
    pos_en   = shm->target_position_enable[motor_id];
    motor_ipc_critical_exit(saved);

    if (speed_en && pos_en) {
        return MOTOR_IPC_LOOP_BOTH_ON;      /* torn: core1 runs the wrong loop */
    }
    if (!speed_en && !pos_en) {
        return MOTOR_IPC_LOOP_BOTH_OFF;     /* torn: core1 runs no loop at all */
    }

    return pos_en ? MOTOR_IPC_LOOP_POSITION : MOTOR_IPC_LOOP_SPEED;
}

void motor_ipc_shm_set_motor_enable(uint8_t motor_id, bool enable)
{
    if (MOTOR_IPC_INVALID_ID(motor_id)) {
        return;
    }

    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    s_command_stage.motor_enable[motor_id] = enable ? 1U : 0U;
    s_rt_command_stage.motor_enable[motor_id] = enable ? 1U : 0U;
    shm->motor_enable[motor_id] = enable ? 1U : 0U;
    MOTOR_IPC_MEM_BARRIER();
}

void motor_ipc_shm_set_monitor_cfg(uint8_t motor_id, const monitor_motor_cfg_t *cfg)
{
    if (MOTOR_IPC_INVALID_ID(motor_id) || cfg == NULL) {
        return;
    }
    /* A multi-field struct stage.  The EtherCAT ISR may publish concurrently
     * from motor_shim, so guard against it copying a half-updated record.
     * This call comes from the Core0 main loop and is not in the PDO path.
     * 多字段结构体暂存。EtherCAT 中断可能正从 motor_shim 侧发布，需防止它拷到半更新的记录。本调用来自 Core0 主循环，不在 PDO 路径上。 */
    uint32_t saved = motor_ipc_critical_enter();
    s_command_stage.monitor_cfg[motor_id] = *cfg;
    s_command_stage.monitor_cfg_sequence[motor_id]++;
    motor_ipc_critical_exit(saved);
}

static void motor_ipc_publish_legacy_command_locked(motor_ipc_shared_t *shm)
{
    uint32_t next = shm->cmd_seq + 1U;
    shm->cmd[(next & 1U)] = s_command_stage;
    MOTOR_IPC_MEM_BARRIER();
    shm->cmd_seq = next;
}

void motor_ipc_shm_publish_monitor_config(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    uint32_t saved = motor_ipc_critical_enter();
    motor_ipc_publish_legacy_command_locked(shm);
    motor_ipc_critical_exit(saved);
}

void motor_ipc_shm_publish_commands(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    /* One writer at a time: APPL_Application is the normal producer, while
     * Monitor configuration can independently publish its low-rate image. */
    uint32_t saved = motor_ipc_critical_enter();
    motor_ipc_publish_legacy_command_locked(shm);

    /* Publish a compact latest-value frame for the ADC ISR.  The current
     * write slot is always FREE.  If Core1 has not consumed intermediate
     * frames, reclaim only an older READY frame; it can never be READING, so
     * no consumer copy can be overwritten. */
    uint32_t slot = s_rt_cmd_write_slot;
    if (slot >= MOTOR_IPC_RT_SLOT_COUNT ||
        motor_ipc_atomic_load(&shm->rt_cmd[slot].state) != MOTOR_IPC_SLOT_FREE) {
        /* This can only happen after memory corruption or an unexpected Core1
         * reset.  Refuse to overwrite an owned slot; the next valid Core0
         * boot reinitialises the mailbox protocol. */
        shm->rt_cmd_drop_count++;
        motor_ipc_critical_exit(saved);
        return;
    }
    motor_ipc_rt_command_slot_t *dst = (motor_ipc_rt_command_slot_t *)&shm->rt_cmd[slot];
    s_rt_command_stage.sequence = shm->rt_cmd_publish_sequence + 1U;
    dst->value = s_rt_command_stage;
    MOTOR_IPC_MEM_BARRIER();
    motor_ipc_atomic_store(&dst->state, MOTOR_IPC_SLOT_READY);
    shm->rt_cmd_publish_sequence = s_rt_command_stage.sequence;

    bool found = false;
    for (uint32_t i = 0U; i < MOTOR_IPC_RT_SLOT_COUNT; i++) {
        if (i != slot && motor_ipc_atomic_load(&shm->rt_cmd[i].state) == MOTOR_IPC_SLOT_FREE) {
            s_rt_cmd_write_slot = i;
            found = true;
            break;
        }
    }
    if (!found) {
        for (uint32_t i = 0U; i < MOTOR_IPC_RT_SLOT_COUNT; i++) {
            uint32_t expected = MOTOR_IPC_SLOT_READY;
            if (i != slot && motor_ipc_atomic_cas(&shm->rt_cmd[i].state,
                                                   &expected, MOTOR_IPC_SLOT_FREE)) {
                s_rt_cmd_write_slot = i;
                shm->rt_cmd_drop_count++;
                found = true;
                break;
            }
        }
    }
    /* With three slots, a single producer and a single consumer, a free or
     * reclaimable READY slot must always exist.  Mark the writer unusable
     * rather than ever overwriting an owned slot if that invariant is broken. */
    if (!found) {
        shm->rt_cmd_drop_count++;
        s_rt_cmd_write_slot = MOTOR_IPC_RT_SLOT_COUNT;
    }
    motor_ipc_critical_exit(saved);
}


#ifndef CORE1_BUILD
float motor_ipc_shm_get_speed(uint8_t motor_id)
{
    if (MOTOR_IPC_INVALID_ID(motor_id)) {
        return 0.0f;
    }

    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    uint32_t best = MOTOR_IPC_RT_SLOT_COUNT;
    uint32_t best_seq = s_rt_feedback_seen_sequence;
    for (uint32_t i = 0U; i < MOTOR_IPC_RT_SLOT_COUNT; i++) {
        if (motor_ipc_atomic_load(&shm->rt_fb[i].state) == MOTOR_IPC_SLOT_READY) {
            uint32_t seq = shm->rt_fb[i].value.sequence;
            if ((int32_t)(seq - s_rt_feedback_seen_sequence) > 0 &&
                (best == MOTOR_IPC_RT_SLOT_COUNT || (int32_t)(seq - best_seq) > 0)) {
                best = i;
                best_seq = seq;
            }
        }
    }
    if (best != MOTOR_IPC_RT_SLOT_COUNT) {
        uint32_t expected = MOTOR_IPC_SLOT_READY;
        if (motor_ipc_atomic_cas(&shm->rt_fb[best].state, &expected,
                                 MOTOR_IPC_SLOT_READING)) {
            s_rt_feedback_cache = shm->rt_fb[best].value;
            MOTOR_IPC_MEM_BARRIER();
            motor_ipc_atomic_store(&shm->rt_fb[best].state, MOTOR_IPC_SLOT_FREE);
            s_rt_feedback_seen_sequence = s_rt_feedback_cache.sequence;
            shm->rt_fb_consumed_sequence = s_rt_feedback_seen_sequence;
        }
    }
    return s_rt_feedback_cache.actual_speed[motor_id];
}

float motor_ipc_shm_get_position(uint8_t motor_id)
{
    if (MOTOR_IPC_INVALID_ID(motor_id)) {
        return 0.0f;
    }

    /* get_speed() also performs the bounded mailbox refresh.  Keeping a
     * cached whole frame makes each of the four PDO getters consistent. */
    (void)motor_ipc_shm_get_speed(motor_id);
    return s_rt_feedback_cache.actual_position[motor_id];
}

bool motor_ipc_shm_fault_take(motor_ipc_fault_snapshot_t *out)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();

    if (out == NULL || shm->fault.latched == 0U || s_fault_seen_count != 0U) {
        return false;
    }
    *out = shm->fault;
    MOTOR_IPC_MEM_BARRIER();
    s_fault_seen_count = 1U;
    return true;
}
#endif /* !CORE1_BUILD */

/* ------------------------- core1 API ------------------------- */

#ifdef CORE1_BUILD


static void monitor_pid_from_core(volatile monitor_pid_cfg_t *dst,
                                  const mcl_control_pid_cfg_t *src)
{
    dst->kp = src->kp;
    dst->ki = src->ki;
    dst->kd = src->kd;
    dst->integral_max = src->integral_max;
    dst->integral_min = src->integral_min;
    dst->output_max = src->output_max;
    dst->output_min = src->output_min;
}

static void monitor_pid_to_core(mcl_control_pid_cfg_t *dst,
                                const volatile monitor_pid_cfg_t *src)
{
    dst->kp = src->kp;
    dst->ki = src->ki;
    dst->kd = src->kd;
    dst->integral_max = src->integral_max;
    dst->integral_min = src->integral_min;
    dst->output_max = src->output_max;
    dst->output_min = src->output_min;
}

static void monitor_apply_cfg(motor_t *motor,
                              const volatile monitor_motor_cfg_t *cfg)
{
    /* PID cfg is consumed by the ADC FOC ISR. Apply all fields atomically
     * with respect to that ISR; this is a short, bounded critical section. */
    disable_global_irq(CSR_MSTATUS_MIE_MASK);
    monitor_pid_to_core(&motor->cfg.control.currentd_pid_cfg.cfg,
                        &cfg->control.currentd_pid_cfg);
    monitor_pid_to_core(&motor->cfg.control.currentq_pid_cfg.cfg,
                        &cfg->control.currentq_pid_cfg);
    monitor_pid_to_core(&motor->cfg.control.speed_pid_cfg.cfg,
                        &cfg->control.speed_pid_cfg);
    monitor_pid_to_core(&motor->cfg.control.position_pid_cfg.cfg,
                        &cfg->control.position_pid_cfg);
    enable_global_irq(CSR_MSTATUS_MIE_MASK);
}

static void monitor_publish_status(volatile monitor_motor_t *dst,
                                   const motor_t *motor, motor_id_t motor_id,
                                   uint32_t isr_count, float actual_position)
{
    dst->actual_speed = motor->encoder.result.speed / MCL_2PI;
    dst->actual_position = actual_position;
    dst->exec_iq = motor->loop.exec_ref.iq;
    dst->exec_speed = motor->loop.exec_ref.speed;
    dst->speed_pid_integral = motor->cfg.control.speed_pid_cfg.integral;
    dst->encoder_theta = motor->encoder.result.theta;
    dst->mode = (uint32_t)get_motor_mode(motor_id);
    dst->enabled = (uint32_t)get_motor_enabled(motor_id);
    dst->loop_enable = (uint32_t)motor->loop.enable;
    dst->ref_speed_enable = (uint32_t)motor->loop.ref_speed.enable;
    dst->ref_speed_value = motor->loop.ref_speed.value;
    dst->foc_loop_status = (uint32_t)motor->loop.status;
    dst->foc_encoder_status = (uint32_t)motor->encoder.status;
    dst->foc_analog_status = (uint32_t)motor->analog.status;
    dst->foc_drivers_status = (uint32_t)motor->drivers.status;
    dst->foc_fault_triggered = (uint32_t)motor_foc_get_fault_triggered(motor_id);
    dst->foc_fault_count = motor_foc_get_fault_count(motor_id);
    dst->isr_count = isr_count;
    monitor_pid_from_core(&dst->cfg.control.currentd_pid_cfg,
                          &motor->cfg.control.currentd_pid_cfg.cfg);
    monitor_pid_from_core(&dst->cfg.control.currentq_pid_cfg,
                          &motor->cfg.control.currentq_pid_cfg.cfg);
    monitor_pid_from_core(&dst->cfg.control.speed_pid_cfg,
                          &motor->cfg.control.speed_pid_cfg.cfg);
    monitor_pid_from_core(&dst->cfg.control.position_pid_cfg,
                          &motor->cfg.control.position_pid_cfg.cfg);
    MOTOR_IPC_MEM_BARRIER();
    dst->update_sequence++;
    dst->valid = 1U;
}

void motor_ipc_shm_core1_init(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();

    /* Core0 owns clearing the shared block.  Never memset it here: doing so
     * can erase a Core0 command that arrived between Core1 reset and ready. */
    while (!motor_ipc_shm_is_core0_valid()) {
        MOTOR_IPC_MEM_BARRIER();
    }
    shm->core1_ready = 0U;
    MOTOR_IPC_MEM_BARRIER();
}

void motor_ipc_shm_signal_ready(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();

    if (!motor_ipc_shm_is_core0_valid()) {
        return;
    }
    MOTOR_IPC_MEM_BARRIER();
    shm->core1_ready = 1U;
    MOTOR_IPC_MEM_BARRIER();
}

static void motor_ipc_latch_core1_fault(motor_ipc_shared_t *shm,
                                        motor_ipc_fault_code_t code,
                                        uint32_t detail)
{
    uint32_t mask = 0U;

    for (uint32_t i = 0U; i < MOTOR_IPC_MAX_MOTORS; i++) {
        if (motor_foc_get_fault_triggered((motor_id_t)i)) {
            mask |= (1U << i);
        }
    }

    shm->fault.count++;
    if (shm->fault.latched == 0U) {
        shm->fault.code = (uint32_t)code;
        shm->fault.detail = detail;
        shm->fault.adc_1ms_tick = shm->adc_1ms_tick;
        shm->fault.core1_rt_sequence = shm->core1_rt_sequence;
        shm->fault.core0_cmd_sequence = shm->rt_cmd_publish_sequence;
        shm->fault.core1_cmd_sequence = shm->rt_cmd_consumed_sequence;
        shm->fault.feedback_sequence = shm->rt_fb_publish_sequence;
        shm->fault.foc_fault_mask = mask;
        shm->fault.ecat_app_count = shm->ecat_app_count;
        shm->fault.ecat_pdo_count = shm->ecat_pdo_count;
        shm->fault.ecat_app_gap = shm->fault.ecat_app_count - s_last_ecat_app_count;
        shm->fault.ecat_pdo_gap = shm->fault.ecat_pdo_count - s_last_ecat_pdo_count;
        shm->fault.ecat_state = shm->ecat_state;
        shm->fault.ecat_sync_flags = shm->ecat_sync_flags;
        shm->fault.cmd_drop_count = shm->rt_cmd_drop_count;
        shm->fault.commanded_enable_mask = s_commanded_enable_mask;
        PWMV2_Type *const pwm_diag[MOTOR_AXIS_CAPACITY] = {HPM_PWM0, HPM_PWM1, HPM_PWM2, HPM_PWM3};
        for (uint32_t i = 0U; i < MOTOR_AXIS_COUNT; i++) {
            shm->fault.pwm_fault_channels[i] =
                PWMV2_IRQ_STS_FAULT_IRQ_STS_FAULT_GET(pwm_diag[i]->IRQ_STS_FAULT);
            shm->fault.pwm_force_channels[i] = PWMV2_GLB_CTRL_SW_FORCE_GET(pwm_diag[i]->GLB_CTRL);
        }
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
        shm->fault.shutdown_reason = g_rs485_shutdown_reason;
        shm->fault.feedback_cycle = g_rs485_shutdown_cycle;
#endif
        for (uint32_t i = 0U; i < MOTOR_IPC_RT_SLOT_COUNT; i++) {
            shm->fault.cmd_slot_states |= motor_ipc_atomic_load(&shm->rt_cmd[i].state) << (i * 4U);
        }
        if (code == MOTOR_IPC_FAULT_FOC && detail < MOTOR_IPC_MAX_MOTORS) {
            motor_t *const motors[MOTOR_AXIS_CAPACITY] = {&motor0, &motor1, &motor2, &motor3};
            motor_t *motor = motors[detail];
            shm->fault.loop_status = motor->loop.status;
            shm->fault.encoder_status = motor->encoder.status;
            shm->fault.analog_status = motor->analog.status;
            shm->fault.driver_status = motor->drivers.status;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
            shm->fault.shutdown_reason = g_rs485_shutdown_reason;
#endif
#if MOTOR_CURRENT_ALL_SDM
            volatile motor_feedback_fault_diag_t *diag = &g_motor_feedback_fault_diag[detail];
            if (diag->latched) {
                MOTOR_IPC_MEM_BARRIER();
                shm->fault.feedback_source = diag->source;
                shm->fault.feedback_cycle = diag->cycle;
                shm->fault.pwm_irq = diag->pwm_irq;
                shm->fault.sdm_fault = diag->sdm_fault;
                shm->fault.adc_valid = diag->adc_valid;
                shm->fault.adc_u_ma = diag->adc_u_ma;
                shm->fault.adc_v_ma = diag->adc_v_ma;
            }
            if (g_sdm_cycle_fault_diag.latched) {
                MOTOR_IPC_MEM_BARRIER();
                volatile sdm_cycle_fault_diag_t *sd = &g_sdm_cycle_fault_diag;
                shm->fault.sdm_bad_mask = sd->bad_mask;
                shm->fault.sdm_gap_ticks = sd->begin_tick - sd->previous_begin_tick;
                shm->fault.sdm_capture_ticks = sd->read_end[7] - sd->begin_tick;
                shm->fault.sdm_check_ticks = sd->end_tick - sd->begin_tick;
                shm->fault.previous_isr_ticks = sd->previous_isr_ticks;
                shm->fault.previous_ipc_ticks = sd->previous_ipc_ticks;
                for (uint32_t ch = 0U; ch < 8U; ch++) {
                    shm->fault.sdm_count[ch] = sd->fifo_count[ch];
                    shm->fault.sdm_status[ch] = sd->status_before[ch];
                    shm->fault.sdm_read_ticks[ch] = sd->read_begin[ch] - sd->begin_tick;
                }
            }
#endif
        }
        MOTOR_IPC_MEM_BARRIER();
        shm->fault.latched = 1U;
        MOTOR_IPC_MEM_BARRIER();
    }
}

static bool motor_ipc_rt_take_command(motor_ipc_shared_t *shm,
                                      motor_ipc_rt_command_t *out)
{
    static uint32_t seen_sequence;
    uint32_t best = MOTOR_IPC_RT_SLOT_COUNT;
    uint32_t best_seq = seen_sequence;

    for (uint32_t i = 0U; i < MOTOR_IPC_RT_SLOT_COUNT; i++) {
        if (motor_ipc_atomic_load(&shm->rt_cmd[i].state) == MOTOR_IPC_SLOT_READY) {
            uint32_t seq = shm->rt_cmd[i].value.sequence;
            if ((int32_t)(seq - best_seq) > 0 &&
                (best == MOTOR_IPC_RT_SLOT_COUNT || (int32_t)(seq - best_seq) > 0)) {
                best = i;
                best_seq = seq;
            }
        }
    }
    if (best == MOTOR_IPC_RT_SLOT_COUNT) {
        return false;
    }

    uint32_t expected = MOTOR_IPC_SLOT_READY;
    if (!motor_ipc_atomic_cas(&shm->rt_cmd[best].state, &expected,
                              MOTOR_IPC_SLOT_READING)) {
        return false;
    }
    *out = shm->rt_cmd[best].value;
    MOTOR_IPC_MEM_BARRIER();
    motor_ipc_atomic_store(&shm->rt_cmd[best].state, MOTOR_IPC_SLOT_FREE);
    seen_sequence = out->sequence;
    shm->rt_cmd_consumed_sequence = seen_sequence;
    return true;
}

static void motor_ipc_rt_apply_command(const motor_ipc_rt_command_t *command)
{
    for (uint32_t i = 0U; i < MOTOR_IPC_MAX_MOTORS; i++) {
        uint32_t motor_en = command->motor_enable[i];
        uint32_t speed_en = command->target_speed_enable[i];
        uint32_t pos_en = command->target_position_enable[i];

        set_motor_enable((motor_id_t)i, motor_en != 0U);
        if (motor_en == 0U) {
            continue;
        }
        if (speed_en != 0U) {
            set_motor_speed((motor_id_t)i, command->target_speed[i]);
        } else if (pos_en != 0U) {
            set_motor_position_user_units((motor_id_t)i, command->target_position[i]);
        } else {
            set_motor_speed((motor_id_t)i, 0.0f);
        }
    }
}

#if (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) && (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
static float motor_ipc_rs485_feedback_speed(uint32_t axis)
{
    /* Average displacement over real FOC time, not a sparsely sampled
     * instantaneous speed. Kept separate from the qualified inner loop. */
    typedef struct {
        int64_t position[BLDC_FOC_RS485_FEEDBACK_SPEED_WINDOW_MS];
        uint32_t cycle[BLDC_FOC_RS485_FEEDBACK_SPEED_WINDOW_MS];
        uint32_t count, next;
    } speed_history_t;
    static speed_history_t history[MOTOR_AXIS_CAPACITY];
    speed_history_t *h = &history[axis];
    int64_t position;
    float direction;
    if (!motor_sei_dma_chain_get_position_count(g_rs485_channel_for_axis[axis], &position, &direction)) {
        h->count = h->next = 0U;
        return 0.0f;
    }
    uint32_t current_cycle = isr_count_motor0;
    uint32_t anchor = h->count < BLDC_FOC_RS485_FEEDBACK_SPEED_WINDOW_MS ? 0U : h->next;
    float speed = 0.0f;
    if (h->count != 0U) {
        uint32_t elapsed = current_cycle - h->cycle[anchor];
        if (elapsed != 0U && elapsed <= PWM_FREQUENCY / 10U) {
            /* 64-bit displacement before narrowing; mechanical zero cannot
             * create a velocity pulse and there is no 16384-turn wrap. */
            int64_t delta = position - h->position[anchor];
            speed = (float)delta * (direction * BLDC_FOC_COMMAND_DIRECTION * PWM_FREQUENCY) /
                ((float)elapsed * SEI_SINGLE_TURN_RESOLUTION);
        } else {
            h->count = h->next = 0U;
        }
    }
    if (!isfinite(speed) || fabsf(speed) > (float)BLDC_FOC_MOTOR_MAX_RPM / 50.0f) {
        /* Rebase on a coordinate reset/outlier; never report its offset as
         * physical speed. Encoder validity protection remains independent. */
        h->count = h->next = 0U; speed = 0.0f;
    }
    h->position[h->next] = position; h->cycle[h->next] = current_cycle;
    h->next = (h->next + 1U) % BLDC_FOC_RS485_FEEDBACK_SPEED_WINDOW_MS;
    if (h->count < BLDC_FOC_RS485_FEEDBACK_SPEED_WINDOW_MS) h->count++;
    return speed;
}
#endif

static void motor_ipc_rt_publish_feedback(motor_ipc_shared_t *shm)
{
    static uint32_t write_slot;
    if (write_slot >= MOTOR_IPC_RT_SLOT_COUNT ||
        motor_ipc_atomic_load(&shm->rt_fb[write_slot].state) != MOTOR_IPC_SLOT_FREE) {
        shm->rt_fb_drop_count++;
        return;
    }
    motor_ipc_rt_feedback_slot_t *dst = (motor_ipc_rt_feedback_slot_t *)&shm->rt_fb[write_slot];
#if !((BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) && (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN))
    float theta;
    dst->value.actual_speed[0] = motor0.encoder.result.speed * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI;
    dst->value.actual_speed[1] = motor1.encoder.result.speed * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI;
    dst->value.actual_speed[2] = motor2.encoder.result.speed * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI;
    dst->value.actual_speed[3] = motor3.encoder.result.speed * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI;
    hpm_mcl_encoder_get_absolute_theta(&motor0.encoder, &theta);
    dst->value.actual_position[0] = theta * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI * MOTOR_IPC_POS_UNITS_PER_REV;
    hpm_mcl_encoder_get_absolute_theta(&motor1.encoder, &theta);
    dst->value.actual_position[1] = theta * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI * MOTOR_IPC_POS_UNITS_PER_REV;
    hpm_mcl_encoder_get_absolute_theta(&motor2.encoder, &theta);
    dst->value.actual_position[2] = theta * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI * MOTOR_IPC_POS_UNITS_PER_REV;
    hpm_mcl_encoder_get_absolute_theta(&motor3.encoder, &theta);
    dst->value.actual_position[3] = theta * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI * MOTOR_IPC_POS_UNITS_PER_REV;
#else
    /* Do not evaluate four legacy absolute-theta callbacks only to overwrite
     * them. This is the precise integer RS485 feedback path. */
    for (uint32_t axis = 0U; axis < MOTOR_IPC_MAX_MOTORS; axis++) {
        dst->value.actual_speed[axis] = motor_ipc_rs485_feedback_speed(axis);
        int64_t relative;
        if (motor_rs485_relative_counts((motor_id_t)axis, &relative)) {
            s_actual_position[axis] = (float)((double)relative *
                MOTOR_IPC_POS_UNITS_PER_REV / SEI_SINGLE_TURN_RESOLUTION);
        }
        dst->value.actual_position[axis] = s_actual_position[axis];
    }
#endif
    dst->value.motor_isr_count[0] = isr_count_motor0;
    dst->value.motor_isr_count[1] = isr_count_motor1;
    dst->value.motor_isr_count[2] = isr_count_motor2;
    dst->value.motor_isr_count[3] = isr_count_motor3;
    dst->value.sequence = shm->rt_fb_publish_sequence + 1U;
    MOTOR_IPC_MEM_BARRIER();
    motor_ipc_atomic_store(&dst->state, MOTOR_IPC_SLOT_READY);
    shm->rt_fb_publish_sequence = dst->value.sequence;

    bool found = false;
    for (uint32_t i = 0U; i < MOTOR_IPC_RT_SLOT_COUNT; i++) {
        if (i != write_slot && motor_ipc_atomic_load(&shm->rt_fb[i].state) == MOTOR_IPC_SLOT_FREE) {
            write_slot = i;
            found = true;
            break;
        }
    }
    if (!found) {
        for (uint32_t i = 0U; i < MOTOR_IPC_RT_SLOT_COUNT; i++) {
            uint32_t expected = MOTOR_IPC_SLOT_READY;
            if (i != write_slot && motor_ipc_atomic_cas(&shm->rt_fb[i].state,
                                                         &expected, MOTOR_IPC_SLOT_FREE)) {
                write_slot = i;
                shm->rt_fb_drop_count++;
                found = true;
                break;
            }
        }
    }
    if (!found) {
        shm->rt_fb_drop_count++;
        write_slot = MOTOR_IPC_RT_SLOT_COUNT;
    }
}

#if MOTOR_STANDALONE_TEST_ENABLE
#if BLDC_FOC_MOTOR_PROFILE != BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#error "Standalone fixture requires RS485 feedback"
#endif
/* One shot, 24 s total. No host command is consumed. All normal FOC,
 * encoder/current/hardware protection remains active. The current ISR owns
 * this sequencer, so stopping does not depend on debugger/host lifetime.
 * csv_start[] is reserved production space used only for bench evidence. */
static bool motor_standalone_command(motor_ipc_shared_t *shm, motor_ipc_rt_command_t *cmd)
{
    static bool started, failed, finished;
    static uint32_t start_ms;
    memset(cmd, 0, sizeof(*cmd));
    if (!started) { start_ms = shm->adc_1ms_tick; started = true; }
    uint32_t elapsed = shm->adc_1ms_tick - start_ms;
    if (elapsed >= 24000U) finished = true;
#if !MOTOR_STANDALONE_TEST_MOTION_ENABLE
    memcpy((void *)&shm->csv_start[0], (const void *)&g_sdm_pwm_cycle_stats, sizeof(g_sdm_pwm_cycle_stats));
    memcpy((char *)&shm->csv_start[0] + sizeof(g_sdm_pwm_cycle_stats),
           (const void *)&g_sdm_control_irq_diag, sizeof(g_sdm_control_irq_diag));
    return true; /* Diagnostic fixture always sends disabled commands. */
#endif
    if (elapsed < 100U) return true; /* Allow first feedback publication. */
    if (shm->axis_fault_mask || shm->fault.latched || !shm->runtime_startup_ready ||
        shm->runtime_alignment_mask != MOTOR_ALL_AXIS_MASK || shm->runtime_shutdown ||
        shm->board_health_trip_mask || shm->ocp_fault_latched_mask) failed = true;
    for (uint32_t a = 0; a < MOTOR_AXIS_COUNT; ++a) {
        if ((s_commanded_enable_mask & (1U << a)) && !get_motor_enabled((motor_id_t)a)) failed = true;
        volatile typeof(shm->csv_start[0]) *d = &shm->csv_start[a];
        int64_t counts;
        float pos = 0.0f;
        if (motor_rs485_relative_counts((motor_id_t)a, &counts))
            pos = (float)((double)counts / SEI_SINGLE_TURN_RESOLUTION);
        else failed = true;
        d->sequence++; d->ms = elapsed;
        d->rx = g_sdm_control_irq_diag.interrupts;
        d->ok = g_sdm_control_irq_diag.completed;
        d->reject = g_sdm_control_irq_diag.deadline_fallbacks;
        d->peak_ms = get_motor_enabled((motor_id_t)a) ? 1U : 0U;
        uint32_t base = a * 6000U;
        if (elapsed < base + 500U) d->first = pos;
        float delta = fabsf(pos - d->first);
        if (delta > d->act_peak) d->act_peak = delta;
        d->act_end = pos;
        /* Abort on excessive travel; nominal forward excursion <0.8 turn. */
        if (delta > 2.0f) failed = true;
        d->stop = failed ? 2U : (finished || elapsed >= base + 6000U) ? 1U : 0U;
        if (!failed && !finished && elapsed >= base + 500U && elapsed < base + 5500U) {
            uint32_t t = elapsed - base - 500U;
            float speed = 0.0f;
            if (t < 500U) speed = 0.5f * t / 500.0f;
            else if (t < 1500U) speed = 0.5f;
            else if (t < 2000U) speed = 0.5f * (2000U-t) / 500.0f;
            else if (t < 2500U) speed = 0.0f;
            else if (t < 3000U) speed = -0.5f * (t-2500U) / 500.0f;
            else if (t < 4000U) speed = -0.5f;
            else if (t < 4500U) speed = -0.5f * (4500U-t) / 500.0f;
            cmd->motor_enable[a] = 1U;
            cmd->target_speed_enable[a] = 1U;
            cmd->target_speed[a] = speed;
            d->cmd_peak = 0.5f;
        }
        d->sequence++;
    }
    if (failed || finished) {
        memset(cmd, 0, sizeof(*cmd));
        force_all_motor_pwm_off();
    }
    cmd->sequence = elapsed + 1U;
    return true;
}
#endif

/* Same current-front-end diagnostics for QEI and RS485 feedback phases. */
static void motor_ipc_publish_current_status(motor_ipc_shared_t *shm)
{
#if MOTOR_CURRENT_ALL_SDM
    uint32_t sdm_valid = 0U, sdm_ready = 0U;
    for (uint32_t i = 0U; i < MOTOR_IPC_MAX_MOTORS; i++) {
        if (motor_sdm_feedback_valid(i)) sdm_valid |= 1U << i;
        if (motor_sdm_pwm_ready(i)) sdm_ready |= 1U << i;
    }
    shm->runtime_sdm_valid_mask = sdm_valid;
    shm->runtime_sdm_ready_mask = sdm_ready;
#else
    shm->runtime_sdm_valid_mask = 0U;
    shm->runtime_sdm_ready_mask = 0U;
#endif
}

void motor_ipc_shm_rt_tick_isr(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    static bool received_command;
    static uint32_t command_age_ms;
    static bool timeout_latched;
    motor_ipc_rt_command_t command;

    if (!motor_ipc_shm_is_core0_valid() || shm->core1_ready == 0U) {
        return;
    }

#if MOTOR_STANDALONE_TEST_ENABLE
    if (motor_standalone_command(shm, &command)) {
#else
    if (motor_ipc_rt_take_command(shm, &command)) {
#endif
        s_commanded_enable_mask = 0U;
        for (uint32_t i = 0U; i < MOTOR_IPC_MAX_MOTORS; i++) {
            if (command.motor_enable[i] != 0U) s_commanded_enable_mask |= 1U << i;
        }
        motor_ipc_rt_apply_command(&command);
        received_command = true;
        command_age_ms = 0U;
        timeout_latched = false;
        s_last_ecat_app_count = shm->ecat_app_count;
        s_last_ecat_pdo_count = shm->ecat_pdo_count;
    } else if (received_command && s_commanded_enable_mask != 0U) {
        /* PREOP/disabled frames are not motion commands. Only enabled axes
         * need stale-command shutdown, including zero-speed holding axes.
         * Never refresh this watchdog from foreground/communication activity. */
        command_age_ms++;
        if (command_age_ms >= MOTOR_IPC_COMMAND_TIMEOUT_MS && !timeout_latched) {
            /* The ADC ISR is known alive here, so it is the only reliable
             * place to stop a stale non-zero command if Core0 disappears. */
            force_all_motor_pwm_off();
            shm->core1_rt_command_timeout_count++;
            motor_ipc_latch_core1_fault(shm, MOTOR_IPC_FAULT_COMMAND_TIMEOUT,
                                        command_age_ms);
            timeout_latched = true;
        }
    } else {
        command_age_ms = 0U;
    }

    /* Per-axis records/logging carry local FOC faults. The global snapshot is
     * reserved for failures requiring board-wide shutdown. */

#if BLDC_FOC_MOTOR_PROFILE != BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    motor_ipc_rt_publish_feedback(shm);
    /* QEI publishes feedback here rather than in the RS485 feedback phase.
     * Report its actual alignment result to the same diagnostic fields. */
    motor_ipc_publish_current_status(shm);
    shm->runtime_alignment_mask = g_motor_alignment_pass_mask;
    shm->runtime_startup_ready = (motor_axis_ready_mask(MOTOR_ALL_AXIS_MASK,
        g_motor_alignment_pass_mask, shm->axis_fault_mask) != 0U);
#endif
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    if ((g_rs485_shutdown_reason & MOTOR_STOP_CLASS_MASK) == MOTOR_STOP_DMA_CHAIN ||
        (g_rs485_shutdown_reason & MOTOR_STOP_CLASS_MASK) == MOTOR_STOP_ENCODER_STALE) {
        /* DMA error/stale encoder shutdown previously had no IPC fault log. */
        if (shm->fault.latched == 0U) {
            motor_ipc_latch_core1_fault(shm, MOTOR_IPC_FAULT_ENCODER_TRANSPORT,
                                        g_rs485_shutdown_reason);
        }
    }
#endif
    shm->core1_rt_sequence++;
    MOTOR_IPC_MEM_BARRIER();
}

void motor_ipc_shm_rt_feedback_isr(void)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    if (motor_ipc_shm_is_core0_valid() && shm->core1_ready != 0U) {
        /* Still one coherent four-axis snapshot per millisecond. Separate
         * from command application to bound each individual 16 kHz ISR. */
        motor_ipc_rt_publish_feedback(shm);
        /* Status reporting belongs with feedback, not the command/watchdog
         * phase. The actual SDM/PWM/encoder safety checks still run every FOC
         * tick; fault latching remains in the command phase above. */
        shm->runtime_alignment_mask = g_motor_alignment_pass_mask;
        shm->runtime_startup_ready = g_rs485_startup_ready;
        shm->runtime_shutdown = g_rs485_shutdown_reason;
        motor_ipc_publish_current_status(shm);
    }
#endif
}

void motor_ipc_shm_poll(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_ptr();
    /* A failed seqlock read must never trap the foreground loop.  In the
     * normal case the first attempt succeeds; under sustained Core0 publishing
     * we keep the last command that was proven coherent.  Static storage starts
     * as an all-zero image, i.e. all axes disabled, so it is also the safe
     * fallback before the first successful publish. */
    static motor_ipc_command_t last_valid_command;

    if (!motor_ipc_shm_is_core0_valid() || shm->core1_ready == 0U) {
        return;
    }

    /* Take one complete Core0 command generation. Core0 writes only
     * cmd[(cmd_seq + 1U) & 1U] and advances cmd_seq after its fence, so any
     * publish that overlaps this copy is visible as a change of cmd_seq and
     * forces a retry — an interleaving that a 0/1 index would hide.
     * 取一份完整的 Core0 命令。Core0 只写 cmd[(cmd_seq+1)&1] 并在屏障后递增 cmd_seq，因此任何与本拷贝交错的发布都表现为 cmd_seq 变化并触发重试——这是 0/1 索引会掩盖的情况。 */
    motor_ipc_command_t command;
    uint32_t cmd_seq_a;
    uint32_t cmd_seq_b;
    bool command_coherent = false;

    for (uint32_t attempt = 0U; attempt < MOTOR_IPC_SNAPSHOT_MAX_ATTEMPTS; attempt++) {
        cmd_seq_a = shm->cmd_seq;
        MOTOR_IPC_MEM_BARRIER();
        command = shm->cmd[(cmd_seq_a & 1U)];
        MOTOR_IPC_MEM_BARRIER();
        cmd_seq_b = shm->cmd_seq;
        if (cmd_seq_a != cmd_seq_b) {
            shm->core1_cmd_snapshot_retry_count++;
            MOTOR_IPC_MEM_BARRIER();
        } else {
            last_valid_command = command;
            shm->core1_last_consumed_cmd_seq = cmd_seq_b;
            command_coherent = true;
            break;
        }
    }

    if (!command_coherent) {
        command = last_valid_command;
        shm->core1_cmd_snapshot_retry_exhausted++;
        MOTOR_IPC_MEM_BARRIER();
    }

    for (uint32_t i = 0; i < MOTOR_IPC_MAX_MOTORS; i++) {
        MOTOR_IPC_MEM_BARRIER();

        uint32_t monitor_seq = command.monitor_cfg_sequence[i];
        if (monitor_seq != shm->monitor_cfg_applied_sequence[i]) {
            static motor_t *const s_monitor_motor_tbl[MOTOR_AXIS_CAPACITY] = {
                &motor0, &motor1, &motor2, &motor3,
            };
            monitor_apply_cfg(s_monitor_motor_tbl[i], &command.monitor_cfg[i]);
            MOTOR_IPC_MEM_BARRIER();
            shm->monitor_cfg_applied_sequence[i] = monitor_seq;
            MOTOR_IPC_MEM_BARRIER();
        }

        /* Real-time enable/mode/setpoint application is deliberately absent
         * here.  It runs in motor_ipc_shm_rt_tick_isr() at the fixed 1 ms
         * phase of the single four-axis ADC ISR.  This foreground function
         * now owns only low-rate Monitor configuration and diagnostics. */
    }

    /* Update feedback from FOC state.  The encoder result fields are updated
     * by the motor control ISR in core1.
     *
     * Convert internal rad/s and rad into the same user units used by TwinCAT:
     *   speed:     rad/s -> r/s   (divide by 2*pi)
     *   position:  rad     -> user units (divide by 2*pi, multiply by 10000)
     *
     * Use the absolute theta API for position so that multi-revolution counts
     * are accumulated rather than wrapping every 2*pi.
     *
     * These are Core1-local scratch values.  Core0 reads the same quantities
     * from the monitor_fb ping-pong snapshot, so they are deliberately not
     * mirrored into the shared block any more.
     * 以上为 Core1 本地暂存值。Core0 从 monitor_fb 乒乓快照读取同样的量，因此不再镜像到共享区。
     */
    s_actual_speed[0] = motor0.encoder.result.speed * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI;
    s_actual_speed[1] = motor1.encoder.result.speed * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI;
    s_actual_speed[2] = motor2.encoder.result.speed * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI;
    s_actual_speed[3] = motor3.encoder.result.speed * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI;

    float theta;
    hpm_mcl_encoder_get_absolute_theta(&motor0.encoder, &theta);
    s_actual_position[0] = theta * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI * MOTOR_IPC_POS_UNITS_PER_REV;
    hpm_mcl_encoder_get_absolute_theta(&motor1.encoder, &theta);
    s_actual_position[1] = theta * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI * MOTOR_IPC_POS_UNITS_PER_REV;
    hpm_mcl_encoder_get_absolute_theta(&motor2.encoder, &theta);
    s_actual_position[2] = theta * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI * MOTOR_IPC_POS_UNITS_PER_REV;
    hpm_mcl_encoder_get_absolute_theta(&motor3.encoder, &theta);
    s_actual_position[3] = theta * BLDC_FOC_COMMAND_DIRECTION / MCL_2PI * MOTOR_IPC_POS_UNITS_PER_REV;
#if (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) && (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    for (uint32_t axis = 0U; axis < MOTOR_IPC_MAX_MOTORS; axis++) {
        int64_t relative;
        if (motor_rs485_relative_counts((motor_id_t)axis, &relative))
            s_actual_position[axis] = (float)((double)relative * MOTOR_IPC_POS_UNITS_PER_REV /
                                             SEI_SINGLE_TURN_RESOLUTION);
    }
#endif

    /* Diagnostics: write core1 internal state to shared memory (FW15+) */
    static motor_t *const s_motor_tbl[MOTOR_AXIS_CAPACITY] = {
        &motor0, &motor1, &motor2, &motor3,
    };
    static volatile uint32_t *const s_isr_counts[MOTOR_AXIS_CAPACITY] = {
        &isr_count_motor0, &isr_count_motor1,
        &isr_count_motor2, &isr_count_motor3,
    };

    for (uint32_t i = 0; i < MOTOR_IPC_MAX_MOTORS; i++) {
        shm->motor_mode[i] = (uint32_t)get_motor_mode((motor_id_t)i);
        shm->motor_enabled_flag[i] = (uint32_t)get_motor_enabled((motor_id_t)i);

        /* Optional diagnostic only.  It never commands PWM off. */
#if FEATURE_STALL_MONITOR
        float act_spd = s_actual_speed[i];
        float tgt_spd = shm->target_speed[i];
        uint32_t en = shm->motor_enable[i];
        uint32_t spd_en = shm->target_speed_enable[i];
        if (en != 0U && spd_en != 0U &&
            (tgt_spd > 0.5f || tgt_spd < -0.5f) &&
            (act_spd < 0.05f && act_spd > -0.05f)) {
            shm->motor_stall_cycles[i]++;
        } else {
            shm->motor_stall_cycles[i] = 0;
        }
#else
        shm->motor_stall_cycles[i] = 0U;
#endif

        /* FW15: FOC subsystem status (0=ok, 3=fail) */
        motor_t *m = s_motor_tbl[i];
        shm->motor_foc_loop_status[i] = (uint32_t)m->loop.status;
        shm->motor_foc_encoder_status[i] = (uint32_t)m->encoder.status;
        shm->motor_foc_analog_status[i] = (uint32_t)m->analog.status;
        shm->motor_foc_drivers_status[i] = (uint32_t)m->drivers.status;
        shm->motor_foc_fault_triggered[i] = (uint32_t)motor_foc_get_fault_triggered((motor_id_t)i);
        shm->motor_foc_fault_count[i] = motor_foc_get_fault_count((motor_id_t)i);

        /* FW16: FOC loop internal state */
        shm->motor_loop_enable[i] = (uint32_t)m->loop.enable;
        shm->motor_ref_speed_en[i] = (uint32_t)m->loop.ref_speed.enable;
        shm->motor_ref_speed_val[i] = m->loop.ref_speed.value;
        shm->motor_exec_iq[i] = m->loop.exec_ref.iq;
        shm->motor_exec_speed[i] = m->loop.exec_ref.speed;
        shm->motor_spd_pid_int[i] = m->cfg.control.speed_pid_cfg.integral;
        shm->motor_encoder_theta[i] = m->encoder.result.theta;

        /* FW18: ISR execution count and raw encoder position */
        shm->motor_isr_count[i] = *s_isr_counts[i];
        shm->monitor_status[i].qei_phcnt = shm->motor_qei_phcnt[i];
        shm->monitor_status[i].qei_zcnt = shm->motor_qei_zcnt[i];
        monitor_publish_status(&shm->monitor_status[i], m, (motor_id_t)i,
                               *s_isr_counts[i], s_actual_position[i]);
    }

    /* Encoder diagnostics: keep released QEI counts, use validated RS485
     * snapshots when the UART pins are selected instead. */
    {
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
        static volatile uint32_t *const sei_count_by_channel[MOTOR_AXIS_CAPACITY] = {
            &g_sei_last_abs_motor0, &g_sei_last_abs_motor1,
            &g_sei_last_abs_motor2, &g_sei_last_abs_motor3,
        };
        for (uint32_t i = 0U; i < MOTOR_IPC_MAX_MOTORS; i++) {
            shm->motor_qei_phcnt[i] =
                (int32_t)*sei_count_by_channel[g_rs485_channel_for_axis[i]];
            shm->motor_qei_zcnt[i] = 0;
        }
#else
        static QEIV2_Type *const qei_bases[MOTOR_AXIS_CAPACITY] = {
            MOTOR0_BLDC_QEI_BASE, MOTOR1_BLDC_QEI_BASE,
            MOTOR2_BLDC_QEI_BASE, MOTOR3_BLDC_QEI_BASE,
        };
        for (uint32_t i = 0; i < MOTOR_IPC_MAX_MOTORS; i++) {
            qeiv2_load_counter_to_read_registers(qei_bases[i]);
            shm->motor_qei_phcnt[i] = (int32_t)qeiv2_get_current_phase_phcnt(qei_bases[i]);
            shm->motor_qei_zcnt[i] = (int32_t)qeiv2_get_z_phase(qei_bases[i]);
        }
#endif
    }

    /* Publish all four Monitor records as one coherent 1 ms snapshot.  Core1 is
     * the only writer, and monitor_fb_seq only ever moves forward, so Core0 can
     * tell "nothing published" apart from "published twice".
     * 把四条 Monitor 记录作为一个一致的 1 ms 快照发布。本块只有 Core1 写入，且 monitor_fb_seq 只增不减，Core0 因此能区分"未发布"与"发布了两轮"。 */
    {
        uint32_t next = shm->monitor_fb_seq + 1U;
        for (uint32_t i = 0U; i < MOTOR_IPC_MAX_MOTORS; i++) {
            shm->monitor_fb[(next & 1U)][i] = shm->monitor_status[i];
        }
        MOTOR_IPC_MEM_BARRIER();
        shm->monitor_fb_seq = next;
        MOTOR_IPC_MEM_BARRIER();
    }

    /* Optional stall transition diagnostic; it does not alter motor state. */
#if FEATURE_STALL_MONITOR
    /* FW18: Stall transition trigger – print immediately when a motor
     * transitions from running to stalled (speed drops to ~0 while target
     * is nonzero).  This captures the exact moment of stall with full
     * context, which the 1-second periodic log misses. */
    {
        static uint8_t s_was_stalled[MOTOR_AXIS_CAPACITY] = {0};
        for (uint32_t i = 0; i < MOTOR_IPC_MAX_MOTORS; i++) {
            uint8_t is_stalled = (shm->motor_enable[i] != 0U &&
                                  shm->target_speed_enable[i] != 0U &&
                                  (shm->target_speed[i] > 0.5f ||
                                   shm->target_speed[i] < -0.5f) &&
                                  (s_actual_speed[i] < 0.05f &&
                                   s_actual_speed[i] > -0.05f)) ? 1 : 0;
            if (is_stalled && !s_was_stalled[i]) {
                /* Transition: running -> stalled */
                printf("C1: *** M%u STALL TRIGGER *** tsp=%.2f act=%.3f "
                       "iq=%.3f th=%.3f phcnt=%d zcnt=%d isr=%u "
                       "le=%u rse=%u rsv=%.1f pi=%.2f\r\n",
                       (unsigned)i,
                       (double)shm->target_speed[i],
                       (double)s_actual_speed[i],
                       (double)shm->motor_exec_iq[i],
                       (double)shm->motor_encoder_theta[i],
                       (int)shm->motor_qei_phcnt[i],
                       (int)shm->motor_qei_zcnt[i],
                       (unsigned)shm->motor_isr_count[i],
                       (unsigned)shm->motor_loop_enable[i],
                       (unsigned)shm->motor_ref_speed_en[i],
                       (double)shm->motor_ref_speed_val[i],
                       (double)shm->motor_spd_pid_int[i]);
            }
            s_was_stalled[i] = is_stalled;
        }
    }
#endif

    /* Log FOC fault trigger transitions (from ISR, logged here in main loop) */
    static uint32_t s_last_fault_count[MOTOR_AXIS_CAPACITY] = {0};
    for (uint32_t i = 0; i < MOTOR_IPC_MAX_MOTORS; i++) {
        uint32_t cnt = shm->motor_foc_fault_count[i];
        if (cnt != s_last_fault_count[i]) {
            printf("C1: M%u FOC FAULT! cnt=%u loop=%u enc=%u ana=%u drv=%u\r\n",
                   (unsigned)i, (unsigned)cnt,
                   (unsigned)shm->motor_foc_loop_status[i],
                   (unsigned)shm->motor_foc_encoder_status[i],
                   (unsigned)shm->motor_foc_analog_status[i],
                   (unsigned)shm->motor_foc_drivers_status[i]);
            s_last_fault_count[i] = cnt;
        }
    }

    MOTOR_IPC_MEM_BARRIER();
    shm->core1_poll_sequence++;
    MOTOR_IPC_MEM_BARRIER();
}

#endif /* CORE1_BUILD */
