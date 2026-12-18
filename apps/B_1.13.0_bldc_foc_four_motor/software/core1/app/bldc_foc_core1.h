/*
 * Copyright (c) 2022-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef BLDC_FOC_CORE1_H
#define BLDC_FOC_CORE1_H

#include <stdbool.h>
#include "board.h"
#include "hpm_mcl_loop.h"
#include "hpm_mcl_detect.h"
#include "bldc_foc.h"

/**
 * @brief Core1 four-axis FOC service interface.
 *        ;Core1 四轴 FOC 服务接口。
 */
void setup_all_motors(void);

/**
 * @brief Disable all motor PWM outputs.
 *        ;关闭全部电机 PWM 输出。
 */
void force_all_motor_pwm_off(void);
/**
 * @brief Set an axis enable state.
 *        ;设置轴使能状态。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @param [in] enable Enable state. ;使能状态。
 */
void set_motor_enable(motor_id_t motor_id, bool enable);
/**
 * @brief Set an axis speed command in r/s.
 *        ;设置轴速度指令，单位 r/s。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @param [in] speed Speed command in r/s. ;速度指令，单位 r/s。
 */
void set_motor_speed(motor_id_t motor_id, float speed);
/**
 * @brief Get the commanded axis speed in r/s.
 *        ;获取轴速度指令，单位 r/s。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @return Commanded speed in r/s. ;速度指令，单位 r/s。
 */
float get_motor_speed(motor_id_t motor_id);
/**
 * @brief Set an axis position command.
 *        ;设置轴位置指令。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @param [in] position Position command in encoder counts. ;位置指令，单位编码器计数。
 */
void set_motor_position(motor_id_t motor_id, float position);
/**
 * @brief Apply a position command in CiA402 user units.
 *        ;按 CiA402 用户单位应用位置命令。
 * @param [in] motor_id Logical motor index. ;逻辑电机索引。
 * @param [in] units Position in user units per MOTOR_POSITION_UNITS_PER_REV. ;位置用户单位，每转单位数见共享位置配置。
 */
void set_motor_position_user_units(motor_id_t motor_id, int32_t units);
/**
 * @brief Get the active axis control mode.
 *        ;获取当前轴控制模式。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @return Active control mode. ;当前控制模式。
 */
uint8_t get_motor_mode(motor_id_t motor_id);
/**
 * @brief Get the active axis enable state.
 *        ;获取当前轴使能状态。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @return Axis enable state. ;轴使能状态。
 */
bool get_motor_enabled(motor_id_t motor_id);

#endif /* BLDC_FOC_CORE1_H */
