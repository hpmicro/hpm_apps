/*
 * Copyright (c) 2026 HPMicro four-axis FOC project
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * 四轴 CiA402 状态机与 1 ms 周期给定。纯逻辑，不依赖具体板卡。
 * 安全原则：任何异常（映像长度不符、WKC 不足、轴故障、上位机失联）
 * 都立即把四轴控制字清零、速度给定清零，绝不保留上一次的速度值。
 */
#include <string.h>
#include "cia402_four_axis.h"

four_axis_state_t g_four_axis;

#define SM_STEP_TIMEOUT_TICKS   500U   /* 每步最多 500 ms */
#define FAULT_RESET_TICKS       20U    /* 0x0080 保持 20 ms */

int32_t four_axis_clamp_vel(int32_t v)
{
    if (v > MASTER_VEL_RAW_LIMIT) {
        return MASTER_VEL_RAW_LIMIT;
    }
    if (v < -MASTER_VEL_RAW_LIMIT) {
        return -MASTER_VEL_RAW_LIMIT;
    }
    return v;
}

int32_t four_axis_clamp_pos(int32_t p)
{
    if (p > MASTER_POS_RAW_LIMIT) {
        return MASTER_POS_RAW_LIMIT;
    }
    if (p < -MASTER_POS_RAW_LIMIT) {
        return -MASTER_POS_RAW_LIMIT;
    }
    return p;
}

uint16_t four_axis_next_controlword(const axis_ctrl_t *ax)
{
    uint16_t sw = ax->statusword;

    if (!ax->enable_request) {
        return CW_DISABLE_VOLTAGE;
    }
    if (ax->fault_reset_request || (sw & SW_FAULT) != 0U) {
        return CW_FAULT_RESET;
    }
    switch (ax->step) {
        case AXIS_SM_DISABLED:
            return CW_SHUTDOWN;
        case AXIS_SM_SHUTDOWN:
            if ((sw & SW_READY_TO_SWITCH_ON) != 0U) {
                return CW_ENABLE_OPERATION;
            }
            return CW_SHUTDOWN;
        case AXIS_SM_SWITCH_ON:
            if ((sw & SW_SWITCHED_ON) != 0U) {
                return CW_ENABLE_OPERATION;
            }
            return CW_SWITCH_ON;
        case AXIS_SM_ENABLE_OP:
            return CW_ENABLE_OPERATION;
        case AXIS_SM_QUICK_STOP:
            return CW_QUICK_STOP;
        default:
            return CW_DISABLE_VOLTAGE;
    }
}

void four_axis_init(void)
{
    memset(&g_four_axis, 0, sizeof(g_four_axis));
    g_four_axis.master_state = HOST_STATE_IDLE;
    for (uint32_t i = 0; i < FOUR_AXIS_COUNT; i++) {
        axis_ctrl_t *ax = &g_four_axis.axis[i];
        ax->step = AXIS_SM_DISABLED;
        ax->cmd_mode = MODE_CSV;
        ax->cmd_pos = 0;
        ax->cmd_vel = 0;
    }
    g_four_axis.watchdog_ms = 0;
}

void four_axis_set_master_info(uint8_t state, uint8_t slave_count,
                               uint16_t wkc_exp, uint16_t wkc_act,
                               uint32_t al_status)
{
    g_four_axis.master_state = state;
    g_four_axis.slave_count = slave_count;
    g_four_axis.wkc_expected = wkc_exp;
    g_four_axis.wkc_actual = wkc_act;
    g_four_axis.al_status = al_status;

    if (slave_count == 0U) {
        g_four_axis.error_flags |= HOST_ERR_NO_SLAVE;
    }
    if (wkc_exp != 0U && wkc_act < wkc_exp) {
        g_four_axis.error_flags |= HOST_ERR_WKC;
    }
    if (al_status != 0U) {
        g_four_axis.error_flags |= HOST_ERR_AL_STATUS;
    }
}

static void mark_fresh(axis_ctrl_t *ax)
{
    ax->fresh_command = true;
    /* 命令来自非周期上下文；这里只做清零，丢一次 1 ms 增量不影响语义 */
    g_four_axis.watchdog_ms = 0;
}

void four_axis_set_target(uint8_t mask, uint8_t mode,
                          const int32_t pos[FOUR_AXIS_COUNT],
                          const int32_t vel[FOUR_AXIS_COUNT])
{
    for (uint32_t i = 0; i < FOUR_AXIS_COUNT; i++) {
        if ((mask & (1U << i)) == 0U) {
            continue;
        }
        axis_ctrl_t *ax = &g_four_axis.axis[i];
        ax->cmd_pos = four_axis_clamp_pos(pos[i]);
        ax->cmd_vel = four_axis_clamp_vel(vel[i]);
        if (mode == MODE_CSP || mode == MODE_CSV) {
            ax->cmd_mode = mode;
        }
        mark_fresh(ax);
    }
}

void four_axis_enable(uint8_t mask, uint8_t mode)
{
    for (uint32_t i = 0; i < FOUR_AXIS_COUNT; i++) {
        if ((mask & (1U << i)) == 0U) {
            continue;
        }
        axis_ctrl_t *ax = &g_four_axis.axis[i];
        ax->enable_request = true;
        ax->step = AXIS_SM_SHUTDOWN;
        ax->step_ticks = 0;
        if (mode == MODE_CSP || mode == MODE_CSV) {
            ax->cmd_mode = mode;
        }
        mark_fresh(ax);
    }
}

void four_axis_disable(uint8_t mask)
{
    for (uint32_t i = 0; i < FOUR_AXIS_COUNT; i++) {
        if ((mask & (1U << i)) == 0U) {
            continue;
        }
        axis_ctrl_t *ax = &g_four_axis.axis[i];
        ax->enable_request = false;
        ax->step = AXIS_SM_DISABLED;
        ax->cmd_vel = 0;
        ax->cmd_pos = ax->actual_pos;
        mark_fresh(ax);
    }
}

void four_axis_ack_error(uint8_t mask)
{
    for (uint32_t i = 0; i < FOUR_AXIS_COUNT; i++) {
        if ((mask & (1U << i)) == 0U) {
            continue;
        }
        axis_ctrl_t *ax = &g_four_axis.axis[i];
        ax->fault_reset_request = true;
        ax->step_ticks = 0;
        ax->cmd_vel = 0;
        mark_fresh(ax);
    }
    g_four_axis.error_flags &= ~HOST_ERR_AXIS_FAULT;
}

void four_axis_set_mode(uint8_t mask, uint8_t mode)
{
    if (mode != MODE_CSP && mode != MODE_CSV) {
        return;
    }
    for (uint32_t i = 0; i < FOUR_AXIS_COUNT; i++) {
        if ((mask & (1U << i)) != 0U) {
            g_four_axis.axis[i].cmd_mode = mode;
            mark_fresh(&g_four_axis.axis[i]);
        }
    }
}

void four_axis_stop_all(void)
{
    for (uint32_t i = 0; i < FOUR_AXIS_COUNT; i++) {
        axis_ctrl_t *ax = &g_four_axis.axis[i];
        ax->cmd_vel = 0;
        ax->cmd_pos = ax->actual_pos;
        ax->enable_request = false;
        ax->step = AXIS_SM_DISABLED;
        ax->step_ticks = 0;
    }
    g_four_axis.watchdog_ms = 0;
}

int four_axis_on_cycle(uint8_t *output, uint32_t osize,
                       const uint8_t *input, uint32_t isize)
{
    const uint32_t need = FOUR_AXIS_COUNT * (uint32_t)sizeof(four_axis_rx_pdo_t);
    int rc = 0;

    g_four_axis.cycle_count++;
    if (g_four_axis.watchdog_ms < 0xFFFFFFFFU) {
        g_four_axis.watchdog_ms++;
    }

    bool safe = (output != NULL) && (input != NULL) &&
                (osize >= need) && (isize >= need) &&
                (g_four_axis.master_state == HOST_STATE_OP) &&
                ((g_four_axis.error_flags & (HOST_ERR_NO_SLAVE | HOST_ERR_WKC |
                                             HOST_ERR_AL_STATUS)) == 0U);

    if (g_four_axis.watchdog_ms > HOST_WATCHDOG_MS) {
        /* 上位机失联：不能让电机按上一次的速度继续转 */
        if ((g_four_axis.error_flags & HOST_ERR_WATCHDOG) == 0U) {
            four_axis_stop_all();
            g_four_axis.error_flags |= HOST_ERR_WATCHDOG;
        }
        safe = false;
        rc = 1;
    }

    /* 先读反馈（TxPDO 映像），状态机要用 statusword */
    if (input != NULL && isize >= need) {
        const four_axis_tx_pdo_t *tx = (const four_axis_tx_pdo_t *)(const void *)input;
        for (uint32_t i = 0; i < FOUR_AXIS_COUNT; i++) {
            axis_ctrl_t *ax = &g_four_axis.axis[i];
            ax->statusword = tx[i].statusword;
            ax->modes_display = tx[i].modes_display;
            ax->actual_pos = tx[i].actual_pos;
            ax->actual_vel = tx[i].actual_vel;
            if ((ax->statusword & SW_FAULT) != 0U) {
                g_four_axis.error_flags |= HOST_ERR_AXIS_FAULT;
            }
        }
    }

    if (!safe) {
        /* 映像不可信时也要把输出写干净，避免 ESC 保留旧值 */
        if (output != NULL && osize >= need) {
            memset(output, 0, need);
        }
        return rc != 0 ? rc : 2;
    }

    four_axis_rx_pdo_t *rx = (four_axis_rx_pdo_t *)(void *)output;
    for (uint32_t i = 0; i < FOUR_AXIS_COUNT; i++) {
        axis_ctrl_t *ax = &g_four_axis.axis[i];

        /* 故障复位脉冲 */
        if (ax->fault_reset_request) {
            ax->step_ticks++;
            if (ax->step_ticks >= FAULT_RESET_TICKS) {
                ax->fault_reset_request = false;
                ax->step = AXIS_SM_SHUTDOWN;
                ax->step_ticks = 0;
            }
        } else if (ax->enable_request) {
            ax->step_ticks++;
            if (ax->step == AXIS_SM_SHUTDOWN &&
                (ax->statusword & SW_READY_TO_SWITCH_ON) != 0U) {
                ax->step = AXIS_SM_ENABLE_OP;
                ax->step_ticks = 0;
            } else if (ax->step == AXIS_SM_ENABLE_OP &&
                       (ax->statusword & SW_OPERATION_ENABLED) != 0U) {
                ax->step_ticks = 0;
            } else if (ax->step_ticks > SM_STEP_TIMEOUT_TICKS) {
                /* 超时未进入目标状态：不继续硬顶，保持当前控制字并上报 */
                g_four_axis.error_flags |= HOST_ERR_AXIS_FAULT;
            }
        }

        bool enabled = (ax->statusword & SW_OPERATION_ENABLED) != 0U;
        rx[i].controlword = four_axis_next_controlword(ax);
        rx[i].modes_of_operation = (int16_t)ax->cmd_mode;
        rx[i].target_pos = ax->cmd_pos;
        /* 未使能、故障或 quick stop 时速度给定必须为 0 */
        rx[i].target_vel = (enabled && ax->enable_request)
                           ? ax->cmd_vel : 0;
        ax->fresh_command = false;
    }
    return 0;
}

void four_axis_fill_status(host_master_status_t *st)
{
    if (st == NULL) {
        return;
    }
    memset(st, 0, sizeof(*st));
    st->state = g_four_axis.master_state;
    st->slave_count = g_four_axis.slave_count;
    st->wkc_expected = g_four_axis.wkc_expected;
    st->wkc_actual = g_four_axis.wkc_actual;
    st->cycle_count = g_four_axis.cycle_count;
    st->al_status = g_four_axis.al_status;
    st->error_flags = g_four_axis.error_flags;

    for (uint32_t i = 0; i < FOUR_AXIS_COUNT; i++) {
        const axis_ctrl_t *ax = &g_four_axis.axis[i];
        host_axis_status_t *s = &st->axis[i];
        s->statusword = ax->statusword;
        s->mode_display = (int8_t)ax->modes_display;
        s->flags = (uint8_t)(
            (ax->enable_request ? 0x01U : 0U) |
            ((ax->statusword & SW_FAULT) != 0U ? 0x02U : 0U) |
            ((ax->statusword & SW_TARGET_REACHED) != 0U ? 0x04U : 0U));
        s->actual_pos = ax->actual_pos;
        s->actual_vel = ax->actual_vel;
        s->target_pos = ax->cmd_pos;
        s->target_vel = (ax->statusword & SW_OPERATION_ENABLED) != 0U
                        ? ax->cmd_vel : 0;
        s->error_code = (uint16_t)(g_four_axis.al_status & 0xFFFFU);
    }
}
