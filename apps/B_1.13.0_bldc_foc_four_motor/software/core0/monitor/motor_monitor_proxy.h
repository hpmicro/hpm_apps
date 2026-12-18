/*
 * Copyright (c) 2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Core0 HPM Monitor proxy for Core1 motors; Core0 对 Core1 电机的 HPM Monitor 代理。
 */
#ifndef MOTOR_MONITOR_PROXY_H
#define MOTOR_MONITOR_PROXY_H

#include "motor_monitor_ipc.h"

#define MONITOR_MOTOR_COUNT (4U)

/**
 * @brief Core1 motor0 Monitor proxy.
 *        ;Core1 电机0的 Monitor 代理。
 */
extern volatile monitor_motor_t motor0;
/**
 * @brief Core1 motor1 Monitor proxy.
 *        ;Core1 电机1的 Monitor 代理。
 */
extern volatile monitor_motor_t motor1;
/**
 * @brief Core1 motor2 Monitor proxy.
 *        ;Core1 电机2的 Monitor 代理。
 */
extern volatile monitor_motor_t motor2;
/**
 * @brief Core1 motor3 Monitor proxy.
 *        ;Core1 电机3的 Monitor 代理。
 */
extern volatile monitor_motor_t motor3;

/**
 * @brief Basic-type arrays are intentionally exported for MonitorStudio, which
 * filters custom structure globals. Index 0..3 maps to motor0..motor3.
 *        ;导出基本类型数组供 MonitorStudio 识别；默认索引 0～3 对应 M0～M3。
 */
#define MONITOR_PID_ARRAY_DECL(name) \
extern volatile float monitor_##name##_kp[MONITOR_MOTOR_COUNT]; \
extern volatile float monitor_##name##_ki[MONITOR_MOTOR_COUNT]; \
extern volatile float monitor_##name##_kd[MONITOR_MOTOR_COUNT]; \
extern volatile float monitor_##name##_integral_max[MONITOR_MOTOR_COUNT]; \
extern volatile float monitor_##name##_integral_min[MONITOR_MOTOR_COUNT]; \
extern volatile float monitor_##name##_output_max[MONITOR_MOTOR_COUNT]; \
extern volatile float monitor_##name##_output_min[MONITOR_MOTOR_COUNT]
MONITOR_PID_ARRAY_DECL(currentd_pid);
MONITOR_PID_ARRAY_DECL(currentq_pid);
MONITOR_PID_ARRAY_DECL(speed_pid);
MONITOR_PID_ARRAY_DECL(position_pid);
#undef MONITOR_PID_ARRAY_DECL

/**
 * @brief Synchronize Monitor mirrors and parameter mailbox.
 *        ;同步 Monitor 镜像和参数邮箱。
 */
void motor_monitor_proxy_service(void);

#endif /* MOTOR_MONITOR_PROXY_H */
