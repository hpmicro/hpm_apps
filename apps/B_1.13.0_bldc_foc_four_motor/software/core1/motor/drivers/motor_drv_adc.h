/*
 * Copyright (c) 2026 hpmicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */


#ifndef MOTOR_DRV_ADC_H
#define MOTOR_DRV_ADC_H

#include "board.h"
#include "motor_hardware_config.h" 
#include "hpm_adc.h"
#include "../control/bldc_foc.h"
#include "hpm_mcl_loop.h"

/**
 * @brief Four-axis current and board-health ADC driver interface.
 *        ;四轴电流及板级健康 ADC 驱动接口。
 */

#if defined(__cplusplus)
extern "C" {
#endif /* __cplusplus */

#define PMSM_BLDC_ADC_DMA_SIZE_IN_4BYTES        48
#define PMSM_BLDC_ADC_TRIG_LEN                  2
#define PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS        (4U)
#define PMSM_BLDC_ADC_CURRENT_SAMPLE_CYCLES       (20U)
#define PMSM_BLDC_ADC_HEALTH_SAMPLE_CYCLES        (20U)
#define PMSM_BLDC_ADC_ZERO_SAMPLE_INTERVAL_MS     (1U)
#define PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT           (200U)

#define PMSM_BLDC_ADC_TRIG_FLAG                    adc16_event_trig_complete
#define CURRENT_SET_TIME_MS                        (PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT * PMSM_BLDC_ADC_ZERO_SAMPLE_INTERVAL_MS)
#define PMSM_BLDC_ADC_MODE                        ADCX_MODULE_ADC16

extern volatile uint32_t adc_buff[MOTOR_AXIS_CAPACITY][PMSM_BLDC_ADC_DMA_SIZE_IN_4BYTES];
extern uint32_t adc_u_midpoint_motor0, adc_v_midpoint_motor0;
extern uint32_t adc_u_midpoint_motor1, adc_v_midpoint_motor1;
extern uint32_t adc_u_midpoint_motor2, adc_v_midpoint_motor2;
extern uint32_t adc_u_midpoint_motor3, adc_v_midpoint_motor3;

/**
 * @brief First feedback fault per axis, retained until reset. source bits:
 * 1 = invalid SDM, 2 = reserved (removed ADC guard), 4 = PWM hardware FAULT.
 * ADC trip fields are retained as zero for shared diagnostic ABI compatibility.
 *        ;各轴首个反馈故障保留到复位；来源位包含无效 SDM 和 PWM 硬件故障，旧 ADC 诊断字段保留为零以兼容 ABI。
 */
#define MOTOR_FEEDBACK_SOURCE_SDM_INVALID (1U << 0U)
#define MOTOR_FEEDBACK_SOURCE_PWM_FAULT   (1U << 2U)
typedef struct {
    uint32_t latched, source, cycle, pwm_irq, sdm_fault, adc_valid;
    int32_t adc_u_ma, adc_v_ma;
} motor_feedback_fault_diag_t;
extern volatile motor_feedback_fault_diag_t g_motor_feedback_fault_diag[MOTOR_AXIS_CAPACITY];

/* Motor0: ADC3 PF17(CH12)/PF18(CH13) ;默认 M0 电流采样使用 ADC3 的 PF17/CH12 和 PF18/CH13。 */

/* Motor1 (MOTOR_ID_1): 用户指定 ADC1 PF13(CH4)/PF14(CH6) */

/* Motor2 (MOTOR_ID_2): 用户指定 ADC2 PF26(CH1)/PF20(CH3) */

/* Motor3 (MOTOR_ID_3): 用户指定 ADC0 PF10(CH1) / PF2(CH11) */

/**
 * @brief Enable motor0 / ADC3 only, as in V1.0; mask all for all-SDM.
 *        Board-health software-triggered queues do not enable ADC IRQs.
 *        ;沿用 V1.0，仅 M0/ADC3 提供 ADC 控制中断；全 SDM 时全部屏蔽，健康 ADC 队列不使能 ADC 中断。
 */
void adc_isr_enable(void);
/**
 * @brief Configure ADC pins for one motor.
 *        ;配置指定电机的 ADC 引脚。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 */
void init_adc_pins(motor_id_t motor_id);

/**
 * @brief Initialize axis 0 current ADC.
 *        ;初始化轴 0 电流 ADC。
 *
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t adc_init_motor0(void);
/**
 * @brief Read one axis 0 ADC channel.
 *        ;读取轴 0 的一个 ADC 通道。
 *
 * @param [in] chn ADC channel selector. ;ADC 通道选择。
 * @param [out] value Sampled ADC value. ;采样 ADC 值。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t adc_value_get_motor0(mcl_analog_chn_t chn, int32_t *value);
/**
 * @brief Calibrate axis 0 ADC current midpoint.
 *        ;校准轴 0 ADC 电流中点。
 */
void motor_adc_midpoint_motor0(void);

/**
 * @brief Initialize axis 1 current ADC.
 *        ;初始化轴 1 电流 ADC。
 */
hpm_mcl_stat_t adc_init_motor1(void);
/**
 * @brief Read one axis 1 ADC channel.
 *        ;读取轴 1 的一个 ADC 通道。
 *
 * @param [in] chn ADC channel selector. ;ADC 通道选择。
 * @param [out] value Sampled ADC value. ;采样 ADC 值。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t adc_value_get_motor1(mcl_analog_chn_t chn, int32_t *value);
/**
 * @brief Calibrate axis 1 ADC current midpoint.
 *        ;校准轴 1 ADC 电流中点。
 */
void motor_adc_midpoint_motor1(void);

/**
 * @brief Initialize axis 2 current ADC.
 *        ;初始化轴 2 电流 ADC。
 */
hpm_mcl_stat_t adc_init_motor2(void);
/**
 * @brief Read one axis 2 ADC channel.
 *        ;读取轴 2 的一个 ADC 通道。
 *
 * @param [in] chn ADC channel selector. ;ADC 通道选择。
 * @param [out] value Sampled ADC value. ;采样 ADC 值。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t adc_value_get_motor2(mcl_analog_chn_t chn, int32_t *value);
/**
 * @brief Calibrate axis 2 ADC current midpoint.
 *        ;校准轴 2 ADC 电流中点。
 */
void motor_adc_midpoint_motor2(void);

/**
 * @brief Initialize axis 3 current ADC.
 *        ;初始化轴 3 电流 ADC。
 */
hpm_mcl_stat_t adc_init_motor3(void);
/**
 * @brief Read one axis 3 ADC channel.
 *        ;读取轴 3 的一个 ADC 通道。
 *
 * @param [in] chn ADC channel selector. ;ADC 通道选择。
 * @param [out] value Sampled ADC value. ;采样 ADC 值。
 * @return MCL execution result. ;MCL 执行结果。
 */
hpm_mcl_stat_t adc_value_get_motor3(mcl_analog_chn_t chn, int32_t *value);
/**
 * @brief Calibrate axis 3 ADC current midpoint.
 *        ;校准轴 3 ADC 电流中点。
 */
void motor_adc_midpoint_motor3(void);

/**
 * @brief Initialize board-health ADC acquisition.
 *        ;初始化板级健康 ADC 采集。
 */
void board_health_adc_init(void);
/**
 * @brief Sample board-health ADC values every 10 ms.
 *        ;每 10 ms 采集板级健康 ADC 值。
 */
void board_health_adc_sample_10ms(void);
/* Last total/IPC/pre-IPC/gap, max total/IPC/gap, cycles. CPU1 mcycle ticks. ;Core1 时钟周期统计：最近总耗时、IPC、IPC 前耗时、间隔及各峰值、周期数。 */
extern volatile uint32_t g_motor_isr_timing[8];
/* Previous ISR cumulative offsets: SDM, DMA, M0..M3; 8..13 freeze on fault. ;前次中断各阶段累计偏移，包括 SDM、DMA 和 M0～M3；后续槽位在故障时冻结。 */
extern volatile uint32_t g_motor_isr_stage[16];

#if defined(__cplusplus)
}
#endif /* __cplusplus */

#endif /* MOTOR_DRV_ADC_H */
