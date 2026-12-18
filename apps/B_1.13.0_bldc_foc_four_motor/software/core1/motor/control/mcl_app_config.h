/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef MCL_APP_CONFIG_H
#define MCL_APP_CONFIG_H

#include "motor_profile_config.h"
#if defined(__GNUC__) && defined(CORE1_BUILD) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
/**
 * @brief hpm_mcl_cfg.h includes this project hook in each SDK MCL translation unit.
 * Optimizing only the ADC caller does NOT optimize separately compiled MCL
 * functions. Keep the complete 16 kHz control path optimized in SES Debug too:
 * four axes must finish within 62.5 us. No fast-math or control-law changes.
 * Deliberately translation-unit scoped; QEI and Core0 keep their build policy.
 * No CMake/SES regeneration or shared SDK source modifications are needed.
 *        ;由 SDK MCL 配置包含的工程扩展，在 RS485 Debug 中也优化完整实时控制路径；不改变控制律、不使用 fast-math，不修改共享 SDK 源码。
 */
#pragma GCC optimize ("O3")
#endif

#define MCL_EN_THETA_FORECAST (1)
#define MCL_EN_DQ_AXIS_DECOUPLING_FUNCTION (1)
#define MCL_EN_DEAD_AREA_COMPENSATION (1)
#define MCL_EN_SENSORLESS_SMC (0)
#define MCL_EN_LOOP_TIME_COUNT (1)

#endif
