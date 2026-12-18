/*
 * Copyright (c) 2024 HPMicro
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Motor shim layer bridging CiA402 to Core1 shared-memory motor control; 连接 CiA402 与 Core1 共享内存电机控制的适配层。
 */

#ifndef MOTOR_SHIM_H
#define MOTOR_SHIM_H

#include <stdint.h>
#include <stdbool.h>
#include "feature_config.h"

#include "motor_control_config.h"
#define MOTOR_SHIM_MAX_MOTORS MOTOR_AXIS_COUNT

typedef struct {
    float value;
    bool enable;
} mcl_user_value_t;

typedef struct {
    mcl_user_value_t speed;
    mcl_user_value_t position;
    bool initialized;
} motor_shim_state_t;

extern motor_shim_state_t g_motor_state[MOTOR_SHIM_MAX_MOTORS];

/* The legacy axis-0 mirrors (motor_speed / motor_position) were removed: they
 * were written by every shim call but never read by anything, so they only
 * added a second, unsynchronised copy of state that already lives in
 * g_motor_state[] and in the shared command block.
 * ;已删除旧的轴 0 镜像变量（motor_speed / motor_position）：它们被每次 shim 调用写入，
 * ;却没有任何读取方，只是给已经存在于 g_motor_state[] 和共享命令块里的状态多加了一份
 * ;无同步的副本。 */

/**
 * @brief Command diagnostic counters. ;命令诊断计数器。
 *
 * Written only from the CiA402 application context; diagnostics only.
 * ;仅由 CiA402 应用上下文写入；仅供诊断。
 */
extern volatile uint32_t g_motor_speed_set_count;
extern volatile uint32_t g_motor_position_set_count;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Four-axis CiA402-to-Core1 command interface.
 *        ;四轴 CiA402 至 Core1 命令接口。
 */
/**
 * @brief Enable one motor axis.
 *        ;使能指定电机轴。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 */
void motor_enable(uint8_t motor_id);
/**
 * @brief Disable one motor axis.
 *        ;关闭指定电机轴。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 */
void motor_disable(uint8_t motor_id);
/**
 * @brief Stop one motor axis.
 *        ;停止指定电机轴。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 */
void motor_stop(uint8_t motor_id);
/**
 * @brief Initialize one axis speed loop.
 *        ;初始化指定轴速度环。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 */
void motor_speed_loop_init(uint8_t motor_id);
/**
 * @brief Initialize one axis position loop.
 *        ;初始化指定轴位置环。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 */
void motor_postion_loop_init(uint8_t motor_id);
/**
 * @brief Set one axis CiA402 speed target.
 *        ;设置指定轴的 CiA402 速度目标。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @param [in] target_speed CiA402 velocity target. ;CiA402 速度目标。
 */
void motor_speed_loop_set(uint8_t motor_id, int32_t target_speed);
/**
 * @brief Set one axis CiA402 position target.
 *        ;设置指定轴的 CiA402 位置目标。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @param [in] target_position CiA402 position target. ;CiA402 位置目标。
 */
void motor_position_loop_set(uint8_t motor_id, int32_t target_position);
/**
 * @brief Get one axis actual speed in CiA402 units.
 *        ;获取指定轴实际速度，单位为 CiA402 用户单位。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @return Actual speed in CiA402 units. ;实际速度，单位 CiA402 用户单位。
 */
int32_t motor_get_actual_speed(uint8_t motor_id);
/**
 * @brief Get one axis actual position in CiA402 units.
 *        ;获取指定轴实际位置，单位为 CiA402 用户单位。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @return Actual position in CiA402 units. ;实际位置，单位 CiA402 用户单位。
 */
int32_t motor_get_actual_position(uint8_t motor_id);

/**
 * @brief Numeric validity of raw feedback before wrapping/saturating PDO conversion.
 * This is not a travel limit, freshness check or encoder health assertion.
 *        ;PDO 换算前的原始反馈数值有效性；不代表行程、时效性或编码器健康结论。
 */
bool motor_position_feedback_valid(uint8_t motor_id);

#ifdef __cplusplus
}
#endif

#endif /* MOTOR_SHIM_H */
