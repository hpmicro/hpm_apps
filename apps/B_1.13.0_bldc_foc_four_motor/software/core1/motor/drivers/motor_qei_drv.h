/*
 * Copyright (c) 2025 hpmicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */


#ifndef MOTOR_QEI_DRV_H
#define MOTOR_QEI_DRV_H

#include "board.h"
#include "motor_hardware_config.h"
#include "hpm_mcl_loop.h"
#include "../control/bldc_foc.h"

/**
 * @brief Four-axis QEI encoder driver interface.
 *        ;四轴 QEI 编码器驱动接口。
 */
#if defined(__cplusplus)
extern "C" {
#endif /* __cplusplus */


/* Axis -> QEI instance, which is also the axis -> encoder-pin assignment: on
 * this SoC every PAD carries exactly one QEI alternate function, so a QEI
 * instance is permanently bound to a fixed PAD group:
 *     QEI0 -> PC07(A) PC06(B) PC05(Z)
 *     QEI1 -> PD30(A) PD31(B) PD29(Z)
 *     QEI2 -> PD23(A) PD22(B) PD21(Z)
 *     QEI3 -> PC15(A) PC14(B) PC13(Z)
 * See init_qei_pins_motor0..3() in motor_drv_encoder.c for the actual pin setup.
 * Axes 0/1 and axes 2/3 have their encoder pins exchanged, so axis 0 reads the
 * QEI3 group (former axis 1 pins) and so on.
 * 轴 → QEI 实例，同时也是轴 → 编码器引脚的映射：本 SoC 每个 PAD 只有唯一一个 QEI
 * 复用功能，故 QEI 实例与 PAD 组是硬绑定的（对应关系见上表）。0/1 轴、2/3 轴的编码
 * 器引脚已互换，即轴 0 读 QEI3 那一组（原轴 1 的引脚），依此类推。
 */

/**
 * @brief Initialize QEI resources for axis 0.
 *        ;初始化轴 0 的 QEI 资源。
 *
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t qei_init_motor0(void);
/**
 * @brief Get the electrical angle of axis 0.
 *        ;获取轴 0 的电角度。
 *
 * @param [out] theta Electrical angle output in radians. ;电角度输出，单位 rad。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_get_theta_motor0(float *theta);
/**
 * @brief Get the absolute mechanical angle of axis 0.
 *        ;获取轴 0 的绝对机械角度。
 *
 * @param [out] theta Absolute angle output in radians. ;绝对角度输出，单位 rad。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_get_abs_theta_motor0(float *theta);
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
/**
 * @brief Calculate speed and forecast angle for axis 0.
 *        ;计算轴 0 的速度及预测角度。
 *
 * @param [in] theta Measured electrical angle in radians. ;测得电角度，单位 rad。
 * @param [out] speed Mechanical speed output. ;机械速度输出。
 * @param [out] theta_forecast Forecast electrical angle output. ;预测电角度输出。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_process_speed_motor0(float theta, float *speed, float *theta_forecast);
/**
 * @brief Reset the axis 0 encoder speed filter.
 *        ;复位轴 0 编码器速度滤波器。
 */
void encoder_reset_speed_motor0(void);
#endif

/**
 * @brief Initialize QEI resources for axis 1.
 *        ;初始化轴 1 的 QEI 资源。
 *
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t qei_init_motor1(void);
/**
 * @brief Get the electrical angle of axis 1.
 *        ;获取轴 1 的电角度。
 *
 * @param [out] theta Electrical angle output in radians. ;电角度输出，单位 rad。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_get_theta_motor1(float *theta);
/**
 * @brief Get the absolute mechanical angle of axis 1.
 *        ;获取轴 1 的绝对机械角度。
 *
 * @param [out] theta Absolute angle output in radians. ;绝对角度输出，单位 rad。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_get_abs_theta_motor1(float *theta);
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
/**
 * @brief Calculate speed and forecast angle for axis 1.
 *        ;计算轴 1 的速度及预测角度。
 *
 * @param [in] theta Measured electrical angle in radians. ;测得电角度，单位 rad。
 * @param [out] speed Mechanical speed output. ;机械速度输出。
 * @param [out] theta_forecast Forecast electrical angle output. ;预测电角度输出。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_process_speed_motor1(float theta, float *speed, float *theta_forecast);
/**
 * @brief Reset the axis 1 encoder speed filter.
 *        ;复位轴 1 编码器速度滤波器。
 */
void encoder_reset_speed_motor1(void);
#endif

/**
 * @brief Initialize QEI resources for axis 2.
 *        ;初始化轴 2 的 QEI 资源。
 *
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t qei_init_motor2(void);
/**
 * @brief Get the electrical angle of axis 2.
 *        ;获取轴 2 的电角度。
 *
 * @param [out] theta Electrical angle output in radians. ;电角度输出，单位 rad。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_get_theta_motor2(float *theta);
/**
 * @brief Get the absolute mechanical angle of axis 2.
 *        ;获取轴 2 的绝对机械角度。
 *
 * @param [out] theta Absolute angle output in radians. ;绝对角度输出，单位 rad。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_get_abs_theta_motor2(float *theta);
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
/**
 * @brief Calculate speed and forecast angle for axis 2.
 *        ;计算轴 2 的速度及预测角度。
 *
 * @param [in] theta Measured electrical angle in radians. ;测得电角度，单位 rad。
 * @param [out] speed Mechanical speed output. ;机械速度输出。
 * @param [out] theta_forecast Forecast electrical angle output. ;预测电角度输出。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_process_speed_motor2(float theta, float *speed, float *theta_forecast);
/**
 * @brief Reset the axis 2 encoder speed filter.
 *        ;复位轴 2 编码器速度滤波器。
 */
void encoder_reset_speed_motor2(void);
#endif

/**
 * @brief Initialize QEI resources for axis 3.
 *        ;初始化轴 3 的 QEI 资源。
 *
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t qei_init_motor3(void);
/**
 * @brief Get the electrical angle of axis 3.
 *        ;获取轴 3 的电角度。
 *
 * @param [out] theta Electrical angle output in radians. ;电角度输出，单位 rad。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_get_theta_motor3(float *theta);
/**
 * @brief Get the absolute mechanical angle of axis 3.
 *        ;获取轴 3 的绝对机械角度。
 *
 * @param [out] theta Absolute angle output in radians. ;绝对角度输出，单位 rad。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_get_abs_theta_motor3(float *theta);
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE
/**
 * @brief Calculate speed and forecast angle for axis 3.
 *        ;计算轴 3 的速度及预测角度。
 *
 * @param [in] theta Measured electrical angle in radians. ;测得电角度，单位 rad。
 * @param [out] speed Mechanical speed output. ;机械速度输出。
 * @param [out] theta_forecast Forecast electrical angle output. ;预测电角度输出。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t encoder_process_speed_motor3(float theta, float *speed, float *theta_forecast);
/**
 * @brief Reset the axis 3 encoder speed filter.
 *        ;复位轴 3 编码器速度滤波器。
 */
void encoder_reset_speed_motor3(void);
#endif

#if defined(__cplusplus)
}
#endif /* __cplusplus */

#endif /* MOTOR_QEI_DRV_H */
