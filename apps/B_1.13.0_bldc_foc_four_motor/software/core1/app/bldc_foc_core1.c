/*
 * Copyright (c) 2022-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "motor_profile_config.h"
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
/* Include SDK inline helpers under the optimization of the 1 ms ISR path. */
#pragma GCC optimize ("O3")
#endif
#include "bldc_foc_core1.h"
#include "motor_drv_pwm.h"
#include "motor_drv_sdm.h"
#include "motor_ipc_shm.h"
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#include "motor_sei_drv.h"
#endif
#include <math.h>
#include <stdio.h>

/* user_speed/user_position are defined in bldc_foc.c.  They hold the current
 * setpoint for the hpm_mcl_loop_set_xxx() API. */
extern mcl_user_value_t user_speed_motor0;
extern mcl_user_value_t user_speed_motor1;
extern mcl_user_value_t user_speed_motor2;
extern mcl_user_value_t user_speed_motor3;

extern mcl_user_value_t user_position_motor0;
extern mcl_user_value_t user_position_motor1;
extern mcl_user_value_t user_position_motor2;
extern mcl_user_value_t user_position_motor3;

typedef struct {
    mcl_user_value_t *user_speed;
    mcl_user_value_t *user_position;
    mcl_loop_t *loop;
    hpm_mcl_stat_t (*enable_pwm)(void);
    hpm_mcl_stat_t (*disable_pwm)(void);
} motor_ctrl_table_t;

static const motor_ctrl_table_t motor_ctrl_table[MOTOR_AXIS_CAPACITY] = {
    {&user_speed_motor0, &user_position_motor0, &motor0.loop,
     enable_all_pwm_output_motor0, disable_all_pwm_output_motor0},
    {&user_speed_motor1, &user_position_motor1, &motor1.loop,
     enable_all_pwm_output_motor1, disable_all_pwm_output_motor1},
    {&user_speed_motor2, &user_position_motor2, &motor2.loop,
     enable_all_pwm_output_motor2, disable_all_pwm_output_motor2},
    {&user_speed_motor3, &user_position_motor3, &motor3.loop,
     enable_all_pwm_output_motor3, disable_all_pwm_output_motor3},
};

typedef enum {
    motor_control_mode_none = 0U,
    motor_control_mode_speed,
    motor_control_mode_position,
} motor_control_mode_t;

static motor_control_mode_t s_motor_mode[MOTOR_AXIS_CAPACITY] = {0};
static bool s_motor_enabled[MOTOR_AXIS_CAPACITY] = {0};
static float s_last_speed[MOTOR_AXIS_CAPACITY] = {0};
static float s_last_position[MOTOR_AXIS_CAPACITY] = {0};
static float s_motor_speed[MOTOR_AXIS_CAPACITY] = {0};


void setup_all_motors(void)
{
    bldc_foc_motor_init();
    /* bldc_foc_motor_init has finished programming all PWM calculate cells.
     * Core1 now exclusively creates and fires the common phase pulse. */
#if (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE) && !MOTOR_CURRENT_ALL_SDM
    pwm_sync_all_init();
    pwm_sync_all_start();
#endif
}

/* Startup and debug safety interlock.  Peripheral initialisation may program
 * PWM cells, but no axis is permitted to drive until Core0 sends a fresh
 * post-handshake enable command. */
void force_all_motor_pwm_off(void)
{
    for (motor_id_t motor_id = MOTOR_ID_0; motor_id < MOTOR_ID_MAX; motor_id++) {
        (void)motor_ctrl_table[motor_id].disable_pwm();
        hpm_mcl_loop_disable(motor_ctrl_table[motor_id].loop);
        s_motor_enabled[motor_id] = false;
        s_motor_mode[motor_id] = motor_control_mode_none;
        s_last_speed[motor_id] = 0.0f;
        s_last_position[motor_id] = 0.0f;
    }
}

void set_motor_enable(motor_id_t motor_id, bool enable)
{
    if (motor_id >= MOTOR_ID_MAX) return;
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    if (enable && shm->axis_fault[motor_id].reason != MOTOR_AXIS_FAULT_NONE) {
        shm->enable_reject_reason[motor_id] = MOTOR_ENABLE_REJECT_AXIS_LATCH;
        return;
    }
    /* Only axes that passed their configured alignment path may start. */
    if (enable && ((g_motor_alignment_pass_mask & (1U << motor_id)) == 0U)) {
        shm->enable_reject_reason[motor_id] = MOTOR_ENABLE_REJECT_ALIGNMENT;
        return;
    }
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    if (enable && (g_rs485_startup_ready == 0U)) {
        shm->enable_reject_reason[motor_id] = MOTOR_ENABLE_REJECT_STARTUP;
        return;
    }
#endif
    if (s_motor_enabled[motor_id] == enable) {
        return;
    }

    if (enable) {
        if (motor_ctrl_table[motor_id].enable_pwm() != mcl_success) {
            uint32_t reason = MOTOR_ENABLE_REJECT_PWM;
            if (motor_foc_get_fault_triggered(motor_id)) reason = MOTOR_ENABLE_REJECT_FOC;
            else if (!shm->ocp_stage1_ready) reason = MOTOR_ENABLE_REJECT_PROTECTION_READY;
            else if (!(shm->ocp_fault_armed_mask & (1U << motor_id))) reason = MOTOR_ENABLE_REJECT_PROTECTION_ARMED;
            else if (motor_current_uses_sdm(motor_id) && !motor_sdm_feedback_valid(motor_id)) reason = MOTOR_ENABLE_REJECT_SDM_INVALID;
            else if (motor_current_uses_sdm(motor_id) && !motor_sdm_pwm_ready(motor_id)) reason = MOTOR_ENABLE_REJECT_SDM_SYNC;
            shm->enable_reject_reason[motor_id] = reason;
            (void)motor_ctrl_table[motor_id].disable_pwm();
            hpm_mcl_loop_disable(motor_ctrl_table[motor_id].loop);
            return;
        }
        s_motor_enabled[motor_id] = true;
        shm->enable_reject_reason[motor_id] = MOTOR_ENABLE_REJECT_NONE;
        hpm_mcl_loop_enable(motor_ctrl_table[motor_id].loop);
    } else {
        s_motor_enabled[motor_id] = false;
        (void)motor_ctrl_table[motor_id].disable_pwm();
        hpm_mcl_loop_disable(motor_ctrl_table[motor_id].loop);
        s_motor_mode[motor_id] = motor_control_mode_none;
    }
}

void set_motor_speed(motor_id_t motor_id, float speed)
{
    if (motor_id >= MOTOR_ID_MAX) return;
    s_motor_speed[motor_id] = speed;

    if (!s_motor_enabled[motor_id]) {
        return;
    }

    const float speed_rad_s = speed * BLDC_FOC_COMMAND_DIRECTION * MCL_2PI;

    if (s_motor_mode[motor_id] != motor_control_mode_speed) {
        /* First time/switching into speed mode: use the existing full-init
         * function which configures the loop and resets integrals once.
         * The SDK's motorx_speed_set() treats the argument as mechanical
         * revolutions per second and converts it to rad/s internally. */
        /* CSV and CSP must be mutually exclusive.  A prior CSP command may
         * have left the position loop enabled, which can overwrite/refuse the
         * CSV speed reference on the next FOC iteration. */
        hpm_mcl_disable_position_loop(motor_ctrl_table[motor_id].loop);
        hpm_mcl_enable_speed_loop(motor_ctrl_table[motor_id].loop);
        motor_ctrl_table[motor_id].user_position->enable = false;
        motor_speed_set(motor_id, speed);
        s_motor_mode[motor_id] = motor_control_mode_speed;
    } else if (speed != s_last_speed[motor_id] ||
               !motor_ctrl_table[motor_id].loop->ref_speed.enable ||
               motor_ctrl_table[motor_id].loop->ref_speed.value != speed_rad_s) {
        /* Reapply a CSV reference if it was cleared asynchronously by a mode
         * transition.  PDO velocity may remain constant, so comparing only
         * against the prior PDO value is insufficient. */
        hpm_mcl_disable_position_loop(motor_ctrl_table[motor_id].loop);
        hpm_mcl_enable_speed_loop(motor_ctrl_table[motor_id].loop);
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
        /* The RS485 speed setter seeds breakaway Iq on stop-to-run and
         * direction changes.  Do not bypass it after an initial 0-speed
         * command (as the offline ramp does). Ordinary ramp updates retain
         * the PI integral via the fast reference-only path below. */
        float previous_ref = motor_ctrl_table[motor_id].user_speed->value;
        if ((fabsf(previous_ref) < BLDC_FOC_SH60_SPEED_REF_ZERO_EPS_RAD_S) ||
            (fabsf(speed_rad_s) < BLDC_FOC_SH60_SPEED_REF_ZERO_EPS_RAD_S) ||
            ((previous_ref * speed_rad_s) < 0.0f)) {
            motor_speed_set(motor_id, speed);
        } else
#endif
        {
        motor_ctrl_table[motor_id].user_speed->enable = true;
        motor_ctrl_table[motor_id].user_speed->value = speed_rad_s;
        hpm_mcl_loop_set_speed(motor_ctrl_table[motor_id].loop,
                               *motor_ctrl_table[motor_id].user_speed);
        }
    }

    s_last_speed[motor_id] = speed;
}

float get_motor_speed(motor_id_t motor_id)
{
    if (motor_id >= MOTOR_ID_MAX) return 0.0f;
    return s_motor_speed[motor_id];
}

void set_motor_position(motor_id_t motor_id, float position)
{
    if (motor_id >= MOTOR_ID_MAX) return;
    if (!s_motor_enabled[motor_id]) {
        return;
    }

    if (s_motor_mode[motor_id] != motor_control_mode_position) {
        /* First time/switching into position mode: full init once. */
        motor_position_set(motor_id, position);
        s_motor_mode[motor_id] = motor_control_mode_position;
    } else if (position != s_last_position[motor_id] ||
               !motor_ctrl_table[motor_id].loop->ref_position.enable ||
               motor_ctrl_table[motor_id].loop->ref_position.value !=
                   motor_ctrl_table[motor_id].user_position->value) {
        /* Already in position mode: update setpoint only.  position is in
         * encoder counts; hpm_mcl_loop_set_position expects radians.
         *
         * Beyond "the PDO target changed", also re-apply when the loop
         * reference is disabled or no longer matches the staged value, the
         * same way the CSV path does.  `position` is a float carrying encoder
         * counts: past ~2^24 counts consecutive user-unit targets become
         * indistinguishable in it, and a pure `position != last` guard then
         * stops refreshing the reference altogether - the axis freezes while
         * the master keeps ramping its target position.
         * 除了"PDO 目标发生变化"，还在环路设定值被禁用或与暂存值不一致时重新下发，
         * 与 CSV 路径一致。position 是承载编码器计数的 float：超过约 2^24 计数后，
         * 相邻的用户单位目标在其中已无法区分，仅靠 position != last 判断会让设定值
         * 停止刷新——轴冻结而上位机目标继续爬升。
         * The radian conversion runs in double so that this does not become the
         * next precision bottleneck.
         * 弧度换算用 double 进行，避免它成为下一个精度瓶颈。 */
        motor_ctrl_table[motor_id].user_position->enable = true;
        motor_ctrl_table[motor_id].user_position->value =
            (float)((double)position * BLDC_FOC_COMMAND_DIRECTION * (MCL_PI * 2.0) /
                    (double)BLDC_FOC_ENCODER_COUNTS_PER_REV);
        hpm_mcl_loop_set_position(motor_ctrl_table[motor_id].loop,
                                  *motor_ctrl_table[motor_id].user_position);
    }

    s_last_position[motor_id] = position;
}

uint8_t get_motor_mode(motor_id_t motor_id)
{
    if (motor_id >= MOTOR_ID_MAX) return motor_control_mode_none;
    return s_motor_mode[motor_id];
}

void set_motor_position_user_units(motor_id_t motor_id, int32_t units)
{
#if (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) && (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    if (motor_id >= MOTOR_ID_MAX || !s_motor_enabled[motor_id]) return;
    /* Configure the SDK position loop through the existing transition path;
     * the custom PID uses the precise user target rather than this dummy ref. */
    set_motor_position(motor_id, 0.0f);
    motor_position_set_user_units(motor_id, units);
#else
    set_motor_position(motor_id, (float)((double)units * BLDC_FOC_ENCODER_COUNTS_PER_REV /
                                       MOTOR_IPC_POS_UNITS_PER_REV));
#endif
}

bool get_motor_enabled(motor_id_t motor_id)
{
    return s_motor_enabled[motor_id];
}
