/*
 * Copyright (c) 2021-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#include "motor_profile_config.h"
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
#pragma GCC optimize ("O3")
#endif
#include "board.h"
#include "feature_config.h"
#include "bldc_foc_core1.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "hpm_debug_console.h"
#include "hpm_sysctl_drv.h"

#include "hpm_trgm_drv.h"
#if defined(HPMSOC_HAS_HPMSDK_QEI)
#include "hpm_qei_drv.h"
#endif
#include "hpm_gptmr_drv.h"
#if defined(HPMSOC_HAS_HPMSDK_QEIV2)
#include "hpm_qeiv2_drv.h"
#endif
#include "hpm_clock_drv.h"
#include "hpm_uart_drv.h"
#include "hpm_gpio_drv.h"

#include "hpm_mcl_abz.h"
#ifdef HPMSOC_HAS_HPMSDK_DMAV2
#include "hpm_dmav2_drv.h"
#else
#include "hpm_dma_drv.h"
#endif
#include "hpm_dmamux_drv.h"

#include "motor_drv_pwm.h"
#include "motor_drv_sdm.h"
#include "motor_ipc_shm.h"
#include "motor_position_math.h"
extern void motor_pwm_sdm_trigger_route(bool enable);
#include "motor_drv_adc.h"
#include "motor_rt_timing.h"
#include "motor_drv_encoder.h"
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#include "motor_sei_drv.h"
#endif
#include "bldc_foc.h"
#include "motor_drv_timer.h"

ATTR_PLACE_AT_FAST_RAM_INIT motor_t motor0;
ATTR_PLACE_AT_FAST_RAM_INIT motor_t motor1;
ATTR_PLACE_AT_FAST_RAM_INIT motor_t motor2;
ATTR_PLACE_AT_FAST_RAM_INIT motor_t motor3;

extern float abs_position_theta_motor0;
extern float abs_position_theta_motor1;
extern float abs_position_theta_motor2;
extern float abs_position_theta_motor3;
mcl_user_value_t user_speed_motor0;
mcl_user_value_t user_speed_motor1;
mcl_user_value_t user_speed_motor2;
mcl_user_value_t user_speed_motor3;
mcl_user_value_t user_position_motor0;
mcl_user_value_t user_position_motor1;
mcl_user_value_t user_position_motor2;
mcl_user_value_t user_position_motor3;

static bool motor0_position_zero_valid;
static bool motor1_position_zero_valid;
static bool motor2_position_zero_valid;
static bool motor3_position_zero_valid;

static float s_previous_position_speed_ref[MOTOR_AXIS_CAPACITY];

static volatile uint8_t s_foc_fault_triggered[MOTOR_AXIS_CAPACITY] = {0};
static volatile uint32_t s_foc_fault_count[MOTOR_AXIS_CAPACITY] = {0};
static volatile motor_id_t s_detecting_motor_id = MOTOR_ID_0;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
/* J-Link probes from Core0's debug port cannot see dirty Core1 cache lines.
 * Keep interlock diagnostics in non-cacheable SRAM for reliable read-back. */
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_rs485_active_axis_mask;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_rs485_startup_ready;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_rs485_shutdown_reason;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_rs485_shutdown_cycle;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_rs485_active_encoder_mask;
/* This mapping is installation-specific, independent of QEI numbering. */
const uint8_t g_rs485_channel_for_axis[MOTOR_AXIS_CAPACITY] = {
    BLDC_FOC_RS485_M0_SEI_CHANNEL, BLDC_FOC_RS485_M1_SEI_CHANNEL,
    BLDC_FOC_RS485_M2_SEI_CHANNEL, BLDC_FOC_RS485_M3_SEI_CHANNEL,
};
#if SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN
/* Core1-local only; no unprotected 64-bit shared-memory fields. */
static int64_t s_rs485_zero_count[MOTOR_AXIS_CAPACITY];
static int64_t s_rs485_target_units[MOTOR_AXIS_CAPACITY];
static bool s_rs485_integer_position[MOTOR_AXIS_CAPACITY];
static bool s_rs485_target_valid[MOTOR_AXIS_CAPACITY];
bool motor_rs485_relative_counts(motor_id_t axis, int64_t *counts)
{
    int64_t raw;
    float direction;
    if (axis >= MOTOR_ID_MAX || counts == NULL ||
        !motor_sei_dma_chain_get_position_count(g_rs485_channel_for_axis[axis], &raw, &direction))
        return false;
    int64_t relative = raw - s_rs485_zero_count[axis];
    *counts = direction * BLDC_FOC_COMMAND_DIRECTION > 0.0f ? relative : -relative;
    return true;
}
void motor_position_set_user_units(motor_id_t axis, int32_t units)
{
    int64_t actual;
    if (!motor_rs485_relative_counts(axis, &actual)) return;
    int64_t anchor = s_rs485_target_valid[axis] ? s_rs485_target_units[axis] : motor_position_units(actual);
    s_rs485_target_units[axis] = motor_position_extend(units, anchor);
    s_rs485_target_valid[axis] = true;
    s_rs485_integer_position[axis] = true;
}
#endif
#endif

typedef struct {
    motor_t *motor;
    mcl_user_value_t *user_speed;
    mcl_user_value_t *user_position;
    bool *position_zero_valid;
    float *absolute_position_theta;
    void (*adc_midpoint)(void);
} motor_axis_context_t;

static const motor_axis_context_t s_motor_axis[MOTOR_AXIS_CAPACITY] = {
    [MOTOR_ID_0] = { &motor0, &user_speed_motor0, &user_position_motor0,
                     &motor0_position_zero_valid, &abs_position_theta_motor0, motor_adc_midpoint_motor0 },
    [MOTOR_ID_1] = { &motor1, &user_speed_motor1, &user_position_motor1,
                     &motor1_position_zero_valid, &abs_position_theta_motor1, motor_adc_midpoint_motor1 },
    [MOTOR_ID_2] = { &motor2, &user_speed_motor2, &user_position_motor2,
                     &motor2_position_zero_valid, &abs_position_theta_motor2, motor_adc_midpoint_motor2 },
    [MOTOR_ID_3] = { &motor3, &user_speed_motor3, &user_position_motor3,
                     &motor3_position_zero_valid, &abs_position_theta_motor3, motor_adc_midpoint_motor3 },
};

#if ENABLE_ISR_TIMING && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
static bool motor_configured_loops_enabled(void)
{
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++)
        if (!s_motor_axis[axis].motor->loop.enable) return false;
    return true;
}
#endif

static motor_id_t motor_id_from_position_pid(const mcl_control_pid_t *pid)
{
    for (motor_id_t motor_id = MOTOR_ID_0; motor_id < MOTOR_ID_MAX; motor_id++) {
        if (pid == &s_motor_axis[motor_id].motor->cfg.control.position_pid_cfg) {
            return motor_id;
        }
    }
    return MOTOR_ID_MAX;
}

static hpm_mcl_stat_t motor_position_pi(float ref, float sens,
                                        mcl_control_pid_t *pid,
                                        float *output)
{
    motor_id_t motor_id = motor_id_from_position_pid(pid);
    if (motor_id == MOTOR_ID_MAX) {
        return mcl_fail;
    }

    motor_t *motor = s_motor_axis[motor_id].motor;
    float error = ref - sens;
    float value;
    const float deadband = 4.0f * MCL_PI /
                           (float)BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV;

    pid->integral += pid->cfg.ki * error;
    MCL_VALUE_LIMIT(pid->integral, pid->cfg.integral_min, pid->cfg.integral_max);
    value = pid->cfg.kp * error + pid->integral;
    MCL_VALUE_LIMIT(value, pid->cfg.output_min, pid->cfg.output_max);

    if (fabsf(error) <= deadband) {
        value = 0.0f;
        pid->integral = 0.0f;
        motor->cfg.control.speed_pid_cfg.integral = 0.0f;
    } else if ((fabsf(motor->encoder.result.speed) < 0.1f) &&
               (fabsf(value) < 0.5f)) {
        value = (error > 0.0f) ? 0.5f : -0.5f;
    }
    *output = value;

    if (((s_previous_position_speed_ref[motor_id] > 0.05f) && (*output < -0.05f)) ||
        ((s_previous_position_speed_ref[motor_id] < -0.05f) && (*output > 0.05f))) {
        motor->cfg.control.speed_pid_cfg.integral = 0.0f;
    }
    s_previous_position_speed_ref[motor_id] = *output;
    return mcl_success;
}
#if (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) && (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
static hpm_mcl_stat_t motor_rs485_position_pi(float ref, float sens,
                                             mcl_control_pid_t *pid, float *output)
{
    motor_id_t axis = motor_id_from_position_pid(pid);
    if (axis >= MOTOR_ID_MAX) return mcl_fail;
    float error = ref - sens;
    if (s_rs485_integer_position[axis]) {
        int64_t actual;
        if (!motor_rs485_relative_counts(axis, &actual)) return mcl_fail;
        error = (float)(motor_position_error_counts(s_rs485_target_units[axis], actual) *
                        (BLDC_FOC_COMMAND_DIRECTION * MOTOR_RADIANS_PER_TURN /
                         MOTOR_POSITION_RS485_COUNTS_PER_REV));
    }
    /* Preserve released SH60 SDK PI gains, integral, limits and behavior.
     * Do not import the QEI custom deadband/minimum-speed behavior. */
    pid->integral += pid->cfg.ki * error;
    MCL_VALUE_LIMIT(pid->integral, pid->cfg.integral_min, pid->cfg.integral_max);
    float value = pid->cfg.kp * error + pid->integral;
    MCL_VALUE_LIMIT(value, pid->cfg.output_min, pid->cfg.output_max);
    *output = value;
    return mcl_success;
}
#endif
static void motor_control_init(void)
{
}

static void motor_apply_pid_config(mcl_control_pid_t *pid, float kp, float ki,
                                   float integral_min, float integral_max,
                                   float output_min, float output_max)
{
    pid->cfg.kp = kp;
    pid->cfg.ki = ki;
    pid->cfg.integral_min = integral_min;
    pid->cfg.integral_max = integral_max;
    pid->cfg.output_min = output_min;
    pid->cfg.output_max = output_max;
}

static void foc_fault_user_process(mcl_detect_status status)
{
    (void)status;
    s_foc_fault_triggered[s_detecting_motor_id] = 1U;
    s_foc_fault_count[s_detecting_motor_id]++;
}
void motor_foc_latch_feedback_fault(uint32_t axis)
{
    if (axis < MOTOR_ID_MAX) {
        s_foc_fault_triggered[axis] = 1U;
        s_foc_fault_count[axis]++;
    }
}
/* Called by bldc_foc_core1 / motor_ipc_shm to read fault state */
uint8_t motor_foc_get_fault_triggered(motor_id_t motor_id)
{
    return s_foc_fault_triggered[motor_id];
}

uint32_t motor_foc_get_fault_count(motor_id_t motor_id)
{
    return s_foc_fault_count[motor_id];
}

void motor_foc_clear_fault_triggered(motor_id_t motor_id)
{
    s_foc_fault_triggered[motor_id] = 0;
}

hpm_mcl_stat_t analog_update_sample_location(mcl_analog_chn_t chn, uint32_t tick)
{
    (void)chn;
    (void)tick;
    return mcl_success;
}

static void motor_configure_axis_callbacks(motor_id_t motor_id, motor_t *motor)
{
    motor->cfg.control.callback.method.position_pid = NULL;
    motor->cfg.encoder.callback.process_by_user = NULL;
#if (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) && (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    motor->cfg.control.callback.method.position_pid = motor_rs485_position_pi;
#endif

    switch (motor_id) {
    case MOTOR_ID_0:
        motor->cfg.mcl.physical.time.pwm_clock_tick = clock_get_frequency(clock_qei0);
        motor->cfg.control.callback.init = motor_control_init;
        motor->cfg.drivers.callback.init = pwm_init_motor0;
        motor->cfg.drivers.callback.enable_all_drivers = enable_all_pwm_output_motor0;
        motor->cfg.drivers.callback.disable_all_drivers = disable_all_pwm_output_motor0;
        motor->cfg.drivers.callback.update_duty_cycle = pwm_duty_set_motor0;
        motor->cfg.analog.callback.init = adc_init_motor0;
        motor->cfg.analog.callback.get_value = adc_value_get_motor0;
        motor->cfg.detect.callback.disable_output = disable_all_pwm_output_motor0;
        motor->cfg.detect.callback.user_process = foc_fault_user_process;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
        motor->cfg.control.callback.method.position_pid = motor_position_pi;
#endif
        break;
    case MOTOR_ID_1:
        motor->cfg.mcl.physical.time.pwm_clock_tick = clock_get_frequency(clock_qei3);
        motor->cfg.control.callback.init = motor_control_init;
        motor->cfg.drivers.callback.init = pwm_init_motor1;
        motor->cfg.drivers.callback.enable_all_drivers = enable_all_pwm_output_motor1;
        motor->cfg.drivers.callback.disable_all_drivers = disable_all_pwm_output_motor1;
        motor->cfg.drivers.callback.update_duty_cycle = pwm_duty_set_motor1;
        motor->cfg.analog.callback.init = adc_init_motor1;
        motor->cfg.analog.callback.get_value = adc_value_get_motor1;
        motor->cfg.detect.callback.disable_output = disable_all_pwm_output_motor1;
        motor->cfg.detect.callback.user_process = foc_fault_user_process;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
        motor->cfg.control.callback.method.position_pid = motor_position_pi;
#endif
        break;
    case MOTOR_ID_2:
        motor->cfg.mcl.physical.time.pwm_clock_tick = clock_get_frequency(clock_qei1);
        motor->cfg.control.callback.init = motor_control_init;
        motor->cfg.drivers.callback.init = pwm_init_motor2;
        motor->cfg.drivers.callback.enable_all_drivers = enable_all_pwm_output_motor2;
        motor->cfg.drivers.callback.disable_all_drivers = disable_all_pwm_output_motor2;
        motor->cfg.drivers.callback.update_duty_cycle = pwm_duty_set_motor2;
        motor->cfg.analog.callback.init = adc_init_motor2;
        motor->cfg.analog.callback.get_value = adc_value_get_motor2;
        motor->cfg.detect.callback.disable_output = disable_all_pwm_output_motor2;
        motor->cfg.detect.callback.user_process = foc_fault_user_process;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
        motor->cfg.control.callback.method.position_pid = motor_position_pi;
#endif
        break;
    case MOTOR_ID_3:
        motor->cfg.mcl.physical.time.pwm_clock_tick = clock_get_frequency(clock_qei2);
        motor->cfg.control.callback.init = motor_control_init;
        motor->cfg.drivers.callback.init = pwm_init_motor3;
        motor->cfg.drivers.callback.enable_all_drivers = enable_all_pwm_output_motor3;
        motor->cfg.drivers.callback.disable_all_drivers = disable_all_pwm_output_motor3;
        motor->cfg.drivers.callback.update_duty_cycle = pwm_duty_set_motor3;
        motor->cfg.analog.callback.init = adc_init_motor3;
        motor->cfg.analog.callback.get_value = adc_value_get_motor3;
        motor->cfg.detect.callback.disable_output = disable_all_pwm_output_motor3;
        motor->cfg.detect.callback.user_process = foc_fault_user_process;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
        motor->cfg.control.callback.method.position_pid = motor_position_pi;
#endif
        break;
    default:
        break;
    }

    if (motor_current_uses_sdm(motor_id)) {
        static hpm_mcl_stat_t (*const get_sdm[MOTOR_AXIS_CAPACITY])(mcl_analog_chn_t, int32_t *) = {
            motor_sdm_m0_value_get, motor_sdm_m1_value_get,
            motor_sdm_m2_value_get, motor_sdm_m3_value_get
        };
        motor->cfg.analog.callback.get_value = get_sdm[motor_id];
        motor->cfg.analog.callback.init = motor_sdm_analog_init;
    }
    motor_encoder_bind(motor_id, motor);
    motor->cfg.analog.callback.update_sample_location = analog_update_sample_location;
}

void motor_init(motor_id_t motor_id)
{
    motor_t *motor = s_motor_axis[motor_id].motor;
    motor->cfg.mcl.physical.board.analog[analog_a_current].adc_reference_vol = BLDC_FOC_MOTOR_ADC_REFERENCE_VOLTAGE;
    motor->cfg.mcl.physical.board.analog[analog_a_current].opamp_gain = BLDC_FOC_MOTOR_CURRENT_SENSE_OPAMP_GAIN;
    motor->cfg.mcl.physical.board.analog[analog_a_current].sample_precision = BLDC_FOC_MOTOR_CURRENT_SENSE_ADC_PRECISION;
    motor->cfg.mcl.physical.board.analog[analog_a_current].sample_res = BLDC_FOC_MOTOR_CURRENT_SENSE_RESISTANCE;
    motor->cfg.mcl.physical.board.analog[analog_b_current] =
        motor->cfg.mcl.physical.board.analog[analog_a_current];
    if (motor_current_uses_sdm(motor_id)) {
        motor->cfg.mcl.physical.board.analog[analog_a_current].sample_precision *= SDM_COUNTS_PER_ADC_COUNT;
        motor->cfg.mcl.physical.board.analog[analog_b_current].sample_precision *= SDM_COUNTS_PER_ADC_COUNT;
    }
    motor->cfg.mcl.physical.board.num_current_sample_res = 2;
    motor->cfg.mcl.physical.board.pwm_dead_time_tick = PWM_DEAD_AREA_TICK;
    motor->cfg.mcl.physical.board.pwm_frequency = PWM_FREQUENCY;
    motor->cfg.mcl.physical.board.pwm_reload = PWM_RELOAD;

    motor->cfg.mcl.physical.motor.i_max = BLDC_FOC_MOTOR_RATED_CURRENT;
    motor->cfg.mcl.physical.motor.inertia = BLDC_FOC_MOTOR_ROTOR_INERTIA;
    motor->cfg.mcl.physical.motor.ls = BLDC_FOC_MOTOR_STATOR_INDUCTANCE;
    motor->cfg.mcl.physical.motor.pole_num = BLDC_FOC_MOTOR_POLE_COUNT;
    motor->cfg.mcl.physical.motor.power = BLDC_FOC_MOTOR_RATED_POWER;
    motor->cfg.mcl.physical.motor.res = BLDC_FOC_MOTOR_STATOR_RESISTANCE;
    motor->cfg.mcl.physical.motor.rpm_max = BLDC_FOC_MOTOR_MAX_RPM;
    motor->cfg.mcl.physical.motor.vbus = BLDC_FOC_MOTOR_NOMINAL_VBUS;
    motor->cfg.mcl.physical.motor.flux = BLDC_FOC_MOTOR_FLUX_LINKAGE;
    motor->cfg.mcl.physical.motor.ld = BLDC_FOC_MOTOR_STATOR_INDUCTANCE;
    motor->cfg.mcl.physical.motor.lq = BLDC_FOC_MOTOR_STATOR_INDUCTANCE;

    motor->cfg.mcl.physical.time.adc_sample_ts = MCL_FREQUENCY_TO_PERIOD(PWM_FREQUENCY);
    motor->cfg.mcl.physical.time.current_loop_ts = MCL_FREQUENCY_TO_PERIOD(PWM_FREQUENCY);
    motor->cfg.mcl.physical.time.encoder_process_ts = MCL_FREQUENCY_TO_PERIOD(PWM_FREQUENCY);
    motor->cfg.mcl.physical.time.speed_loop_ts = MCL_FREQUENCY_TO_PERIOD(PWM_FREQUENCY) * MOTOR_SPEED_LOOP_DIVIDER;
    motor->cfg.mcl.physical.time.position_loop_ts = MCL_FREQUENCY_TO_PERIOD(PWM_FREQUENCY) * MOTOR_POSITION_LOOP_DIVIDER;
    motor->cfg.mcl.physical.time.mcu_clock_tick = clock_get_frequency(clock_cpu0);

    motor->cfg.analog.enable_a_current = true;
    motor->cfg.analog.enable_b_current = true;
    memset(motor->cfg.analog.enable_filter, false, MCL_ANALOG_CHN_NUM);
    motor->cfg.analog.enable_vbus = FEATURE_ADC_VBUS_MONITOR;

    motor->cfg.encoder.communication_interval_us = 0;
    motor->cfg.encoder.disable_start_sample_interrupt = true;
    motor->cfg.encoder.period_call_time_s = MCL_FREQUENCY_TO_PERIOD(PWM_FREQUENCY);
    motor->cfg.encoder.precision = BLDC_FOC_ENCODER_COUNTS_PER_REV;
    motor->cfg.encoder.speed_abs_switch_m_t = BLDC_FOC_MOTOR_ENCODER_SPEED_SWITCH_M_T;
    motor->cfg.encoder.speed_cal_method = BLDC_FOC_MOTOR_ENCODER_SPEED_METHOD;
    motor->cfg.encoder.timeout_s = BLDC_FOC_MOTOR_ENCODER_TIMEOUT_S;

    motor->cfg.encoder_iir.section = MOTOR_ENCODER_IIR_SECTIONS;
    motor->cfg.encoder_iir.matrix = motor->cfg.encoder_iir_mat;
    motor->cfg.encoder_iir_mat[0] = (mcl_filter_iir_df1_matrix_t){
        .a1 = BLDC_FOC_MOTOR_ENCODER_IIR_A1_0, .a2 = BLDC_FOC_MOTOR_ENCODER_IIR_A2_0,
        .b0 = BLDC_FOC_MOTOR_ENCODER_IIR_B0_0, .b1 = BLDC_FOC_MOTOR_ENCODER_IIR_B1_0,
        .b2 = BLDC_FOC_MOTOR_ENCODER_IIR_B2_0, .scale = BLDC_FOC_MOTOR_ENCODER_IIR_SCALE_0,
    };
    motor->cfg.encoder_iir_mat[1] = (mcl_filter_iir_df1_matrix_t){
        .a1 = BLDC_FOC_MOTOR_ENCODER_IIR_A1_1, .a2 = BLDC_FOC_MOTOR_ENCODER_IIR_A2_1,
        .b0 = BLDC_FOC_MOTOR_ENCODER_IIR_B0_1, .b1 = BLDC_FOC_MOTOR_ENCODER_IIR_B1_1,
        .b2 = BLDC_FOC_MOTOR_ENCODER_IIR_B2_1, .scale = BLDC_FOC_MOTOR_ENCODER_IIR_SCALE_1,
    };

    float current_pid_gain =
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
                             0.0f;
#else
                             powf(BLDC_FOC_MOTOR_CURRENT_LOOP_BANDWIDTH * 2.0f * MCL_PI, 2.0f) *
                             motor->cfg.mcl.physical.time.current_loop_ts * 1.5f;
#endif
    motor_apply_pid_config(&motor->cfg.control.currentd_pid_cfg,
                           motor->cfg.mcl.physical.motor.ls * current_pid_gain,
                           motor->cfg.mcl.physical.motor.res * current_pid_gain,
                           BLDC_FOC_MOTOR_CURRENT_PID_INTEGRAL_MIN, BLDC_FOC_MOTOR_CURRENT_PID_INTEGRAL_MAX,
                           BLDC_FOC_MOTOR_CURRENT_PID_OUTPUT_MIN, BLDC_FOC_MOTOR_CURRENT_PID_OUTPUT_MAX);
    motor->cfg.control.currentq_pid_cfg.cfg = motor->cfg.control.currentd_pid_cfg.cfg;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    motor->cfg.control.currentd_pid_cfg.cfg.kp = BLDC_FOC_SH60_CURRENT_KP;
    motor->cfg.control.currentd_pid_cfg.cfg.ki = BLDC_FOC_SH60_CURRENT_KI;
    motor->cfg.control.currentq_pid_cfg.cfg.kp = BLDC_FOC_SH60_CURRENT_KP;
    motor->cfg.control.currentq_pid_cfg.cfg.ki = BLDC_FOC_SH60_CURRENT_KI;
#endif
    motor->cfg.control.dead_area_compensation_cfg.cfg.lowpass_k = BLDC_FOC_MOTOR_DEAD_AREA_LOWPASS_K;

    motor_apply_pid_config(&motor->cfg.control.speed_pid_cfg,
                           BLDC_FOC_MOTOR_SPEED_PID_INIT_KP, BLDC_FOC_MOTOR_SPEED_PID_INIT_KI,
                           BLDC_FOC_MOTOR_SPEED_PID_INIT_INTEGRAL_MIN, BLDC_FOC_MOTOR_SPEED_PID_INIT_INTEGRAL_MAX,
                           BLDC_FOC_MOTOR_SPEED_PID_INIT_OUTPUT_MIN, BLDC_FOC_MOTOR_SPEED_PID_INIT_OUTPUT_MAX);
    motor_apply_pid_config(&motor->cfg.control.position_pid_cfg,
                           BLDC_FOC_MOTOR_POSITION_PID_INIT_KP, BLDC_FOC_MOTOR_POSITION_PID_INIT_KI,
                           BLDC_FOC_MOTOR_POSITION_PID_INIT_INTEGRAL_MIN, BLDC_FOC_MOTOR_POSITION_PID_INIT_INTEGRAL_MAX,
                           BLDC_FOC_MOTOR_POSITION_PID_INIT_OUTPUT_MIN, BLDC_FOC_MOTOR_POSITION_PID_INIT_OUTPUT_MAX);
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    motor_apply_pid_config(&motor->cfg.control.speed_pid_cfg,
                           BLDC_FOC_SH60_SPEED_KP, BLDC_FOC_SH60_SPEED_KI,
                           -BLDC_FOC_SH60_SPEED_LIMIT, BLDC_FOC_SH60_SPEED_LIMIT,
                           -BLDC_FOC_SH60_SPEED_LIMIT, BLDC_FOC_SH60_SPEED_LIMIT);
#endif

    motor_configure_axis_callbacks(motor_id, motor);
#if defined(HW_CURRENT_FOC_ENABLE)
    motor->cfg.loop.mode = mcl_mode_hardware_foc;
#else
    motor->cfg.loop.mode = mcl_mode_foc;
#endif
    motor->cfg.loop.enable_speed_loop = true;

    motor->cfg.detect.enable_detect = true;
    motor->cfg.detect.en_submodule_detect.analog = true;
    motor->cfg.detect.en_submodule_detect.drivers = true;
    motor->cfg.detect.en_submodule_detect.encoder = true;
    motor->cfg.detect.en_submodule_detect.loop = true;

#if defined(MCL_HARDWARE_HYBRID_LOOP_ENABLE)
    if (motor_id == MOTOR_ID_0) {
        motor->cfg.loop.mode = mcl_mode_hybrid_foc;
        motor->cfg.hw_loop.clc_cfg.base = BOARD_CLC;
        motor->cfg.hw_loop.callback.clc_convert_input = clc_convert_input;
        motor->cfg.hw_loop.callback.clc_convert_output = clc_convert_output;
        hpm_mcl_hw_loop_init(&motor->hw_loop, &motor->cfg.hw_loop);
        hpm_mcl_enable_clc_hardware_loop(&motor->hw_loop);
    }
#endif

    hpm_mcl_analog_init(&motor->analog, &motor->cfg.analog, &motor->cfg.mcl);
    hpm_mcl_filter_iir_df1_init(&motor->encoder_iir, &motor->cfg.encoder_iir, &motor->encoder_iir_mem[0]);
    hpm_mcl_encoder_init(&motor->encoder, &motor->cfg.mcl, &motor->cfg.encoder, &motor->encoder_iir);
    hpm_mcl_drivers_init(&motor->drivers, &motor->cfg.drivers);
    hpm_mcl_control_init(&motor->control, &motor->cfg.control);
#if defined(MCL_HARDWARE_HYBRID_LOOP_ENABLE)
    hpm_mcl_loop_init(&motor->loop, &motor->cfg.loop, &motor->cfg.mcl,
        &motor->encoder, &motor->analog, &motor->control, &motor->drivers, NULL, &motor->hw_loop);
#else
    hpm_mcl_loop_init(&motor->loop, &motor->cfg.loop, &motor->cfg.mcl,
        &motor->encoder, &motor->analog, &motor->control, &motor->drivers, NULL, NULL);
#endif
    hpm_mcl_detect_init(&motor->detect, &motor->cfg.detect, &motor->loop,
        &motor->encoder, &motor->analog, &motor->drivers);
    hpm_mcl_enable_dq_axis_decoupling(&motor->loop);
    hpm_mcl_enable_dead_area_compensation(&motor->loop);
}
static void motor_update_current_pid(motor_id_t motor_id)
{
    motor_t *motor = s_motor_axis[motor_id].motor;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    motor->cfg.control.currentd_pid_cfg.cfg.kp = BLDC_FOC_SH60_CURRENT_KP;
    motor->cfg.control.currentd_pid_cfg.cfg.ki = BLDC_FOC_SH60_CURRENT_KI;
    motor->cfg.control.currentq_pid_cfg.cfg.kp = BLDC_FOC_SH60_CURRENT_KP;
    motor->cfg.control.currentq_pid_cfg.cfg.ki = BLDC_FOC_SH60_CURRENT_KI;
#else
    float gain = powf(BLDC_FOC_MOTOR_CURRENT_LOOP_BANDWIDTH * 2.0f * MCL_PI, 2.0f) *
                 motor->cfg.mcl.physical.time.current_loop_ts * 1.5f;

    motor->cfg.control.currentd_pid_cfg.cfg.kp = motor->cfg.mcl.physical.motor.ls * gain;
    motor->cfg.control.currentd_pid_cfg.cfg.ki = motor->cfg.mcl.physical.motor.res * gain;
    motor->cfg.control.currentq_pid_cfg.cfg.kp = motor->cfg.control.currentd_pid_cfg.cfg.kp;
    motor->cfg.control.currentq_pid_cfg.cfg.ki = motor->cfg.control.currentd_pid_cfg.cfg.ki;
#endif
}

void motor_speed_loop_para_init(motor_id_t motor_id)
{
    motor_t *motor = s_motor_axis[motor_id].motor;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    motor_apply_pid_config(&motor->cfg.control.speed_pid_cfg,
                           BLDC_FOC_SH60_SPEED_KP, BLDC_FOC_SH60_CSV_SPEED_KI,
                           -BLDC_FOC_SH60_SPEED_LIMIT, BLDC_FOC_SH60_SPEED_LIMIT,
                           -BLDC_FOC_SH60_SPEED_LIMIT, BLDC_FOC_SH60_SPEED_LIMIT);
#else
    motor_apply_pid_config(&motor->cfg.control.speed_pid_cfg,
                           BLDC_FOC_MOTOR_SPEED_PID_SPEED_KP, BLDC_FOC_MOTOR_SPEED_PID_SPEED_KI,
                           BLDC_FOC_MOTOR_SPEED_PID_SPEED_INTEGRAL_MIN, BLDC_FOC_MOTOR_SPEED_PID_SPEED_INTEGRAL_MAX,
                           BLDC_FOC_MOTOR_SPEED_PID_SPEED_OUTPUT_MIN, BLDC_FOC_MOTOR_SPEED_PID_SPEED_OUTPUT_MAX);
#endif
    hpm_mcl_disable_dead_area_compensation(&motor->loop);
    motor_update_current_pid(motor_id);
}

void motor_position_loop_para_init(motor_id_t motor_id)
{
    motor_t *motor = s_motor_axis[motor_id].motor;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    motor_apply_pid_config(&motor->cfg.control.speed_pid_cfg,
                           BLDC_FOC_SH60_SPEED_KP, BLDC_FOC_SH60_SPEED_KI,
                           -BLDC_FOC_SH60_SPEED_LIMIT, BLDC_FOC_SH60_SPEED_LIMIT,
                           -BLDC_FOC_SH60_SPEED_LIMIT, BLDC_FOC_SH60_SPEED_LIMIT);
    motor_apply_pid_config(&motor->cfg.control.position_pid_cfg,
                           BLDC_FOC_SH60_POSITION_KP, 0.0f, 0.0f, 0.0f,
                           -BLDC_FOC_SH60_POSITION_LIMIT, BLDC_FOC_SH60_POSITION_LIMIT);
#else
    motor_apply_pid_config(&motor->cfg.control.speed_pid_cfg,
                           BLDC_FOC_MOTOR_SPEED_PID_POSITION_KP, BLDC_FOC_MOTOR_SPEED_PID_POSITION_KI,
                           BLDC_FOC_MOTOR_SPEED_PID_POSITION_INTEGRAL_MIN, BLDC_FOC_MOTOR_SPEED_PID_POSITION_INTEGRAL_MAX,
                           BLDC_FOC_MOTOR_SPEED_PID_POSITION_OUTPUT_MIN, BLDC_FOC_MOTOR_SPEED_PID_POSITION_OUTPUT_MAX);
    motor_apply_pid_config(&motor->cfg.control.position_pid_cfg,
                           BLDC_FOC_MOTOR_POSITION_PID_RUN_KP, BLDC_FOC_MOTOR_POSITION_PID_RUN_KI,
                           BLDC_FOC_MOTOR_POSITION_PID_RUN_INTEGRAL_MIN, BLDC_FOC_MOTOR_POSITION_PID_RUN_INTEGRAL_MAX,
                           BLDC_FOC_MOTOR_POSITION_PID_RUN_OUTPUT_MIN, BLDC_FOC_MOTOR_POSITION_PID_RUN_OUTPUT_MAX);
#endif
    hpm_mcl_disable_dead_area_compensation(&motor->loop);
    motor_update_current_pid(motor_id);
}
SDK_DECLARE_EXT_ISR_M(BOARD_BLDC_TMR_IRQ, isr_gptmr)
void isr_gptmr(void)
{
    if (gptmr_check_status(BOARD_BLDC_TMR_1MS, GPTMR_CH_CMP_IRQ_MASK(BOARD_BLDC_TMR_CH, BOARD_BLDC_TMR_CMP))) {
        gptmr_clear_status(BOARD_BLDC_TMR_1MS, GPTMR_CH_CMP_IRQ_MASK(BOARD_BLDC_TMR_CH, BOARD_BLDC_TMR_CMP));
        for (motor_id_t motor_id = MOTOR_ID_0; motor_id < MOTOR_ID_MAX; motor_id++) {
            if (motor_ipc_shm_get()->axis_fault[motor_id].reason) continue;
            s_detecting_motor_id = motor_id;
            hpm_mcl_detect_loop(&s_motor_axis[motor_id].motor->detect);
        }
    }
}

typedef struct {
    uint32_t status; /* 1 passed; 2 raw/RX fault; 3 unsettled; 4 response; 5 reserved; 6 current. */
    uint32_t frames_before, frames_after;
    float theta_before, theta_probe, theta_return;
    float response_electrical, return_electrical, max_tail_delta;
    float peak_current;
    float observed_probe_theta;
} motor_alignment_quality_t;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile motor_alignment_quality_t g_motor_alignment_quality[MOTOR_AXIS_CAPACITY];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_motor_alignment_pass_mask;
typedef enum {
    MOTOR_ALIGNMENT_NOT_CHECKED = 0U,
    MOTOR_ALIGNMENT_PASSED = 1U,
    MOTOR_ALIGNMENT_ENCODER_INVALID = 2U,
    MOTOR_ALIGNMENT_UNSTABLE = 3U,
    MOTOR_ALIGNMENT_RESPONSE_RANGE = 4U,
    MOTOR_ALIGNMENT_CURRENT_INVALID = 6U,
} motor_alignment_status_t;
typedef enum {
    MOTOR_ALIGNMENT_PHASE_IDLE = 0U,
    MOTOR_ALIGNMENT_PHASE_HOLD = 1U,
    MOTOR_ALIGNMENT_PHASE_PROBE = 2U,
    MOTOR_ALIGNMENT_PHASE_RESPONSE = 3U,
    MOTOR_ALIGNMENT_PHASE_RETURN = 4U,
    MOTOR_ALIGNMENT_PHASE_RETURN_RECORDED = 5U,
    MOTOR_ALIGNMENT_PHASE_ZERO = 6U,
} motor_alignment_phase_t;

/* Main-owned verification substage: hold/probe/response/return/error/zero. */
static uint32_t s_alignment_probe_phase[MOTOR_AXIS_CAPACITY];

/* Called from main startup and the common ISR. Bounded, nest-safe and no
 * formatting. FaultReset/Disable must not resurrect a failed bridge. */
void motor_axis_stop(uint32_t axis, uint32_t reason, uint32_t stage, uint32_t status)
{
    if (axis >= MOTOR_AXIS_COUNT || reason == MOTOR_AXIS_FAULT_NONE) return;
    static hpm_mcl_stat_t (*const pwm_off[MOTOR_AXIS_CAPACITY])(void) = {
        disable_all_pwm_output_motor0, disable_all_pwm_output_motor1,
        disable_all_pwm_output_motor2, disable_all_pwm_output_motor3,
    };
    PWMV2_Type *const pwm[MOTOR_AXIS_CAPACITY] = {MOTOR0_BLDC_PWM, MOTOR1_BLDC_PWM, MOTOR2_BLDC_PWM, MOTOR3_BLDC_PWM};
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    (void)pwm_off[axis]();
    set_motor_enable((motor_id_t)axis, false);
    hpm_mcl_loop_disable(&s_motor_axis[axis].motor->loop);
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    g_rs485_active_axis_mask &= ~(1U << axis);
    g_rs485_active_encoder_mask &= ~(1U << g_rs485_channel_for_axis[axis]);
    if (g_rs485_active_axis_mask == 0U) g_rs485_startup_ready = 0U;
#endif
    if (shm->axis_fault[axis].reason == MOTOR_AXIS_FAULT_NONE) {
        shm->axis_fault[axis].stage = stage;
        shm->axis_fault[axis].status = status;
        shm->axis_fault[axis].cycle = shm->adc_1ms_tick;
        shm->axis_fault[axis].pwm_irq = pwm[axis]->IRQ_STS;
        MOTOR_IPC_MEM_BARRIER();
        shm->axis_fault[axis].reason = reason;
        shm->axis_fault_mask |= 1U << axis;
    }
    enable_global_irq(irq_state);
}

/* Hardware already seals the originating bridge. core1_ready is published
 * only AFTER startup/alignment and the final all-off handshake; it is not
 * cleared by Disable or FaultReset. No running PWM can precede that phase. */
static void motor_pwm_fault_stop(uint32_t axis, uint32_t status)
{
    if (axis >= MOTOR_AXIS_COUNT) return;
#if MOTOR_PWM_FAULT_LINK_ALL_ENABLE
    if (motor_ipc_shm_get()->core1_ready != 0U) {
        uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
        /* Clear all application enable/mode states AND force all bridges off
         * before publishing the four terminal fault records. */
        force_all_motor_pwm_off();
        motor_axis_stop(axis, MOTOR_AXIS_FAULT_PWM, 0U, status);
        for (uint32_t other = 0U; other < MOTOR_AXIS_COUNT; other++) {
            if (other != axis)
                motor_axis_stop(other, MOTOR_AXIS_FAULT_PWM_LINK, 0U, 1U << axis);
        }
        enable_global_irq(irq_state);
        return;
    }
#endif
    motor_axis_stop(axis, MOTOR_AXIS_FAULT_PWM, 0U, status);
}

static void motor_pwm_fault_poll(void)
{
    PWMV2_Type *const pwm[MOTOR_AXIS_CAPACITY] = {MOTOR0_BLDC_PWM, MOTOR1_BLDC_PWM, MOTOR2_BLDC_PWM, MOTOR3_BLDC_PWM};
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
        if (shm->axis_fault[axis].reason) continue;
        uint32_t status = pwm[axis]->IRQ_STS;
        if ((shm->ocp_fault_latched_mask & (1U << axis)) ||
            ((shm->ocp_fault_armed_mask & (1U << axis)) &&
             (status & PWMV2_IRQ_STS_IRQ_FAULT_MASK)))
            motor_pwm_fault_stop(axis, status);
        else if (motor_foc_get_fault_triggered((motor_id_t)axis))
            motor_axis_stop(axis, MOTOR_AXIS_FAULT_FOC, 0U, motor_foc_get_fault_count((motor_id_t)axis));
    }
}

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
static void rs485_set_active_axes(uint32_t axes)
{
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    axes &= MOTOR_ALL_AXIS_MASK & ~motor_ipc_shm_get()->axis_fault_mask;
    g_rs485_active_axis_mask = axes;
    g_rs485_active_encoder_mask = motor_axis_encoder_mask(axes, g_rs485_channel_for_axis);
    enable_global_irq(irq_state);
}
#endif

/* Main-context failure snapshot only. No logging/formatting in the FOC ISR.
 * Core0 also services this while waiting for startup, before EtherCAT starts. */
static void motor_init_failure_publish(uint32_t axis, uint32_t stage, uint32_t status)
{
    motor_ipc_shared_t *s = motor_ipc_shm_get();
    uint32_t seq = s->init_failure.sequence;
    s->init_failure.sequence = seq + 1U;
    MOTOR_IPC_MEM_BARRIER();
    s->init_failure.axis = axis;
    s->init_failure.stage = stage;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    s->init_failure.reason = g_rs485_shutdown_reason;
#else
    s->init_failure.reason = stage >= MOTOR_INIT_ALIGN_ENABLE &&
        stage <= MOTOR_INIT_ALIGN_VERIFY ? MOTOR_STOP_ALIGNMENT_BASE + axis : 0U;
#endif
    s->init_failure.status = status;
    s->init_failure.quality = 0U;
    s->init_failure.probe_phase = 0U;
    s->init_failure.frames_before = s->init_failure.frames_after = 0U;
    s->init_failure.response = s->init_failure.return_error = 0.0f;
    s->init_failure.tail_delta = s->init_failure.peak_current = 0.0f;
    if (axis < MOTOR_AXIS_COUNT) {
        volatile motor_alignment_quality_t *q = &g_motor_alignment_quality[axis];
        s->init_failure.quality = q->status;
        s->init_failure.probe_phase = s_alignment_probe_phase[axis];
        s->init_failure.frames_before = q->frames_before;
        s->init_failure.frames_after = q->frames_after;
        s->init_failure.response = q->response_electrical;
        s->init_failure.return_error = q->return_electrical;
        s->init_failure.tail_delta = q->max_tail_delta;
        s->init_failure.peak_current = q->peak_current;
    }
    MOTOR_IPC_MEM_BARRIER();
    s->init_failure.sequence = seq + 2U;
}

#if BLDC_FOC_ALIGNMENT_VERIFY_ENABLE
static float alignment_mechanical_delta(float a, float b)
{
    float delta = a - b;
    while (delta > MCL_PI) delta -= MCL_2PI;
    while (delta < -MCL_PI) delta += MCL_2PI;
    return delta;
}

static bool alignment_hold_sample(motor_id_t axis, uint32_t hold_ms, float *theta)
{
    motor_t *motor = s_motor_axis[axis].motor;
    volatile motor_alignment_quality_t *quality = &g_motor_alignment_quality[axis];
    float previous = 0.0f;
    float peak_tail = 0.0f;
    bool have_previous = false;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    const uint8_t channel = g_rs485_channel_for_axis[axis];
    uint32_t previous_frames = g_sei_dma_stats[channel][2];
#endif
    for (uint32_t elapsed = 0U; elapsed < hold_ms; elapsed += 10U) {
        float angle, ia, ib;
        board_delay_ms(10U);
        if ((motor->encoder.cfg->callback.get_theta(&angle) != mcl_success) ||
            !isfinite(angle)) {
            quality->status = MOTOR_ALIGNMENT_ENCODER_INVALID;
            return false;
        }
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
        uint32_t frames = g_sei_dma_stats[channel][2];
        if ((frames == previous_frames) || (g_rs485_shutdown_reason != 0U)) {
            quality->status = MOTOR_ALIGNMENT_ENCODER_INVALID;
            return false;
        }
        previous_frames = frames;
        quality->frames_after = frames;
#endif
        if ((hpm_mcl_analog_get_value(&motor->analog, analog_a_current, &ia) != mcl_success) ||
            (hpm_mcl_analog_get_value(&motor->analog, analog_b_current, &ib) != mcl_success) ||
            !isfinite(ia) || !isfinite(ib)) {
            quality->status = MOTOR_ALIGNMENT_CURRENT_INVALID;
            return false;
        }
        float peak = fmaxf(fabsf(ia), fabsf(ib));
        if (peak > quality->peak_current) quality->peak_current = peak;
        if (peak > 1.5f) {
            quality->status = MOTOR_ALIGNMENT_CURRENT_INVALID;
            return false;
        }
        if (have_previous && (elapsed >= hold_ms - BLDC_FOC_ALIGNMENT_STABLE_WINDOW_MS)) {
            float delta = fabsf(alignment_mechanical_delta(angle, previous) *
                (float)BLDC_FOC_MOTOR_POLE_COUNT);
            if (delta > peak_tail) peak_tail = delta;
        }
        previous = angle;
        have_previous = true;
        *theta = angle;
    }
    if (peak_tail > quality->max_tail_delta) quality->max_tail_delta = peak_tail;
    if (peak_tail > BLDC_FOC_ALIGNMENT_PROBE_STABLE_MAX_RAD) {
        quality->status = MOTOR_ALIGNMENT_UNSTABLE;
        return false;
    }
    return true;
}

static hpm_mcl_stat_t motor_alignment_verify(motor_id_t axis)
{
    motor_t *motor = s_motor_axis[axis].motor;
    volatile motor_alignment_quality_t *quality = &g_motor_alignment_quality[axis];
    mcl_user_value_t id = {.enable = true, .value = BLDC_FOC_ALIGNMENT_PROBE_CURRENT_A};
    mcl_user_value_t iq = {.enable = true, .value = 0.0f};
    float before = 0.0f, probe = 0.0f, returned = 0.0f;
    hpm_mcl_stat_t result = mcl_fail;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    quality->frames_before = g_sei_dma_stats[g_rs485_channel_for_axis[axis]][2];
#endif
    /* force_theta accepts MECHANICAL radians; MCL multiplies by pole pairs. */
    hpm_mcl_encoder_force_theta(&motor->encoder, 0.0f, true);
    hpm_mcl_loop_set_current_d(&motor->loop, id);
    hpm_mcl_loop_set_current_q(&motor->loop, iq);
    s_alignment_probe_phase[axis] = MOTOR_ALIGNMENT_PHASE_HOLD;
    if (!alignment_hold_sample(axis, BLDC_FOC_ALIGNMENT_PROBE_HOLD_MS, &before)) goto done;
    quality->theta_before = before;
    hpm_mcl_encoder_force_theta(&motor->encoder,
        BLDC_FOC_ALIGNMENT_PROBE_ELECTRICAL_RAD / (float)BLDC_FOC_MOTOR_POLE_COUNT, true);
    s_alignment_probe_phase[axis] = MOTOR_ALIGNMENT_PHASE_PROBE;
    if (!alignment_hold_sample(axis, BLDC_FOC_ALIGNMENT_PROBE_MOVE_MS, &probe)) goto done;
    quality->theta_probe = probe;
    quality->observed_probe_theta = motor->encoder.result.theta;
    quality->response_electrical = alignment_mechanical_delta(probe, before) *
        (float)BLDC_FOC_MOTOR_POLE_COUNT;
    s_alignment_probe_phase[axis] = MOTOR_ALIGNMENT_PHASE_RESPONSE;
    if ((quality->response_electrical < BLDC_FOC_ALIGNMENT_PROBE_MIN_RAD) ||
        (quality->response_electrical > BLDC_FOC_ALIGNMENT_PROBE_MAX_RAD)) {
        quality->status = MOTOR_ALIGNMENT_RESPONSE_RANGE;
        goto done;
    }
    hpm_mcl_encoder_force_theta(&motor->encoder, 0.0f, true);
    s_alignment_probe_phase[axis] = MOTOR_ALIGNMENT_PHASE_RETURN;
    if (!alignment_hold_sample(axis, BLDC_FOC_ALIGNMENT_PROBE_RETURN_MS, &returned)) goto done;
    quality->theta_return = returned;
    quality->return_electrical = alignment_mechanical_delta(returned, before) *
        (float)BLDC_FOC_MOTOR_POLE_COUNT;
    s_alignment_probe_phase[axis] = MOTOR_ALIGNMENT_PHASE_RETURN_RECORDED;
    /* Returning under a finite holding current can leave friction/holding
     * hysteresis relative to the first hold. Record that displacement, but
     * do not reject alignment against an arbitrary return-angle threshold.
     * Communication, current, settling and probe-response checks above still
     * apply; establish electrical zero from the settled return position. */
    s_alignment_probe_phase[axis] = MOTOR_ALIGNMENT_PHASE_ZERO;
    result = hpm_mcl_encoder_set_initial_theta(&motor->encoder, returned);
    if (result == mcl_success) quality->status = MOTOR_ALIGNMENT_PASSED;
done:
    /* No retry/automatic enable on failure. Caller forces bridge OFF. */
    id.value = 0.0f;
    /* Release the explicit q-current override: otherwise it masks the speed
     * controller output and a valid alignment is followed by zero torque. */
    iq.enable = false;
    iq.value = 0.0f;
    hpm_mcl_loop_set_current_d(&motor->loop, id);
    hpm_mcl_loop_set_current_q(&motor->loop, iq);
    hpm_mcl_encoder_force_theta(&motor->encoder, 0.0f, false);
    return result;
}
#endif

void motor_angle_align(motor_id_t motor_id)
{
    if (motor_id >= MOTOR_ID_MAX || motor_ipc_shm_get()->axis_fault[motor_id].reason) return;
    g_motor_alignment_pass_mask &= ~(1U << motor_id);
    s_alignment_probe_phase[motor_id] = 0U;
    memset((void *)&g_motor_alignment_quality[motor_id], 0, sizeof(motor_alignment_quality_t));
    mcl_motor_alignment_cfg_t alignment_cfg;
    alignment_cfg.algorithm = mcl_alignment_algorithm_three_stage;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    static const float scale[MOTOR_AXIS_CAPACITY] = {BLDC_FOC_SH60_ALIGNMENT_SCALE_M0,
        BLDC_FOC_SH60_ALIGNMENT_SCALE_M1, BLDC_FOC_SH60_ALIGNMENT_SCALE_M2, BLDC_FOC_SH60_ALIGNMENT_SCALE_M3};
    alignment_cfg.config.three_stage.stage1.d_current = BLDC_FOC_SH60_ALIGNMENT_STAGE1_D_CURRENT * scale[motor_id];
    alignment_cfg.config.three_stage.stage1.q_current = BLDC_FOC_SH60_ALIGNMENT_Q_CURRENT;
    alignment_cfg.config.three_stage.stage1.delay_ms = BLDC_FOC_MOTOR_ALIGNMENT_STAGE1_DELAY_MS;
    alignment_cfg.config.three_stage.stage2.d_current = BLDC_FOC_SH60_ALIGNMENT_STAGE2_D_CURRENT * scale[motor_id];
    alignment_cfg.config.three_stage.stage2.delay_ms = BLDC_FOC_MOTOR_ALIGNMENT_STAGE2_DELAY_MS;
    alignment_cfg.config.three_stage.stage3.d_current = BLDC_FOC_SH60_ALIGNMENT_STAGE3_D_CURRENT * scale[motor_id];
    alignment_cfg.config.three_stage.stage3.delay_ms = BLDC_FOC_MOTOR_ALIGNMENT_STAGE3_DELAY_MS;
    alignment_cfg.config.three_stage.final_delay_ms = BLDC_FOC_MOTOR_ALIGNMENT_FINAL_DELAY_MS;

    motor_t *motor = s_motor_axis[motor_id].motor;
    mcl_control_pid_t *d = &motor->cfg.control.currentd_pid_cfg;
    mcl_control_pid_t *q = &motor->cfg.control.currentq_pid_cfg;
    bool dead_area_was_enabled = motor->loop.cfg->enable_dead_area_compensation;
    /* The fixed low-voltage alignment vector must not be cancelled by the
     * running-current polarity compensation (about 1 V at 48 V/16 kHz).
     * Hardware dead time remains enabled; restore the running setting below. */
    hpm_mcl_disable_dead_area_compensation(&motor->loop);
    static const float voltage_limit[MOTOR_AXIS_CAPACITY] = {BLDC_FOC_SH60_ALIGNMENT_VOLTAGE_M0,
        BLDC_FOC_SH60_ALIGNMENT_VOLTAGE_M1, BLDC_FOC_SH60_ALIGNMENT_VOLTAGE_M2, BLDC_FOC_SH60_ALIGNMENT_VOLTAGE_M3};
    float limit = voltage_limit[motor_id];
    float d_imax = d->cfg.integral_max, d_imin = d->cfg.integral_min;
    float q_imax = q->cfg.integral_max, q_imin = q->cfg.integral_min;
    float d_omax = d->cfg.output_max, d_omin = d->cfg.output_min;
    float q_omax = q->cfg.output_max, q_omin = q->cfg.output_min;
    /* Match the validated 0831 alignment hand-over: do not let the first
     * PWM tick inherit a previous speed/current reference or PI history. */
    motor->loop.exec_ref.id = 0.0f;
    motor->loop.exec_ref.iq = 0.0f;
    motor->loop.exec_ref.speed = 0.0f;
    motor->cfg.control.speed_pid_cfg.integral = 0.0f;
    motor->cfg.control.speed_pid_cfg.error_n1 = 0.0f;
    motor->cfg.control.speed_pid_cfg.error_n2 = 0.0f;
    d->integral = q->integral = 0.0f;
    d->error_n1 = d->error_n2 = 0.0f;
    q->error_n1 = q->error_n2 = 0.0f;
    d->cfg.integral_max = q->cfg.integral_max = limit;
    d->cfg.integral_min = q->cfg.integral_min = -limit;
    d->cfg.output_max = q->cfg.output_max = limit;
    d->cfg.output_min = q->cfg.output_min = -limit;
    hpm_mcl_disable_speed_loop(&motor->loop);
    g_sei_align_active[g_rs485_channel_for_axis[motor_id]] = true;
    rs485_set_active_axes(1U << motor_id);
    memset(motor->encoder_iir_mem, 0, sizeof(motor->encoder_iir_mem));
    motor->encoder.result.speed = 0.0f;
    motor->encoder.result.theta_forecast = motor->encoder.result.theta;
    static hpm_mcl_stat_t (*const pwm_on[MOTOR_AXIS_CAPACITY])(void) = {
        enable_all_pwm_output_motor0, enable_all_pwm_output_motor1,
        enable_all_pwm_output_motor2, enable_all_pwm_output_motor3,
    };
    static hpm_mcl_stat_t (*const pwm_off[MOTOR_AXIS_CAPACITY])(void) = {
        disable_all_pwm_output_motor0, disable_all_pwm_output_motor1,
        disable_all_pwm_output_motor2, disable_all_pwm_output_motor3,
    };
    uint32_t failed_stage = MOTOR_INIT_ALIGN_ENABLE;
    hpm_mcl_stat_t enable_status = pwm_on[motor_id]();
    hpm_mcl_stat_t alignment_status = (enable_status == mcl_success) ?
        hpm_mcl_motor_angle_alignment(&motor->loop, &alignment_cfg) : mcl_fail;
    if (enable_status == mcl_success) failed_stage = MOTOR_INIT_ALIGN_SDK;
#if BLDC_FOC_ALIGNMENT_VERIFY_ENABLE
    if (alignment_status == mcl_success) {
        failed_stage = MOTOR_INIT_ALIGN_VERIFY;
        alignment_status = motor_alignment_verify(motor_id);
    }
#endif
    if (motor_ipc_shm_get()->axis_fault[motor_id].reason) alignment_status = mcl_fail;
    if (alignment_status == mcl_success) g_motor_alignment_pass_mask |= 1U << motor_id;
    (void)pwm_off[motor_id]();
    /* Also covers a failed diagnostic preposition before the SDK routine. */
    mcl_user_value_t zero_d = {.enable = true, .value = 0.0f};
    mcl_user_value_t zero_q = {.enable = false, .value = 0.0f};
    hpm_mcl_loop_set_current_d(&motor->loop, zero_d);
    hpm_mcl_loop_set_current_q(&motor->loop, zero_q);
    hpm_mcl_encoder_force_theta(&motor->encoder, 0.0f, false);
    g_rs485_active_axis_mask = 0U;
    g_rs485_active_encoder_mask = 0U;
    g_sei_align_active[g_rs485_channel_for_axis[motor_id]] = false;
    d->integral = q->integral = 0.0f;
    d->cfg.integral_max = d_imax; d->cfg.integral_min = d_imin;
    q->cfg.integral_max = q_imax; q->cfg.integral_min = q_imin;
    d->cfg.output_max = d_omax; d->cfg.output_min = d_omin;
    q->cfg.output_max = q_omax; q->cfg.output_min = q_omin;
    if (dead_area_was_enabled) hpm_mcl_enable_dead_area_compensation(&motor->loop);
    hpm_mcl_enable_speed_loop(&motor->loop);
    memset(motor->encoder_iir_mem, 0, sizeof(motor->encoder_iir_mem));
    motor->encoder.result.speed = 0.0f;
    motor->encoder.result.theta_forecast = motor->encoder.result.theta;
    if (alignment_status != mcl_success) {
        motor_axis_stop(motor_id, MOTOR_AXIS_FAULT_ALIGNMENT, failed_stage, (uint32_t)alignment_status);
        motor_init_failure_publish(motor_id, failed_stage, (uint32_t)alignment_status);
    }
#else
    motor_t *motor = s_motor_axis[motor_id].motor;
    bool speed_was_enabled = motor->loop.cfg->enable_speed_loop;
    bool position_was_enabled = motor->loop.cfg->enable_position_loop;
    bool dead_area_was_enabled = motor->loop.cfg->enable_dead_area_compensation;
    bool decoupling_was_enabled = motor->loop.cfg->enable_dq_axis_decoupling;
    /* Alignment is a current-only fixed field, not a speed/position command.
     * Do not carry artificial angle-step speed or old PI state into it. */
    hpm_mcl_disable_speed_loop(&motor->loop);
    hpm_mcl_disable_position_loop(&motor->loop);
    hpm_mcl_disable_dead_area_compensation(&motor->loop);
    hpm_mcl_disable_dq_axis_decoupling(&motor->loop);
    motor_encoder_reset_speed(motor_id);
    memset(motor->encoder_iir_mem, 0, sizeof(motor->encoder_iir_mem));
    motor->encoder.result.speed = 0.0f;
    motor->loop.exec_ref.id = motor->loop.exec_ref.iq = motor->loop.exec_ref.speed = 0.0f;
    motor->cfg.control.currentd_pid_cfg.integral = 0.0f;
    motor->cfg.control.currentq_pid_cfg.integral = 0.0f;
    motor->cfg.control.speed_pid_cfg.integral = 0.0f;
    motor->cfg.control.position_pid_cfg.integral = 0.0f;
    motor->cfg.control.currentd_pid_cfg.error_n1 = motor->cfg.control.currentd_pid_cfg.error_n2 = 0.0f;
    motor->cfg.control.currentq_pid_cfg.error_n1 = motor->cfg.control.currentq_pid_cfg.error_n2 = 0.0f;
    motor->cfg.control.speed_pid_cfg.error_n1 = motor->cfg.control.speed_pid_cfg.error_n2 = 0.0f;
    motor->cfg.control.position_pid_cfg.error_n1 = motor->cfg.control.position_pid_cfg.error_n2 = 0.0f;
    alignment_cfg.config.three_stage.stage1.d_current = BLDC_FOC_MOTOR_ALIGNMENT_STAGE1_D_CURRENT;
    alignment_cfg.config.three_stage.stage1.q_current = BLDC_FOC_MOTOR_ALIGNMENT_STAGE1_Q_CURRENT;
    alignment_cfg.config.three_stage.stage1.delay_ms = BLDC_FOC_MOTOR_ALIGNMENT_STAGE1_DELAY_MS;
    alignment_cfg.config.three_stage.stage2.d_current = BLDC_FOC_MOTOR_ALIGNMENT_STAGE2_D_CURRENT;
    alignment_cfg.config.three_stage.stage2.delay_ms = BLDC_FOC_MOTOR_ALIGNMENT_STAGE2_DELAY_MS;
    alignment_cfg.config.three_stage.stage3.d_current = BLDC_FOC_MOTOR_ALIGNMENT_STAGE3_D_CURRENT;
    alignment_cfg.config.three_stage.stage3.delay_ms = BLDC_FOC_MOTOR_ALIGNMENT_STAGE3_DELAY_MS;
    alignment_cfg.config.three_stage.final_delay_ms = BLDC_FOC_MOTOR_ALIGNMENT_FINAL_DELAY_MS;

    hpm_mcl_stat_t alignment_status =
        hpm_mcl_motor_angle_alignment(&s_motor_axis[motor_id].motor->loop, &alignment_cfg);
    uint32_t failed_stage = MOTOR_INIT_ALIGN_SDK;
#if BLDC_FOC_ALIGNMENT_VERIFY_ENABLE
    if (alignment_status == mcl_success) {
        failed_stage = MOTOR_INIT_ALIGN_VERIFY;
        alignment_status = motor_alignment_verify(motor_id);
    }
#endif
    /* Disable the bridge before restoring the normal controller settings. */
    static hpm_mcl_stat_t (*const pwm_off[MOTOR_AXIS_CAPACITY])(void) = {
        disable_all_pwm_output_motor0, disable_all_pwm_output_motor1,
        disable_all_pwm_output_motor2, disable_all_pwm_output_motor3,
    };
    (void)pwm_off[motor_id]();
    /* The QEI ISR visits every axis, including an aligned bridge that is
     * forced off while the remaining axes align. Stop its controller before
     * clearing PI state; otherwise offset/noise winds the current integrators
     * back up and the next enable can start at the voltage limit. */
    hpm_mcl_loop_disable(&motor->loop);
    motor_encoder_reset_speed(motor_id);
    memset(motor->encoder_iir_mem, 0, sizeof(motor->encoder_iir_mem));
    motor->encoder.result.speed = 0.0f;
    motor->encoder.result.theta_forecast = motor->encoder.result.theta;
    motor->cfg.control.currentd_pid_cfg.integral = 0.0f;
    motor->cfg.control.currentq_pid_cfg.integral = 0.0f;
    motor->cfg.control.speed_pid_cfg.integral = 0.0f;
    motor->loop.exec_ref.id = motor->loop.exec_ref.iq = motor->loop.exec_ref.speed = 0.0f;
    if (speed_was_enabled) hpm_mcl_enable_speed_loop(&motor->loop);
    if (position_was_enabled) hpm_mcl_enable_position_loop(&motor->loop);
    if (dead_area_was_enabled) hpm_mcl_enable_dead_area_compensation(&motor->loop);
    if (decoupling_was_enabled) hpm_mcl_enable_dq_axis_decoupling(&motor->loop);
    if (motor_ipc_shm_get()->axis_fault[motor_id].reason) alignment_status = mcl_fail;
    if (alignment_status == mcl_success) {
        g_motor_alignment_pass_mask |= 1U << motor_id;
    } else {
        motor_axis_stop(motor_id, MOTOR_AXIS_FAULT_ALIGNMENT, failed_stage, (uint32_t)alignment_status);
        motor_init_failure_publish(motor_id, failed_stage, (uint32_t)alignment_status);
    }
#endif
}

void mcl_user_delay_us(uint64_t tick)
{
    board_delay_us(tick);
}


static void bldc_foc_motor_prepare(motor_id_t motor_id)
{
    if (!motor_current_uses_sdm(motor_id)) init_adc_pins(motor_id);
    init_pmsm_pwm_pins(motor_id);
    motor_init(motor_id);
}

void motor_control_tick_enable(void)
{
    /* Select one source. All-SDM masks ADC IRQs without accessing ADC
     * registers. Health-owned channels/queues are never modified here. */
    adc_isr_enable();
#if MOTOR_CONTROL_TICK_USES_PWM
    motor_pwm_control_tick_enable();
#if MOTOR_CONTROL_TICK_USES_SDM
    motor_sdm_control_irq_enable();
#endif
#endif
}

static void bldc_foc_motor_activate(motor_id_t motor_id)
{
    if (motor_ipc_shm_get()->axis_fault[motor_id].reason) return;
    const motor_axis_context_t *axis = &s_motor_axis[motor_id];

    if (!motor_current_uses_sdm(motor_id)) axis->adc_midpoint();
    hpm_mcl_loop_enable(&axis->motor->loop);
    motor_angle_align(motor_id);
}

void bldc_foc_motor_init(void)
{
    motor_clock_hz = clock_get_frequency(BOARD_BLDC_QEI_CLOCK_SOURCE);
#if defined(MCL_HARDWARE_HYBRID_LOOP_ENABLE)
    clc_init();
#endif
    for (motor_id_t motor_id = MOTOR_ID_0; motor_id < MOTOR_ID_MAX; motor_id++) {
        bldc_foc_motor_prepare(motor_id);
    }

#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
    (void)disable_all_pwm_output_motor0();
    (void)disable_all_pwm_output_motor1();
    (void)disable_all_pwm_output_motor2();
    (void)disable_all_pwm_output_motor3();
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    MOTOR_IPC_MEM_BARRIER();
    shm->motor_peripherals_ready = 1U;
    MOTOR_IPC_MEM_BARRIER();
    uint32_t protection_wait = 0U;
    while ((!shm->ocp_stage1_ready || shm->ocp_fault_armed_mask != MOTOR_ALL_AXIS_MASK) && protection_wait < MOTOR_PROTECTION_READY_TIMEOUT_US) {
        MOTOR_IPC_MEM_BARRIER();
        board_delay_us(MOTOR_STARTUP_POLL_INTERVAL_US);
        protection_wait += MOTOR_STARTUP_POLL_INTERVAL_US;
    }
    if (!shm->ocp_stage1_ready || shm->ocp_fault_armed_mask != MOTOR_ALL_AXIS_MASK) {
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
        g_rs485_shutdown_reason = MOTOR_STOP_PROTECTION;
#endif
        motor_init_failure_publish(MOTOR_AXIS_COUNT, MOTOR_INIT_PROTECTION, 1U);
        return;
    }
    pwm_sync_all_init();
    pwm_sync_all_start();
    motor_sdm_m0_monitor_init();
    motor_sdm_m1_monitor_init();
    motor_sdm_m2_monitor_init();
    motor_sdm_m3_monitor_init();
    for (motor_id_t motor_id = MOTOR_ID_0; motor_id < MOTOR_ID_MAX; motor_id++) {
        if (!motor_current_uses_sdm(motor_id)) s_motor_axis[motor_id].adc_midpoint();
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
        hpm_mcl_loop_enable(&s_motor_axis[motor_id].motor->loop);
        /* Match the validated SH60 bring-up before any axis alignment. */
        hpm_mcl_disable_dq_axis_decoupling(&s_motor_axis[motor_id].motor->loop);
        /* Keep the four RS485 axes consistent. M0's legacy software polarity
         * compensation reversed low-speed torque in the protected board test;
         * retain the PWM hardware dead time, without this duty correction. */
        hpm_mcl_disable_dead_area_compensation(&s_motor_axis[motor_id].motor->loop);
#endif
    }
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    g_rs485_active_axis_mask = 0U;
    g_rs485_active_encoder_mask = 0U;
    g_rs485_startup_ready = 0U;
    g_rs485_shutdown_reason = 0U;
    g_rs485_shutdown_cycle = 0U;
#endif
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
        if (motor_current_uses_sdm(axis) && !motor_sdm_calibrate_zero(axis)) {
            motor_axis_stop(axis, MOTOR_AXIS_FAULT_SDM_ZERO, MOTOR_INIT_SDM_ZERO, 1U);
            motor_init_failure_publish(axis, MOTOR_INIT_SDM_ZERO, 1U);
        }
    }
    motor_pwm_sdm_trigger_route(false);
    motor_sdm_pwm_receive_config(true);
    motor_pwm_sdm_trigger_route(true);
    motor_control_tick_enable();
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
        if (!motor_current_uses_sdm(axis) || shm->axis_fault[axis].reason) continue;
        uint32_t waited = 0U;
        while (!motor_sdm_pwm_ready(axis) && waited < SDM_PWM_READY_TIMEOUT_US) {
            board_delay_us(MOTOR_STARTUP_POLL_INTERVAL_US);
            waited += MOTOR_STARTUP_POLL_INTERVAL_US;
        }
        if (!motor_sdm_pwm_ready(axis)) {
            motor_axis_stop(axis, MOTOR_AXIS_FAULT_SDM_SYNC, MOTOR_INIT_SDM_SYNC, 1U);
            motor_init_failure_publish(axis, MOTOR_INIT_SDM_SYNC, 1U);
        }
    }
    timer_init();
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    motor_sei_dma_chain_start();
    /* One bounded discovery window for all four channels. Missing channels
     * are axis-local; no bridge is energized while discovery is pending. */
    (void)motor_sei_dma_chain_wait_first_samples(motor_axis_encoder_mask(MOTOR_ALL_AXIS_MASK, g_rs485_channel_for_axis),
                                               MOTOR_ENCODER_FIRST_FRAME_TIMEOUT_US);
    if (g_sei_dma_chain_error) {
        g_rs485_shutdown_reason = MOTOR_STOP_DMA_CHAIN | g_sei_dma_chain_error;
        motor_init_failure_publish(MOTOR_AXIS_COUNT, MOTOR_INIT_ENCODER_FIRST, g_sei_dma_chain_error);
        return; /* Shared GPTMR/DE engine or protocol self-check failure. */
    }
    uint32_t present_channels = g_sei_dma_chain_first_valid_mask &
        ~motor_sei_dma_chain_stale_mask(SEI_DMA_CHAIN_STALE_TICKS);
    uint32_t candidates = motor_axis_from_encoder_mask(present_channels, g_rs485_channel_for_axis);
    for (motor_id_t axis = MOTOR_ID_0; axis < MOTOR_ID_MAX; axis++) {
        if (!(candidates & (1U << axis))) {
            motor_axis_stop(axis, MOTOR_AXIS_FAULT_ENCODER_MISSING, MOTOR_INIT_ENCODER_FIRST,
                            g_sei_dma_channel_error[g_rs485_channel_for_axis[axis]]);
        }
        if (shm->axis_fault[axis].reason) continue;
        motor_angle_align(axis);
        if (g_rs485_shutdown_reason || g_sei_dma_chain_error) {
            if (!g_rs485_shutdown_reason) g_rs485_shutdown_reason = MOTOR_STOP_DMA_CHAIN | g_sei_dma_chain_error;
            rs485_set_active_axes(0U);
            g_rs485_startup_ready = 0U;
            force_all_motor_pwm_off();
            return; /* A shared transport failure may occur during alignment. */
        }
        if (shm->axis_fault[axis].reason) continue;
        motor_position_set_zero(axis);
        if (!*s_motor_axis[axis].position_zero_valid) {
            motor_axis_stop(axis, MOTOR_AXIS_FAULT_MECHANICAL_ZERO, MOTOR_INIT_MECHANICAL_ZERO, 1U);
            motor_init_failure_publish(axis, MOTOR_INIT_MECHANICAL_ZERO, 1U);
        }
    }
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    uint32_t ready = motor_axis_ready_mask(candidates, g_motor_alignment_pass_mask, shm->axis_fault_mask);
    rs485_set_active_axes(ready);
    g_rs485_startup_ready = ready != 0U;
    enable_global_irq(irq_state);

#else
    /* QEI+SDM uses the same calibrated/synchronous current front end,
     * then the released QEI alignment and motor parameters. */
    for (motor_id_t axis = MOTOR_ID_0; axis < MOTOR_ID_MAX; axis++) {
        bldc_foc_motor_activate(axis);
    }
#endif

#else

    /* The QEI/ADC profile retains its existing ADC3 execution source. */
    motor_control_tick_enable();
    timer_init();

    for (motor_id_t motor_id = MOTOR_ID_0; motor_id < MOTOR_ID_MAX; motor_id++) {
        bldc_foc_motor_activate(motor_id);
    }
#endif
}
static void motor_reset_encoder_speed(motor_id_t motor_id)
{
    motor_encoder_reset_speed(motor_id);
}

void motor_speed_set(motor_id_t motor_id, float speed)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    float previous_ref = s_motor_axis[motor_id].user_speed->value;
#endif
    motor_speed_loop_para_init(motor_id);
    s_motor_axis[motor_id].user_speed->enable = true;
    s_motor_axis[motor_id].user_speed->value =
        speed * BLDC_FOC_COMMAND_DIRECTION * MCL_2PI;
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    float ref = s_motor_axis[motor_id].user_speed->value;
    if (fabsf(ref) < BLDC_FOC_SH60_SPEED_REF_ZERO_EPS_RAD_S) {
        s_motor_axis[motor_id].motor->cfg.control.speed_pid_cfg.integral = 0.0f;
    } else if ((fabsf(previous_ref) < BLDC_FOC_SH60_SPEED_REF_ZERO_EPS_RAD_S) || (previous_ref * ref < 0.0f)) {
        /* Small external position corrections must not inject the full
         * breakaway seed; sustained friction torque belongs to the PI. */
        float bias = fminf(BLDC_FOC_SH60_START_IQ_BIAS,
            BLDC_FOC_SH60_SPEED_KP * fabsf(ref));
        s_motor_axis[motor_id].motor->cfg.control.speed_pid_cfg.integral =
            (ref < 0.0f) ? -bias : bias;
    }
#endif
    hpm_mcl_loop_set_speed(&s_motor_axis[motor_id].motor->loop,
                           *s_motor_axis[motor_id].user_speed);
}

void motor_position_set_zero(motor_id_t motor_id)
{
    if (motor_id >= MOTOR_ID_MAX) {
        return;
    }
    const motor_axis_context_t *axis = &s_motor_axis[motor_id];
    motor_t *motor = axis->motor;
#if (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) && (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    int64_t raw;
    float direction;
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    if (!motor_sei_dma_chain_get_position_count(g_rs485_channel_for_axis[motor_id], &raw, &direction)) {
        *axis->position_zero_valid = false;
        enable_global_irq(irq_state);
        return;
    }
    s_rs485_zero_count[motor_id] = raw;
    /* Compatibility/diagnostic float zero only; control and published
     * position subtract the exact captured integer mechanical zero. */
    *axis->absolute_position_theta = (float)((double)raw * direction * MOTOR_RADIANS_PER_TURN /
                                            MOTOR_POSITION_RS485_COUNTS_PER_REV);
    *axis->position_zero_valid = true;
    s_rs485_target_valid[motor_id] = false;
    s_rs485_integer_position[motor_id] = false;
    enable_global_irq(irq_state);
#else
    float relative_theta;
    /* Read into a local variable: the ISR must never observe a temporary
     * cleared offset or a callback writing directly into its own offset.
     * The callback returns raw - old_zero, so add old_zero to recover raw. */
    if (hpm_mcl_encoder_get_absolute_theta(&motor->encoder, &relative_theta) != mcl_success ||
        !isfinite(relative_theta)) {
        *axis->position_zero_valid = false;
        return;
    }
    float zero_theta = *axis->absolute_position_theta + relative_theta;
    if (!isfinite(zero_theta)) {
        *axis->position_zero_valid = false;
        return;
    }
    *axis->absolute_position_theta = zero_theta;
    *axis->position_zero_valid = true;
#endif
    motor_reset_encoder_speed(motor_id);
    memset(motor->encoder_iir_mem, 0, sizeof(motor->encoder_iir_mem));
    motor->encoder.result.speed = 0.0f;
    motor->cfg.control.position_pid_cfg.integral = 0.0f;
    motor->cfg.control.speed_pid_cfg.integral = 0.0f;
    s_previous_position_speed_ref[motor_id] = 0.0f;
}

void motor_position_set_rad(motor_id_t motor_id, float position_rad)
{
#if (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) && (SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN)
    s_rs485_integer_position[motor_id] = false; /* legacy/offline radian API */
#endif
    const motor_axis_context_t *axis = &s_motor_axis[motor_id];
    motor_t *motor = axis->motor;
    if (!*axis->position_zero_valid) {
        motor_position_set_zero(motor_id);
        if (!*axis->position_zero_valid) {
            return;
        }
    }

    motor_position_loop_para_init(motor_id);
    motor->cfg.control.position_pid_cfg.integral = 0.0f;
    motor->cfg.control.speed_pid_cfg.integral = 0.0f;
    axis->user_speed->enable = false;
    hpm_mcl_loop_set_speed(&motor->loop, *axis->user_speed);
    hpm_mcl_enable_position_loop(&motor->loop);
    axis->user_position->enable = true;
    axis->user_position->value = position_rad * BLDC_FOC_COMMAND_DIRECTION;
    hpm_mcl_loop_set_position(&motor->loop, *axis->user_position);
}

void motor_position_set(motor_id_t motor_id, float position)
{
    motor_position_set_rad(motor_id,
        position * MCL_2PI / (float)BLDC_FOC_ENCODER_COUNTS_PER_REV);
}


/* Feedback-independent 16 kHz control: ADC/PWM drivers only acknowledge
 * their own interrupt source and call this entry. Historical adc_* IPC
 * counter names are retained for shared-memory ABI compatibility. */
extern void motor_foc_latch_feedback_fault(uint32_t axis);
/* A forced alignment field has zero speed. Raw/forced angle steps must not
 * produce a forecast rotation of the voltage vector during alignment. */
static inline void motor_encoder_process_current_cycle(motor_t *motor)
{
    (void)hpm_mcl_encoder_process(&motor->encoder,
        motor->cfg.mcl.physical.time.mcu_clock_tick / PWM_FREQUENCY);
    if (motor->encoder.force_set_theta.enable) {
        motor->encoder.result.speed = 0.0f;
        motor->encoder.result.theta_forecast = motor->encoder.result.theta;
    }
}
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile motor_feedback_fault_diag_t g_motor_feedback_fault_diag[MOTOR_AXIS_CAPACITY];

extern motor_t motor0;
extern motor_t motor1;
extern motor_t motor2;
extern motor_t motor3;
volatile uint32_t isr_count_motor0 = 0;
volatile uint32_t isr_count_motor1 = 0;
volatile uint32_t isr_count_motor2 = 0;
volatile uint32_t isr_count_motor3 = 0;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
/* Retained debugger symbols; zero when ENABLE_ISR_TIMING=0. */
volatile uint32_t g_motor_isr_timing[8];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_motor_isr_stage[16];
/* RAM-only peak evidence, never printed periodically. Update only with all
 * four loops enabled after startup; remains stable when stopped for reading.
 * [0]=ISR ticks, [1]=IPC ticks, [2]=entry gap, [3..8]=six cumulative stages,
 * [9]=cycle, [10]=valid. Items 0..10 exclude final bookkeeping/IRQ epilogue.
 * [11]=independent common-body peak including preceding bookkeeping;
 * excludes source status/ack and IRQ entry/exit. Not a hardware WCET proof. */
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile uint32_t g_motor_active_isr_peak[12];
void motor_control_tick(void)
{
#if ENABLE_ISR_TIMING && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
    uint32_t body_entry = motor_rt_tick32();
#endif
    { /* Shared control body: called exactly once per selected hardware tick. */
#if ENABLE_ISR_TIMING && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
        uint32_t sdm_isr_entry = motor_rt_tick32();
        static uint32_t sdm_previous_entry;
        uint32_t sdm_entry_gap = sdm_isr_entry - sdm_previous_entry;
        sdm_previous_entry = sdm_isr_entry;
#endif
        isr_count_motor0++;
        motor_pwm_fault_poll();


#if MOTOR_CURRENT_ALL_SDM
        motor_sdm_cycle_begin();
        motor_sdm_m0_monitor_sample();
        motor_sdm_m1_monitor_sample();
        motor_sdm_m2_monitor_sample();
        motor_sdm_m3_monitor_sample();
        motor_sdm_pwm_cycle_check();
        motor_t *const sdm_motors[MOTOR_AXIS_CAPACITY] = {&motor0, &motor1, &motor2, &motor3};
        PWMV2_Type *const sdm_pwms[MOTOR_AXIS_CAPACITY] = {MOTOR0_BLDC_PWM, MOTOR1_BLDC_PWM, MOTOR2_BLDC_PWM, MOTOR3_BLDC_PWM};
        uint32_t feedback_fault = 0U;
        for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
            if (motor_current_uses_sdm(axis) &&
                motor_sdm_feedback_active(axis)) {
                uint32_t source = 0U;
                uint32_t pwm_irq = sdm_pwms[axis]->IRQ_STS;
                /* Current amplitude protection is provided by hardware FAULT.
                 * Keep SDM data validity independent of the parallel ADC. */
                if (!motor_sdm_feedback_valid(axis)) source |= MOTOR_FEEDBACK_SOURCE_SDM_INVALID;
                if (pwm_irq & PWMV2_IRQ_STS_IRQ_FAULT_MASK) source |= MOTOR_FEEDBACK_SOURCE_PWM_FAULT;
                if (source == 0U) continue;
                volatile motor_feedback_fault_diag_t *diag = &g_motor_feedback_fault_diag[axis];
                if (!diag->latched) {
                    diag->source = source;
                    diag->cycle = isr_count_motor0;
                    diag->pwm_irq = pwm_irq;
                    diag->sdm_fault = motor_sdm_feedback_fault_mask(axis);
                    diag->adc_valid = 0U;
                    diag->adc_u_ma = 0;
                    diag->adc_v_ma = 0;
                    MOTOR_IPC_MEM_BARRIER();
                    diag->latched = 1U;
                }
                feedback_fault |= 1U << axis;
                motor_foc_latch_feedback_fault(axis);
                hpm_mcl_loop_disable(&sdm_motors[axis]->loop);
            }
        }
        for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
            if (feedback_fault & (1U << axis)) {
                /* A PWM FAULT may arrive after the entry poll, during SDM
                 * reads. Preserve its class so runtime linking is not lost. */
                if (g_motor_feedback_fault_diag[axis].source & MOTOR_FEEDBACK_SOURCE_PWM_FAULT)
                    motor_pwm_fault_stop(axis, g_motor_feedback_fault_diag[axis].pwm_irq);
                else
                    motor_axis_stop(axis, MOTOR_AXIS_FAULT_CURRENT, 0U, motor_sdm_feedback_fault_mask(axis));
            }
        }
#endif /* MOTOR_CURRENT_ALL_SDM */
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#if ENABLE_ISR_TIMING
        uint32_t stage[6];
        stage[0] = motor_rt_tick32() - sdm_isr_entry;
#endif
        motor_sei_foc_begin_cycle();
        motor_sei_dma_bench_service();
        uint32_t stale_channels = motor_sei_dma_chain_stale_mask(SEI_DMA_CHAIN_STALE_TICKS) &
                                  g_rs485_active_encoder_mask;
        if (stale_channels) {
            motor_sei_dma_diag_freeze(stale_channels);
            uint32_t stale_axes = motor_axis_from_encoder_mask(stale_channels, g_rs485_channel_for_axis);
            for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++)
                if (stale_axes & (1U << axis))
                    motor_axis_stop(axis, MOTOR_AXIS_FAULT_ENCODER_STALE, 0U, stale_channels);
        }
        if (g_sei_dma_chain_error && g_rs485_active_axis_mask) {
            /* Shared DMA timer/DE transport cannot guarantee any encoder. */
            g_rs485_shutdown_cycle = isr_count_motor0;
            g_rs485_shutdown_reason = MOTOR_STOP_DMA_CHAIN | g_sei_dma_chain_error;
            g_rs485_active_axis_mask = g_rs485_active_encoder_mask = 0U;
            g_rs485_startup_ready = 0U;
            force_all_motor_pwm_off();
        }
#if ENABLE_ISR_TIMING
        stage[1] = motor_rt_tick32() - sdm_isr_entry;
#endif
        if (g_rs485_active_axis_mask & 1U) {
            g_sei_in_foc_isr[g_rs485_channel_for_axis[0]] = true;
            motor_encoder_process_current_cycle(&motor0);
            hpm_mcl_loop(&motor0.loop);
            g_sei_in_foc_isr[g_rs485_channel_for_axis[0]] = false;
        }
#if ENABLE_ISR_TIMING
        stage[2] = motor_rt_tick32() - sdm_isr_entry;
#endif
        if (g_rs485_active_axis_mask & 2U) {
            g_sei_in_foc_isr[g_rs485_channel_for_axis[1]] = true;
            motor_encoder_process_current_cycle(&motor1);
            hpm_mcl_loop(&motor1.loop);
            g_sei_in_foc_isr[g_rs485_channel_for_axis[1]] = false;
        }
#if ENABLE_ISR_TIMING
        stage[3] = motor_rt_tick32() - sdm_isr_entry;
#endif
        if (g_rs485_active_axis_mask & 4U) {
            g_sei_in_foc_isr[g_rs485_channel_for_axis[2]] = true;
            motor_encoder_process_current_cycle(&motor2);
            hpm_mcl_loop(&motor2.loop);
            g_sei_in_foc_isr[g_rs485_channel_for_axis[2]] = false;
        }
#if ENABLE_ISR_TIMING
        stage[4] = motor_rt_tick32() - sdm_isr_entry;
#endif
        if (g_rs485_active_axis_mask & 8U) {
            g_sei_in_foc_isr[g_rs485_channel_for_axis[3]] = true;
            motor_encoder_process_current_cycle(&motor3);
            hpm_mcl_loop(&motor3.loop);
            g_sei_in_foc_isr[g_rs485_channel_for_axis[3]] = false;
        }
#if ENABLE_ISR_TIMING
        stage[5] = motor_rt_tick32() - sdm_isr_entry;
#endif
#if ENABLE_ISR_TIMING
        for (uint32_t i = 0; i < 6U; i++) g_motor_isr_stage[i] = stage[i];
#endif
#else

        /* All axes still run in one current-control ISR. With shifted
         * carriers, service the earliest PWM reload first so a late axis
         * does not apply its voltage one extra carrier period later. */
        motor_t *const motors[MOTOR_AXIS_CAPACITY] = {&motor0, &motor1, &motor2, &motor3};
        const uint8_t *order = motor_pwm_control_order();
        for (uint32_t slot = 0U; slot < MOTOR_AXIS_COUNT; slot++) {
            if (motor_ipc_shm_get()->axis_fault[order[slot]].reason) continue;
            motor_t *motor = motors[order[slot]];
            motor_encoder_process_current_cycle(motor);
            hpm_mcl_loop(&motor->loop);
        }

#endif

        /* Sync ISR count: all four processed in one ISR cycle */
        isr_count_motor1 = isr_count_motor0;
        isr_count_motor2 = isr_count_motor0;
        isr_count_motor3 = isr_count_motor0;

#ifdef CORE1_BUILD
        /* 1-second tick: PWM_FREQUENCY = 16000 Hz, so every 16000 ISR
         * cycles increment the shared 1s counter for core0 print rate
         * control.  Also increment a 1ms counter every 16 cycles for
         * EtherCAT PDO cycle simulation. */
        {
            static uint32_t s_adc_tick_div = 0;
            /* Local 10 ms phase; shared tick remains the published heartbeat. */
            static uint32_t s_health_ms_div = 0;
#if ENABLE_ISR_TIMING && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
            uint32_t pre_ipc = motor_rt_tick32();
#endif
            s_adc_tick_div++;
            const uint32_t service_phase = s_adc_tick_div % MOTOR_IPC_TICKS_PER_SERVICE;
            motor_ipc_shared_t *shm = motor_ipc_shm_get();
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
            /* 1 kHz in both directions, but not in the same 62.5 us ISR.
             * Commands/watchdog keep phase zero; feedback follows 0.5 ms
             * later. No FOC, SDM/PWM-SYNC or encoder sampling phase changes. */
            if (service_phase == MOTOR_IPC_FEEDBACK_PHASE_TICKS) {
                motor_ipc_shm_rt_feedback_isr();
            }
#endif
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
            /* Keep the 10 ms board-health acquisition out of both 1 kHz IPC
             * phases. Same frequency, 0.25 ms later; no protection bypass. */
            if (service_phase == MOTOR_HEALTH_PHASE_TICKS &&
                s_health_ms_div == 0U) {
                board_health_adc_sample_10ms();
            }
#endif
            if (service_phase == 0) {
                shm->adc_1ms_tick++;
                if (++s_health_ms_div >= MOTOR_HEALTH_SAMPLE_PERIOD_MS)
                    s_health_ms_div = 0U;
                /* The real-time IPC hand-off belongs here, at a bounded
                 * phase of the sole current-control ISR that already processes all four
                 * motors.  Foreground IPC work cannot therefore freeze the
                 * applied command or PDO feedback. */
                /* Commissioning owns motor commands directly.  Core0 may
                 * publish an all-disabled EtherCAT image in the background;
                 * applying it here would cancel each offline speed request. */
                motor_ipc_shm_rt_tick_isr();
                g_motor_ipc_cycle_flag = 1U;
#if BLDC_FOC_MOTOR_PROFILE != BLDC_FOC_MOTOR_PROFILE_SH60_RS485
                if (s_health_ms_div == 0U) {
                    board_health_adc_sample_10ms();
                }
#endif
            }
            if (s_adc_tick_div >= PWM_FREQUENCY) {
                s_adc_tick_div = 0;
                shm->adc_1s_tick++;
            }
            MOTOR_IPC_MEM_BARRIER();
#if ENABLE_ISR_TIMING && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
            uint32_t end = motor_rt_tick32();
            uint32_t total = end - sdm_isr_entry, ipc = end - pre_ipc;
            g_motor_isr_timing[0] = total;
            g_motor_isr_timing[1] = ipc;
            g_motor_isr_timing[2] = pre_ipc - sdm_isr_entry;
            g_motor_isr_timing[3] = sdm_entry_gap;
            if (total > g_motor_isr_timing[4]) g_motor_isr_timing[4] = total;
            if (ipc > g_motor_isr_timing[5]) g_motor_isr_timing[5] = ipc;
            if (isr_count_motor0 > 1U && sdm_entry_gap > g_motor_isr_timing[6])
                g_motor_isr_timing[6] = sdm_entry_gap;
            g_motor_isr_timing[7]++;
            if (g_rs485_startup_ready && !g_rs485_shutdown_reason &&
                motor_configured_loops_enabled() &&
                total > g_motor_active_isr_peak[0]) {
                g_motor_active_isr_peak[10] = 0U;
                g_motor_active_isr_peak[0] = total;
                g_motor_active_isr_peak[1] = ipc;
                g_motor_active_isr_peak[2] = sdm_entry_gap;
                for (uint32_t i = 0U; i < 6U; i++)
                    g_motor_active_isr_peak[3U + i] = stage[i];
                g_motor_active_isr_peak[9] = isr_count_motor0;
                MOTOR_IPC_MEM_BARRIER();
                g_motor_active_isr_peak[10] = 1U;
            }
#endif
        }
#endif
    }
#if ENABLE_ISR_TIMING && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
    if (g_rs485_startup_ready && !g_rs485_shutdown_reason &&
        motor_configured_loops_enabled()) {
        /* Includes all preceding common-body timing bookkeeping, but not
         * source status/ack or IRQ wrapper entry/exit; not a WCET proof. */
        uint32_t body = motor_rt_tick32() - body_entry;
        if (body > g_motor_active_isr_peak[11]) g_motor_active_isr_peak[11] = body;
    }
#endif
}
