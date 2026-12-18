#include "motor_hardware_config.h"
/*
 * Copyright (c) 2023-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "motor_qei_drv.h"
#include "motor_drv_encoder.h"
#include "hpm_mcl_abz.h"
#include "../control/bldc_foc.h"
#include "motor_drv_pwm.h"
#include "hpm_csr_drv.h"
#if defined(HPMSOC_HAS_HPMSDK_QEIV2)
#include "hpm_qeiv2_drv.h"
#endif

/* ---------------------------------------------------------------------------
 * Multi-turn accumulator helpers.
 *
 * encoder_get_abs_theta_motorN() is reached from two contexts that preempt
 * each other: the ADC ISR (16 kHz, hpm_mcl_loop -> position loop) and the
 * Core1 main loop (~1 kHz, motor_ipc_shm_poll).  The per-axis accumulator
 * below is read-modify-write state, so the whole step runs with interrupts
 * masked; the critical section covers a handful of instructions only and is
 * nest-safe.
 * 多圈累加器辅助函数。encoder_get_abs_theta_motorN() 会被两个互相抢占的上下文
 * 调用：ADC 中断（16 kHz，hpm_mcl_loop → 位置环）与 Core1 主循环（约 1 kHz，
 * motor_ipc_shm_poll）。下面每轴的累加器是读-改-写状态，因此整个 step 在屏蔽中断
 * 下执行；临界区只覆盖几条指令，且嵌套安全。
 * ------------------------------------------------------------------------- */
static inline uint32_t encoder_abs_lock(void)
{
    uint32_t saved = read_csr(CSR_MSTATUS) & CSR_MSTATUS_MIE_MASK;

    clear_csr(CSR_MSTATUS, CSR_MSTATUS_MIE_MASK);
    return saved;
}

static inline void encoder_abs_unlock(uint32_t saved)
{
    if (saved != 0U) {
        set_csr(CSR_MSTATUS, CSR_MSTATUS_MIE_MASK);
    }
}

/* Fold one hardware phase-count sample into the signed multi-turn count.
 * 把一次硬件相计数采样并入带符号的多圈计数。
 * The count is 64-bit: a 32-bit accumulator wraps after 2^31 counts, i.e. after
 * ~536k revolutions, which a continuously rotating axis reaches in a few hours.
 * 计数用 64 位：32 位累加器在 2^31 计数后回卷（约 53.6 万转），连续旋转的轴几小时
 * 即可到达。 */
static int64_t encoder_abs_step(QEIV2_Type *base, uint32_t *previous,
                                int64_t *accumulated, bool *valid)
{
    uint32_t count = qeiv2_get_current_phase_phcnt(base);

    if (!*valid) {
        *previous = count;
        *valid = true;
    } else {
        int32_t delta = (int32_t)count - (int32_t)(*previous);
        int32_t half_count = (int32_t)(BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV / 2U);

        if (delta > half_count) {
            delta -= (int32_t)BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV;
        } else if (delta < -half_count) {
            delta += (int32_t)BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV;
        }
        *accumulated += delta;
        *previous = count;
    }

    return *accumulated;
}

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
static uint32_t motor0_abs_previous_count;
static int64_t motor0_abs_accumulated_count;
static bool motor0_abs_count_valid;
static float motor0_speed_previous_theta;
static float motor0_speed_accumulated_theta;
static float motor0_speed_last;
static uint32_t motor0_speed_sample_count;
static bool motor0_speed_valid;
#endif

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
void encoder_reset_speed_motor0(void)
{
    motor0_speed_previous_theta = 0.0f;
    motor0_speed_accumulated_theta = 0.0f;
    motor0_speed_last = 0.0f;
    motor0_speed_sample_count = 0U;
    motor0_speed_valid = false;
}

hpm_mcl_stat_t encoder_process_speed_motor0(float theta, float *speed, float *theta_forecast)
{
    const uint32_t sample_window = MOTOR_QEI_SPEED_WINDOW_SAMPLES;

    if (!motor0_speed_valid) {
        motor0_speed_previous_theta = theta;
        motor0_speed_valid = true;
    } else {
        motor0_speed_accumulated_theta +=
            MCL_GET_ANGLE_DELTA(theta - motor0_speed_previous_theta, MCL_2PI);
        motor0_speed_previous_theta = theta;
        motor0_speed_sample_count++;

        if (motor0_speed_sample_count >= sample_window) {
            motor0_speed_last = motor0_speed_accumulated_theta /
                                ((float)sample_window / (float)PWM_FREQUENCY);
            motor0_speed_accumulated_theta = 0.0f;
            motor0_speed_sample_count = 0U;
        }
    }

    *speed = motor0_speed_last;
    *theta_forecast = theta;
    return mcl_success;
}
#endif

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
static uint32_t motor1_abs_previous_count;
static int64_t motor1_abs_accumulated_count;
static bool motor1_abs_count_valid;
static float motor1_speed_previous_theta;
static float motor1_speed_accumulated_theta;
static float motor1_speed_last;
static uint32_t motor1_speed_sample_count;
static bool motor1_speed_valid;

void encoder_reset_speed_motor1(void)
{
    motor1_speed_previous_theta = 0.0f;
    motor1_speed_accumulated_theta = 0.0f;
    motor1_speed_last = 0.0f;
    motor1_speed_sample_count = 0U;
    motor1_speed_valid = false;
}

hpm_mcl_stat_t encoder_process_speed_motor1(float theta, float *speed, float *theta_forecast)
{
    const uint32_t sample_window = MOTOR_QEI_SPEED_WINDOW_SAMPLES;

    if (!motor1_speed_valid) {
        motor1_speed_previous_theta = theta;
        motor1_speed_valid = true;
    } else {
        motor1_speed_accumulated_theta +=
            MCL_GET_ANGLE_DELTA(theta - motor1_speed_previous_theta, MCL_2PI);
        motor1_speed_previous_theta = theta;
        motor1_speed_sample_count++;

        if (motor1_speed_sample_count >= sample_window) {
            motor1_speed_last = motor1_speed_accumulated_theta /
                                ((float)sample_window / (float)PWM_FREQUENCY);
            motor1_speed_accumulated_theta = 0.0f;
            motor1_speed_sample_count = 0U;
        }
    }

    *speed = motor1_speed_last;
    *theta_forecast = theta;
    return mcl_success;
}
#endif

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
static uint32_t motor2_abs_previous_count;
static int64_t motor2_abs_accumulated_count;
static bool motor2_abs_count_valid;
static float motor2_speed_previous_theta;
static float motor2_speed_accumulated_theta;
static float motor2_speed_last;
static uint32_t motor2_speed_sample_count;
static bool motor2_speed_valid;

void encoder_reset_speed_motor2(void)
{
    motor2_speed_previous_theta = 0.0f;
    motor2_speed_accumulated_theta = 0.0f;
    motor2_speed_last = 0.0f;
    motor2_speed_sample_count = 0U;
    motor2_speed_valid = false;
}

hpm_mcl_stat_t encoder_process_speed_motor2(float theta, float *speed, float *theta_forecast)
{
    const uint32_t sample_window = MOTOR_QEI_SPEED_WINDOW_SAMPLES;

    if (!motor2_speed_valid) {
        motor2_speed_previous_theta = theta;
        motor2_speed_valid = true;
    } else {
        motor2_speed_accumulated_theta +=
            MCL_GET_ANGLE_DELTA(theta - motor2_speed_previous_theta, MCL_2PI);
        motor2_speed_previous_theta = theta;
        motor2_speed_sample_count++;

        if (motor2_speed_sample_count >= sample_window) {
            motor2_speed_last = motor2_speed_accumulated_theta /
                                ((float)sample_window / (float)PWM_FREQUENCY);
            motor2_speed_accumulated_theta = 0.0f;
            motor2_speed_sample_count = 0U;
        }
    }

    *speed = motor2_speed_last;
    *theta_forecast = theta;
    return mcl_success;
}
#endif

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
static uint32_t motor3_abs_previous_count;
static int64_t motor3_abs_accumulated_count;
static bool motor3_abs_count_valid;
static float motor3_speed_previous_theta;
static float motor3_speed_accumulated_theta;
static float motor3_speed_last;
static uint32_t motor3_speed_sample_count;
static bool motor3_speed_valid;

void encoder_reset_speed_motor3(void)
{
    motor3_speed_previous_theta = 0.0f;
    motor3_speed_accumulated_theta = 0.0f;
    motor3_speed_last = 0.0f;
    motor3_speed_sample_count = 0U;
    motor3_speed_valid = false;
}

hpm_mcl_stat_t encoder_process_speed_motor3(float theta, float *speed, float *theta_forecast)
{
    const uint32_t sample_window = MOTOR_QEI_SPEED_WINDOW_SAMPLES;

    if (!motor3_speed_valid) {
        motor3_speed_previous_theta = theta;
        motor3_speed_valid = true;
    } else {
        motor3_speed_accumulated_theta +=
            MCL_GET_ANGLE_DELTA(theta - motor3_speed_previous_theta, MCL_2PI);
        motor3_speed_previous_theta = theta;
        motor3_speed_sample_count++;

        if (motor3_speed_sample_count >= sample_window) {
            motor3_speed_last = motor3_speed_accumulated_theta /
                                ((float)sample_window / (float)PWM_FREQUENCY);
            motor3_speed_accumulated_theta = 0.0f;
            motor3_speed_sample_count = 0U;
        }
    }

    *speed = motor3_speed_last;
    *theta_forecast = theta;
    return mcl_success;
}
#endif

#if defined(HPMSOC_HAS_HPMSDK_QEIV2)

/* ---------------------------------------------------------------------------
 * Encoder pin setup, one function per axis.
 *
 * Each PAD exposes exactly one QEI alternate function on this SoC, so the PAD
 * group listed in each function below is determined by the QEI instance that
 * axis reads (MOTORx_BLDC_QEI_BASE in motor_qei_drv.h) - the two must agree.
 * The axis/instance pairing has axes 0/1 and 2/3 exchanged with respect to the
 * previous wiring:
 *     motor0 -> QEI3 : PC15(A) PC14(B) PC13(Z)   [was motor1's pins]
 *     motor1 -> QEI0 : PC07(A) PC06(B) PC05(Z)   [was motor0's pins]
 *     motor2 -> QEI2 : PD23(A) PD22(B) PD21(Z)   [was motor3's pins]
 *     motor3 -> QEI1 : PD30(A) PD31(B) PD29(Z)   [was motor2's pins]
 * 编码器引脚配置，每轴一个函数。本 SoC 每个 PAD 只有唯一一个 QEI 复用功能，故每个
 * 函数里写死的 PAD 组由该轴所读的 QEI 实例（motor_qei_drv.h 中的
 * MOTORx_BLDC_QEI_BASE）决定，两者必须一致。当前轴/实例对应关系相对原接线已把
 * 0/1 轴、2/3 轴互换，对应表见上。
 * ------------------------------------------------------------------------- */

static void init_qei_pins_motor0(void)
{
    HPM_IOC->PAD[MOTOR0_QEI_A_PAD].FUNC_CTL = MOTOR0_QEI_A_MUX;
    HPM_IOC->PAD[MOTOR0_QEI_B_PAD].FUNC_CTL = MOTOR0_QEI_B_MUX;
    HPM_IOC->PAD[MOTOR0_QEI_Z_PAD].FUNC_CTL = MOTOR0_QEI_Z_MUX;
    HPM_IOC->PAD[MOTOR0_QEI_A_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
    HPM_IOC->PAD[MOTOR0_QEI_B_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
    HPM_IOC->PAD[MOTOR0_QEI_Z_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
}

static void init_qei_pins_motor1(void)
{
    HPM_IOC->PAD[MOTOR1_QEI_A_PAD].FUNC_CTL = MOTOR1_QEI_A_MUX;
    HPM_IOC->PAD[MOTOR1_QEI_B_PAD].FUNC_CTL = MOTOR1_QEI_B_MUX;
    HPM_IOC->PAD[MOTOR1_QEI_Z_PAD].FUNC_CTL = MOTOR1_QEI_Z_MUX;
    HPM_IOC->PAD[MOTOR1_QEI_A_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
    HPM_IOC->PAD[MOTOR1_QEI_B_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
    HPM_IOC->PAD[MOTOR1_QEI_Z_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
}

static void init_qei_pins_motor2(void)
{
    HPM_IOC->PAD[MOTOR2_QEI_A_PAD].FUNC_CTL = MOTOR2_QEI_A_MUX;
    HPM_IOC->PAD[MOTOR2_QEI_B_PAD].FUNC_CTL = MOTOR2_QEI_B_MUX;
    HPM_IOC->PAD[MOTOR2_QEI_Z_PAD].FUNC_CTL = MOTOR2_QEI_Z_MUX;
    HPM_IOC->PAD[MOTOR2_QEI_A_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
    HPM_IOC->PAD[MOTOR2_QEI_B_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
    HPM_IOC->PAD[MOTOR2_QEI_Z_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
}

static void init_qei_pins_motor3(void)
{
    HPM_IOC->PAD[MOTOR3_QEI_A_PAD].FUNC_CTL = MOTOR3_QEI_A_MUX;
    HPM_IOC->PAD[MOTOR3_QEI_B_PAD].FUNC_CTL = MOTOR3_QEI_B_MUX;
    HPM_IOC->PAD[MOTOR3_QEI_Z_PAD].FUNC_CTL = MOTOR3_QEI_Z_MUX;
    HPM_IOC->PAD[MOTOR3_QEI_A_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
    HPM_IOC->PAD[MOTOR3_QEI_B_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
    HPM_IOC->PAD[MOTOR3_QEI_Z_PAD].PAD_CTL = IOC_PAD_PAD_CTL_HYS_SET(1) | IOC_PAD_PAD_CTL_PE_SET(1) | IOC_PAD_PAD_CTL_PS_SET(1);
}

hpm_mcl_stat_t qei_init_motor0(void)
{
    qeiv2_mode_config_t mode_config = {0};

    init_qei_pins_motor0();

    qeiv2_config_filter(MOTOR0_BLDC_QEI_BASE, qeiv2_filter_phase_a, false, qeiv2_filter_mode_delay, true, MOTOR_QEI_INPUT_FILTER_LENGTH);
    qeiv2_config_filter(MOTOR0_BLDC_QEI_BASE, qeiv2_filter_phase_b, false, qeiv2_filter_mode_delay, true, MOTOR_QEI_INPUT_FILTER_LENGTH);

    mode_config.work_mode = qeiv2_work_mode_abz;
    mode_config.spd_tmr_content_sel = qeiv2_spd_tmr_as_spd_tm;
    mode_config.z_count_inc_mode = qeiv2_z_count_inc_on_phase_count_max;
    mode_config.phcnt_max = BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV;
    mode_config.z_cali_enable = false;
    mode_config.z_cali_ignore_ab = false;
    mode_config.phcnt_idx = 0;
    qeiv2_config_mode(MOTOR0_BLDC_QEI_BASE, &mode_config);

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    motor0_abs_previous_count = 0U;
    motor0_abs_accumulated_count = 0;
    motor0_abs_count_valid = false;
    encoder_reset_speed_motor0();
#endif

    return mcl_success;
}

hpm_mcl_stat_t qei_init_motor1(void)
{
    qeiv2_mode_config_t mode_config = {0};

    init_qei_pins_motor1();

    qeiv2_config_filter(MOTOR1_BLDC_QEI_BASE, qeiv2_filter_phase_a, false, qeiv2_filter_mode_delay, true, MOTOR_QEI_INPUT_FILTER_LENGTH);
    qeiv2_config_filter(MOTOR1_BLDC_QEI_BASE, qeiv2_filter_phase_b, false, qeiv2_filter_mode_delay, true, MOTOR_QEI_INPUT_FILTER_LENGTH);

    mode_config.work_mode = qeiv2_work_mode_abz;
    mode_config.spd_tmr_content_sel = qeiv2_spd_tmr_as_spd_tm;
    mode_config.z_count_inc_mode = qeiv2_z_count_inc_on_phase_count_max;
    mode_config.phcnt_max = BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV;
    mode_config.z_cali_enable = false;
    mode_config.z_cali_ignore_ab = false;
    mode_config.phcnt_idx = 0;
    qeiv2_config_mode(MOTOR1_BLDC_QEI_BASE, &mode_config);

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    motor1_abs_previous_count = 0U;
    motor1_abs_accumulated_count = 0;
    motor1_abs_count_valid = false;
    encoder_reset_speed_motor1();
#endif

    return mcl_success;
}

hpm_mcl_stat_t qei_init_motor2(void)
{
    qeiv2_mode_config_t mode_config = {0};

    init_qei_pins_motor2();

    qeiv2_config_filter(MOTOR2_BLDC_QEI_BASE, qeiv2_filter_phase_a, false, qeiv2_filter_mode_delay, true, MOTOR_QEI_INPUT_FILTER_LENGTH);
    qeiv2_config_filter(MOTOR2_BLDC_QEI_BASE, qeiv2_filter_phase_b, false, qeiv2_filter_mode_delay, true, MOTOR_QEI_INPUT_FILTER_LENGTH);

    mode_config.work_mode = qeiv2_work_mode_abz;
    mode_config.spd_tmr_content_sel = qeiv2_spd_tmr_as_spd_tm;
    mode_config.z_count_inc_mode = qeiv2_z_count_inc_on_phase_count_max;
    mode_config.phcnt_max = BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV;
    mode_config.z_cali_enable = false;
    mode_config.z_cali_ignore_ab = false;
    mode_config.phcnt_idx = 0;
    qeiv2_config_mode(MOTOR2_BLDC_QEI_BASE, &mode_config);

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    motor2_abs_previous_count = 0U;
    motor2_abs_accumulated_count = 0;
    motor2_abs_count_valid = false;
    encoder_reset_speed_motor2();
#endif

    return mcl_success;
}

hpm_mcl_stat_t qei_init_motor3(void)
{
    qeiv2_mode_config_t mode_config = {0};

    init_qei_pins_motor3();

    qeiv2_config_filter(MOTOR3_BLDC_QEI_BASE, qeiv2_filter_phase_a, false, qeiv2_filter_mode_delay, true, MOTOR_QEI_INPUT_FILTER_LENGTH);
    qeiv2_config_filter(MOTOR3_BLDC_QEI_BASE, qeiv2_filter_phase_b, false, qeiv2_filter_mode_delay, true, MOTOR_QEI_INPUT_FILTER_LENGTH);

    mode_config.work_mode = qeiv2_work_mode_abz;
    mode_config.spd_tmr_content_sel = qeiv2_spd_tmr_as_spd_tm;
    mode_config.z_count_inc_mode = qeiv2_z_count_inc_on_phase_count_max;
    mode_config.phcnt_max = BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV;
    mode_config.z_cali_enable = false;
    mode_config.z_cali_ignore_ab = false;
    mode_config.phcnt_idx = 0;
    qeiv2_config_mode(MOTOR3_BLDC_QEI_BASE, &mode_config);

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    motor3_abs_previous_count = 0U;
    motor3_abs_accumulated_count = 0;
    motor3_abs_count_valid = false;
    encoder_reset_speed_motor3();
#endif

    return mcl_success;
}

#endif

hpm_mcl_stat_t encoder_get_theta_motor0(float *theta)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    return hpm_mcl_abz_get_theta(MOTOR0_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        ((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), theta);
#else
    return hpm_mcl_abz_get_theta(MOTOR0_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        -((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), theta);
#endif
}

hpm_mcl_stat_t encoder_get_abs_theta_motor0(float *theta)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    uint32_t saved = encoder_abs_lock();
    int64_t accumulated = encoder_abs_step(MOTOR0_BLDC_QEI_BASE,
                                           &motor0_abs_previous_count,
                                           &motor0_abs_accumulated_count,
                                           &motor0_abs_count_valid);
    encoder_abs_unlock(saved);

    /* Subtract the learned zero offset in double precision *before* narrowing
     * to float; subtracting at multi-turn magnitude first quantises the
     * reported position to tens of counts after a few hours of running, which
     * is exactly when the position loop starts to misbehave.
     * 先用 double 精度减去学到的零位偏置再收窄为 float；若先算到多圈量级再相减，
     * 连续运行数小时后报告位置会被量化到几十个计数——位置环恰好在那时开始异常。 */
    *theta = (float)((double)accumulated *
                     ((MCL_PI * 2.0) / (double)BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV) -
                     (double)abs_position_theta_motor0);
    return mcl_success;
#else
    return hpm_mcl_abz_get_abs_theta(MOTOR0_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        ((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), -abs_position_theta_motor0, theta);
#endif
}

hpm_mcl_stat_t encoder_get_theta_motor1(float *theta)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    return hpm_mcl_abz_get_theta(MOTOR1_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        ((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), theta);
#else
    return hpm_mcl_abz_get_theta(MOTOR1_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        -((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), theta);
#endif
}

hpm_mcl_stat_t encoder_get_abs_theta_motor1(float *theta)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    uint32_t saved = encoder_abs_lock();
    int64_t accumulated = encoder_abs_step(MOTOR1_BLDC_QEI_BASE,
                                           &motor1_abs_previous_count,
                                           &motor1_abs_accumulated_count,
                                           &motor1_abs_count_valid);
    encoder_abs_unlock(saved);

    *theta = (float)((double)accumulated *
                     ((MCL_PI * 2.0) / (double)BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV) -
                     (double)abs_position_theta_motor1);
    return mcl_success;
#else
    return hpm_mcl_abz_get_abs_theta(MOTOR1_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        ((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), -abs_position_theta_motor1, theta);
#endif
}

hpm_mcl_stat_t encoder_get_theta_motor2(float *theta)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    return hpm_mcl_abz_get_theta(MOTOR2_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        ((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), theta);
#else
    return hpm_mcl_abz_get_theta(MOTOR2_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        -((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), theta);
#endif
}

hpm_mcl_stat_t encoder_get_abs_theta_motor2(float *theta)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    uint32_t saved = encoder_abs_lock();
    int64_t accumulated = encoder_abs_step(MOTOR2_BLDC_QEI_BASE,
                                           &motor2_abs_previous_count,
                                           &motor2_abs_accumulated_count,
                                           &motor2_abs_count_valid);
    encoder_abs_unlock(saved);

    *theta = (float)((double)accumulated *
                     ((MCL_PI * 2.0) / (double)BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV) -
                     (double)abs_position_theta_motor2);
    return mcl_success;
#else
    return hpm_mcl_abz_get_abs_theta(MOTOR2_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        ((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), -abs_position_theta_motor2, theta);
#endif
}

hpm_mcl_stat_t encoder_get_theta_motor3(float *theta)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    return hpm_mcl_abz_get_theta(MOTOR3_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        ((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), theta);
#else
    return hpm_mcl_abz_get_theta(MOTOR3_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        -((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), theta);
#endif
}

hpm_mcl_stat_t encoder_get_abs_theta_motor3(float *theta)
{
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
    uint32_t saved = encoder_abs_lock();
    int64_t accumulated = encoder_abs_step(MOTOR3_BLDC_QEI_BASE,
                                           &motor3_abs_previous_count,
                                           &motor3_abs_accumulated_count,
                                           &motor3_abs_count_valid);
    encoder_abs_unlock(saved);

    *theta = (float)((double)accumulated *
                     ((MCL_PI * 2.0) / (double)BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV) -
                     (double)abs_position_theta_motor3);
    return mcl_success;
#else
    return hpm_mcl_abz_get_abs_theta(MOTOR3_BLDC_QEI_BASE, BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV,
        ((MCL_PI * 2) / BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV), -abs_position_theta_motor3, theta);
#endif
}
