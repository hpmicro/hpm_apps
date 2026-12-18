/*
 * Copyright (c) 2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Core1 motor Monitor proxy contract; Core1 电机 Monitor 代理约定。
 */
#ifndef MOTOR_MONITOR_IPC_H
#define MOTOR_MONITOR_IPC_H

#include <stdint.h>

/**
 * @brief PID configuration exposed to HPM Monitor.
 *        ;向 HPM Monitor 开放的 PID 配置。
 */
typedef struct {
    float kp;
    float ki;
    float kd;
    float integral_max;
    float integral_min;
    float output_max;
    float output_min;
} monitor_pid_cfg_t;

/**
 * @brief Writable motor control configuration.
 *        ;可写电机控制配置。
 */
typedef struct {
    monitor_pid_cfg_t currentd_pid_cfg;
    monitor_pid_cfg_t currentq_pid_cfg;
    monitor_pid_cfg_t speed_pid_cfg;
    monitor_pid_cfg_t position_pid_cfg;
} monitor_motor_control_cfg_t;

/**
 * @brief Writable motor configuration mirror.
 *        ;可写电机配置镜像。
 */
typedef struct {
    monitor_motor_control_cfg_t control;
} monitor_motor_cfg_t;

/**
 * @brief Core1 motor state exposed by Core0 HPM Monitor.
 *        ;由 Core0 HPM Monitor 导出的 Core1 电机状态。
 * @note cfg is Core0-owned and writable. All other fields are Core1-published and read-only; cfg 由 Core0 所有且可写，其余字段由 Core1 发布且只读。
 */
typedef struct {
    uint32_t valid;
    uint32_t update_sequence;
    float actual_speed;
    float actual_position;
    float exec_iq;
    float exec_speed;
    float speed_pid_integral;
    float encoder_theta;
    int32_t qei_phcnt;
    int32_t qei_zcnt;
    uint32_t mode;
    uint32_t enabled;
    uint32_t loop_enable;
    uint32_t ref_speed_enable;
    float ref_speed_value;
    uint32_t foc_loop_status;
    uint32_t foc_encoder_status;
    uint32_t foc_analog_status;
    uint32_t foc_drivers_status;
    uint32_t foc_fault_triggered;
    uint32_t foc_fault_count;
    uint32_t isr_count;
    monitor_motor_cfg_t cfg;
} monitor_motor_t;

#endif /* MOTOR_MONITOR_IPC_H */
