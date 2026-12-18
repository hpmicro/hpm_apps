/*
 * Copyright (c) 2025 hpmicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */


#ifndef MOTOR_DRV_PWM_H
#define MOTOR_DRV_PWM_H

#include "board.h"
#include "motor_hardware_config.h" 
#include "hpm_gptmr_drv.h"
#if defined(HPMSOC_HAS_HPMSDK_PWM)
#include "hpm_pwm_drv.h"
#endif
#if defined(HPMSOC_HAS_HPMSDK_PWMV2)
#include "hpm_pwmv2_drv.h"
#endif
#include "hpm_mcl_loop.h"
#include "../control/bldc_foc.h"

#define PWM_FREQUENCY               MOTOR_CONTROL_FREQUENCY_HZ
#define PWM_RELOAD                  ((motor_clock_hz/PWM_FREQUENCY) - 1)

#define PWM_DEAD_AREA_TICK          (100)

/**
 * @brief Compare-value headroom factor.
 *        ;比较值余量系数。
 * @note The pair of compare registers is centred on PWM_RELOAD/2 and the duty is
 *       scaled by this factor, so about 2 % of the period always remains as
 *       minimum on/off time and the gate driver keeps seeing real edges; 两个比较寄存器以 PWM_RELOAD/2 为中心，占空比按该系数缩放，从而始终保留约 2% 周期作为最小开通/关断时间，栅极驱动能看到真实跳变边沿。
 */
#define PWM_DUTY_SCALE_RATIO        (0.98f)

/**
 * @brief Duty clamp range.
 *        ;占空比钳位范围。
 * @note pwm_duty_set_motorN() maps duty onto (PWM_RELOAD/2 - x, PWM_RELOAD/2 + x).
 *       A duty outside [0, 1] pushes one of the two shadow values past 0 or past
 *       PWM_RELOAD, and the float-to-unsigned conversion itself is undefined for
 *       negative input, so clamp before scaling; pwm_duty_set_motorN() 把占空比映射到 (PWM_RELOAD/2 ± x)。超出 [0,1] 会使其中一个影子值越过 0 或 PWM_RELOAD，且负数浮点转无符号本身即未定义行为，因此在缩放前钳位。
 */
#define PWM_DUTY_MIN                (0.0f)
#define PWM_DUTY_MAX                (1.0f)

/**
 * @brief Core1-owned one-shot synchronization trigger.
 *        ;Core1 专用的一次性同步触发器。
 * @note Only QEI+ADC uses GPTMR1 CH3 and TRIG_IN3 for synchronization.
 *       SDM uses all four GPTMR1 channels as modulator clocks and selects
 *       the PWM0 TRGO7 -> slave PWM TRIG_IN7 synchronization path instead.
 *       仅 QEI+ADC 使用 GPTMR1 CH3 同步；QEI+SDM 使用 PWM 主从同步，避免时钟冲突。
 */

/* One-shot output starts LOW. CMP0 clears it; CMP1 must occur before reload
 * to raise it and deliver the rising edge selected by TRGM. Leaving CMP1 at
 * its SDK default (outside this period) produces no synchronization edge.
 * 同步输出初始为低，必须在周期内配置 CMP1 产生上升沿；只设 CMP0 不会同步。
 * Units below are us; the SDK converts tick counts to register values. */
#define PWM_SYNC_TIMER_TIMEBASE_HZ  (1000000UL)
#define PWM_SYNC_PULSE_CLEAR_US     (1000U)
#define PWM_SYNC_PULSE_RISE_US      (1500U)
#define PWM_SYNC_PULSE_RELOAD_US    (2000U)
#if (PWM_SYNC_PULSE_CLEAR_US >= PWM_SYNC_PULSE_RISE_US) || \
    (PWM_SYNC_PULSE_RISE_US >= PWM_SYNC_PULSE_RELOAD_US)
#error "PWM synchronization requires CMP0 < CMP1 < reload"
#endif

/**
 * @brief Carrier phase step between adjacent axes.
 *        ;相邻轴的载波相位步进。
 * @note Axis N is loaded with N * this value on the sync trigger. Zero is
 *       the pressure-test/release default. Each ADC keeps its own local
 *       sampling point; all four controllers run in the same ISR in earliest
 *       local-reload order. Nonzero phase changes feedback age and PWM update
 *       deadlines, so validate the chosen phase set on the actual hardware.
 *       0 deg retains M0/M1/M2/M3 order; 60 deg uses M3/M2/M1/M0.
 *       默认0度用于正式压力测试。错相时ADC保持各轴本地采样时刻，四轴仍共用
 *       一个中断，按距本轴下一次载波重载的时间从短到长计算。非零相位会改变
 *       反馈数据年龄和PWM更新截止时间，需对实际相位组合进行上板验证。
 */
#define PWM_SYNC_PHASE_STEP_DEG     (0.0f)


#if defined(__cplusplus)
extern "C" {
#endif /* __cplusplus */

/* Configure only the reserved all-SDM PWM control event; no ADC access. ;只配置全 SDM 使用的保留 PWM 控制事件，不访问 ADC。 */
void motor_pwm_control_tick_enable(void);

extern int32_t motor_clock_hz;

/**
 * @brief Configure the four-PWM hardware synchronization path.
 *        ;配置四路 PWM 硬件同步链路。
 */
void pwm_sync_all_init(void);
/**
 * @brief Emit the synchronization start pulse.
 *        ;发出同步启动脉冲。
 */
void pwm_sync_all_start(void);

/* Shared-ISR processing order, prepared from the configured carrier phases. ;根据配置载波相位生成公共中断的轴处理顺序。 */
const uint8_t *motor_pwm_control_order(void);

/**
 * @brief Initialize one motor PWM pins.
 *        ;初始化指定电机 PWM 引脚。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 */
void init_pmsm_pwm_pins(motor_id_t motor_id);

/**
 * @brief Per-axis PWM initialization and output controls.
 *        ;各轴 PWM 初始化及输出控制接口。
 */
void pwm_init_motor0(void);
/**
 * @brief Enable all axis 0 PWM outputs.
 *        ;使能轴 0 全部 PWM 输出。
 *
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t enable_all_pwm_output_motor0(void);
/**
 * @brief Disable all axis 0 PWM outputs.
 *        ;关闭轴 0 全部 PWM 输出。
 *
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t disable_all_pwm_output_motor0(void);
/**
 * @brief Set an axis 0 PWM duty.
 *        ;设置轴 0 PWM 占空比。
 *
 * @param [in] chn PWM channel selector. ;PWM 通道选择。
 * @param [in] duty Duty command in normalized units. ;归一化占空比指令。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t pwm_duty_set_motor0(mcl_drivers_channel_t chn, float duty);

/**
 * @brief Initialize axis 1 PWM.
 *        ;初始化轴 1 PWM。
 */
void pwm_init_motor1(void);
/**
 * @brief Enable all axis 1 PWM outputs.
 *        ;使能轴 1 全部 PWM 输出。
 */
hpm_mcl_stat_t enable_all_pwm_output_motor1(void);
/**
 * @brief Disable all axis 1 PWM outputs.
 *        ;关闭轴 1 全部 PWM 输出。
 */
hpm_mcl_stat_t disable_all_pwm_output_motor1(void);
/**
 * @brief Set an axis 1 PWM duty.
 *        ;设置轴 1 PWM 占空比。
 *
 * @param [in] chn PWM channel selector. ;PWM 通道选择。
 * @param [in] duty Duty command in normalized units. ;归一化占空比指令。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t pwm_duty_set_motor1(mcl_drivers_channel_t chn, float duty);

/**
 * @brief Initialize axis 2 PWM.
 *        ;初始化轴 2 PWM。
 */
void pwm_init_motor2(void);
/**
 * @brief Enable all axis 2 PWM outputs.
 *        ;使能轴 2 全部 PWM 输出。
 */
hpm_mcl_stat_t enable_all_pwm_output_motor2(void);
/**
 * @brief Disable all axis 2 PWM outputs.
 *        ;关闭轴 2 全部 PWM 输出。
 */
hpm_mcl_stat_t disable_all_pwm_output_motor2(void);
/**
 * @brief Set an axis 2 PWM duty.
 *        ;设置轴 2 PWM 占空比。
 *
 * @param [in] chn PWM channel selector. ;PWM 通道选择。
 * @param [in] duty Duty command in normalized units. ;归一化占空比指令。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t pwm_duty_set_motor2(mcl_drivers_channel_t chn, float duty);

/**
 * @brief Initialize axis 3 PWM.
 *        ;初始化轴 3 PWM。
 */
void pwm_init_motor3(void);
/**
 * @brief Enable all axis 3 PWM outputs.
 *        ;使能轴 3 全部 PWM 输出。
 */
hpm_mcl_stat_t enable_all_pwm_output_motor3(void);
/**
 * @brief Disable all axis 3 PWM outputs.
 *        ;关闭轴 3 全部 PWM 输出。
 */
hpm_mcl_stat_t disable_all_pwm_output_motor3(void);
/**
 * @brief Set an axis 3 PWM duty.
 *        ;设置轴 3 PWM 占空比。
 *
 * @param [in] chn PWM channel selector. ;PWM 通道选择。
 * @param [in] duty Duty command in normalized units. ;归一化占空比指令。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t pwm_duty_set_motor3(mcl_drivers_channel_t chn, float duty);

#if defined(__cplusplus)
}
#endif /* __cplusplus */
#endif /* MOTOR_DRV_PWM_H */
