#ifndef FEATURE_CONFIG_H
#define FEATURE_CONFIG_H

#include "motor_profile_select.h"
#include "motor_control_config.h"

/**
 * @brief Feature switches shared by both cores.
 *        ;双核共用的功能开关。
 * @note Protection policy and thresholds belong to core0/protection/protection_config.h; 保护策略和阈值位于 core0/protection/protection_config.h。
 */

/**
 * @brief Core1 hardware-start PWM synchronization.
 *        ;由 Core1 配置的硬件启动 PWM 同步。
 */
#define FEATURE_PWM_SYNC 1

/**
 * @brief Optional ISR profiling only. Keep off for production; safety deadlines
 * and first-fault capture do not depend on this switch.
 *        ;仅用于中断性能分析；生产版本默认关闭，保护期限和首故障记录不依赖此开关。
 */
#ifndef ENABLE_ISR_TIMING
#define ENABLE_ISR_TIMING 0
#endif
#if (ENABLE_ISR_TIMING != 0) && (ENABLE_ISR_TIMING != 1)
#error "ENABLE_ISR_TIMING must be 0 or 1"
#endif

/**
 * @brief Core1 acquisition switches.
 *        ;Core1 采集功能开关。
 * @note Core0 owns value conversion, qualification, logging and shutdown decisions; Core0 负责换算、确认、记录和停机决策。
 */
#define FEATURE_BOARD_HEALTH_ACQUISITION 1
#define FEATURE_BOARD_TEMP_ACQUISITION   0

/**
 * @brief Motor library VBUS input independent of the board ADC.
 *        ;独立于板级 ADC 的电机库 VBUS 输入。
 */
#define FEATURE_MOTORLIB_VBUS_INPUT 0

/**
 * @brief Compatibility names retained for existing Core1 sources.
 *        ;为兼容现有 Core1 源码保留的名称。
 * @note They control acquisition only and never define Core0 protection policy; 仅控制采集，绝不定义 Core0 保护策略。
 */
#define FEATURE_ADC_VBUS_MONITOR     FEATURE_MOTORLIB_VBUS_INPUT
#define FEATURE_BOARD_HEALTH_MONITOR FEATURE_BOARD_HEALTH_ACQUISITION
#define FEATURE_TEMP_ADC_TRIP        FEATURE_BOARD_TEMP_ACQUISITION

/**
 * @brief Shared-memory stall diagnostic only.
 *        ;仅共享内存堵转诊断，不改变电机状态。
 */
#define FEATURE_STALL_MONITOR 0

/**
 * @brief Enable HPM Monitor service on Core0.
 *        ;在 Core0 上使能 HPM Monitor 服务。
 * @note The transport is selected by CONFIG_MONITOR_INTERFACE in core0/CMakeLists.txt; 通信接口由 core0/CMakeLists.txt 的 CONFIG_MONITOR_INTERFACE 选择。
 */
#define FEATURE_HPM_MONITOR 1

#endif
