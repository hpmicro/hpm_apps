/*
 * Copyright (c) 2025 hpmicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */


#ifndef MOTOR_BLDC_FOC_H
#define MOTOR_BLDC_FOC_H

#include "board.h" 
#include "hpm_mcl_loop.h"
#include "hpm_mcl_detect.h"

/**
 * @brief Four-axis BLDC FOC configuration and public control interface.
 *        ;四轴 BLDC FOC 配置及公共控制接口。
 */

/**
 * @brief Motor profile selection.
 *        ;电机配置选择。
 */
#include "motor_profile_config.h"

/**
 * @brief Active motor profile.
 *        ;当前使用的电机配置。
 */
#ifndef BLDC_FOC_MOTOR_PROFILE
#define BLDC_FOC_MOTOR_PROFILE  BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#endif

#if (BLDC_FOC_MOTOR_PROFILE != BLDC_FOC_MOTOR_PROFILE_WILDFIRE) && \
    (BLDC_FOC_MOTOR_PROFILE != BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
#error "Unsupported BLDC_FOC_MOTOR_PROFILE"
#endif

#include "motor_current_config.h"
#include "motor_hardware_config.h"

/**
 * @brief Encoder transport is selected independently of motor tuning. Keep the two
 * validated board combinations as defaults; mixed combinations need separate
 * pin, startup and alignment validation before they can be enabled.
 *        ;编码器接口与电机参数分别配置；当前默认组合经过验证，新组合仍需核对引脚、启动和对齐过程。
 */
#define BLDC_FOC_ENCODER_TYPE_QEI (1U)
#define BLDC_FOC_ENCODER_TYPE_SEI (2U)
#ifndef BLDC_FOC_ENCODER_TYPE
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#define BLDC_FOC_ENCODER_TYPE BLDC_FOC_ENCODER_TYPE_SEI
#else
#define BLDC_FOC_ENCODER_TYPE BLDC_FOC_ENCODER_TYPE_QEI
#endif
#endif
#if (BLDC_FOC_ENCODER_TYPE != BLDC_FOC_ENCODER_TYPE_QEI) && \
    (BLDC_FOC_ENCODER_TYPE != BLDC_FOC_ENCODER_TYPE_SEI)
#error "Unsupported BLDC_FOC_ENCODER_TYPE"
#endif
#if ((BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) && \
     (BLDC_FOC_ENCODER_TYPE != BLDC_FOC_ENCODER_TYPE_SEI)) || \
    ((BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE) && \
     (BLDC_FOC_ENCODER_TYPE != BLDC_FOC_ENCODER_TYPE_QEI))
#error "This motor/encoder combination has not been validated on this board"
#endif

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#if (BLDC_FOC_RS485_M0_SEI_CHANNEL >= MOTOR_AXIS_CAPACITY) || \
    (BLDC_FOC_RS485_M1_SEI_CHANNEL >= MOTOR_AXIS_CAPACITY) || \
    (BLDC_FOC_RS485_M2_SEI_CHANNEL >= MOTOR_AXIS_CAPACITY) || \
    (BLDC_FOC_RS485_M3_SEI_CHANNEL >= MOTOR_AXIS_CAPACITY)
#error "RS485 SEI channel must be 0..3"
#endif
#define BLDC_FOC_ENCODER_COUNTS_PER_REV (131072U)
#else
#define BLDC_FOC_ENCODER_COUNTS_PER_REV BOARD_BLDC_QEI_FOC_PHASE_COUNT_PER_REV
#endif

/* Keep the released Wildfire/QEI tuning untouched. ;保持已发布的 QEI/Wildfire 调参。 */
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#define BLDC_FOC_MOTOR_RATED_CURRENT                (6.0f)
#define BLDC_FOC_MOTOR_ROTOR_INERTIA                (3.2e-5f)
#define BLDC_FOC_MOTOR_STATOR_RESISTANCE            (1.15f)
#define BLDC_FOC_MOTOR_STATOR_INDUCTANCE            (0.00174f)
#define BLDC_FOC_MOTOR_POLE_COUNT                   (5U)
#define BLDC_FOC_MOTOR_RATED_POWER                  (200U)
#define BLDC_FOC_MOTOR_MAX_RPM                      (3000U)
#define BLDC_FOC_MOTOR_NOMINAL_VBUS                 (48.0f)
#define BLDC_FOC_MOTOR_FLUX_LINKAGE                 (0.0156f)
#define BLDC_FOC_SH60_CURRENT_KP                    (2.0f)
#define BLDC_FOC_SH60_CURRENT_KI                    (0.08f)
#define BLDC_FOC_SH60_SPEED_KP                      (0.05f)
#define BLDC_FOC_SH60_SPEED_KI                      (0.00002f)
/**
 * @brief CSV tuning is independent of the qualified CSP inner speed loop.
 * ki is per 312.5 us speed-loop execution, not a per-second gain.
 *        ;CSV 调参与 CSP 内环独立；积分增益按每次 312.5 微秒速度环执行计算，不是每秒增益。
 */
#ifndef BLDC_FOC_SH60_CSV_SPEED_KI
#define BLDC_FOC_SH60_CSV_SPEED_KI                  (0.0002f)
#endif
/**
 * @brief EtherCAT speed uses the same multi-turn coordinate as its position.
 * Four 1 ms intervals avoid sampling a 250 us FOC speed window at one phase.
 * This does not alter the inner FOC speed estimator or commutation.
 *        ;EtherCAT 速度与位置使用同一多圈坐标；四个毫秒间隔用于降低采样相位影响，不改变内部速度估计和换相。
 */
#ifndef BLDC_FOC_RS485_FEEDBACK_SPEED_WINDOW_MS
#define BLDC_FOC_RS485_FEEDBACK_SPEED_WINDOW_MS     (4U)
#endif
#if BLDC_FOC_RS485_FEEDBACK_SPEED_WINDOW_MS < 1U || BLDC_FOC_RS485_FEEDBACK_SPEED_WINDOW_MS > 16U
#error "RS485 feedback speed window must be 1..16 IPC samples"
#endif
/**
 * @brief RS485 motor speed-loop Iq command limit (A), shared by all four axes.
 * This is not the hardware over-current trip threshold.
 *        ;RS485 速度环的 Iq 指令限幅，单位 A，各轴共用；这不是硬件过流阈值。
 */
#ifndef BLDC_FOC_SH60_SPEED_LIMIT
#define BLDC_FOC_SH60_SPEED_LIMIT                   (1.0f)
#endif
#define BLDC_FOC_SH60_POSITION_KP                   (20.0f)
#define BLDC_FOC_SH60_POSITION_LIMIT                (125.663706f)
#define BLDC_FOC_SH60_COMMAND_DIRECTION             (-1.0f)
#define BLDC_FOC_SH60_START_IQ_BIAS                 (0.275f)
#define BLDC_FOC_SH60_ALIGNMENT_Q_CURRENT          (0.15f)
#else
#define BLDC_FOC_MOTOR_CURRENT_LOOP_BANDWIDTH       (500.0f)
#define BLDC_FOC_MOTOR_RATED_CURRENT                (1.0f)
#define BLDC_FOC_MOTOR_ROTOR_INERTIA                (1.85e-5f)
#define BLDC_FOC_MOTOR_STATOR_RESISTANCE            (0.00059f)
#define BLDC_FOC_MOTOR_STATOR_INDUCTANCE            (0.00066f)
#define BLDC_FOC_MOTOR_POLE_COUNT                   (4U)
#define BLDC_FOC_MOTOR_RATED_POWER                  (50U)
#define BLDC_FOC_MOTOR_MAX_RPM                      (3500U)
#define BLDC_FOC_MOTOR_NOMINAL_VBUS                 (24.0f)
#define BLDC_FOC_MOTOR_FLUX_LINKAGE                 (0.00575f)
#endif

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#define BLDC_FOC_COMMAND_DIRECTION BLDC_FOC_SH60_COMMAND_DIRECTION
#else
#define BLDC_FOC_COMMAND_DIRECTION (1.0f)
#endif

#define BLDC_FOC_MOTOR_ENCODER_SPEED_METHOD         encoder_method_user
#define BLDC_FOC_MOTOR_ENCODER_SPEED_SWITCH_M_T     (5U)
#define BLDC_FOC_MOTOR_ENCODER_TIMEOUT_S            (0.5f)

#define BLDC_FOC_MOTOR_ADC_REFERENCE_VOLTAGE         (3.3f)
#define BLDC_FOC_MOTOR_CURRENT_SENSE_OPAMP_GAIN      (20.0f)
#define BLDC_FOC_MOTOR_CURRENT_SENSE_ADC_PRECISION   (4095U)
#define BLDC_FOC_MOTOR_CURRENT_SENSE_RESISTANCE      (0.005f)
#define BLDC_FOC_MOTOR_DEAD_AREA_LOWPASS_K           (0.1f)

#define BLDC_FOC_MOTOR_ENCODER_IIR_A1_0             (-1.9474040318713168f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_A2_0             (0.9515202357517231f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_B0_0             (1.0f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_B1_0             (2.0f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_B2_0             (1.0f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_SCALE_0          (0.001029050970101527f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_A1_1             (-1.8828589309653465f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_A2_1             (0.8868387066621494f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_B0_1             (1.0f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_B1_1             (2.0f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_B2_1             (1.0f)
#define BLDC_FOC_MOTOR_ENCODER_IIR_SCALE_1          (0.000994943924200649f)

#define BLDC_FOC_MOTOR_CURRENT_PID_INTEGRAL_MAX     (100.0f)
#define BLDC_FOC_MOTOR_CURRENT_PID_INTEGRAL_MIN     (-100.0f)
#define BLDC_FOC_MOTOR_CURRENT_PID_OUTPUT_MAX       (15.0f)
#define BLDC_FOC_MOTOR_CURRENT_PID_OUTPUT_MIN       (-15.0f)

#define BLDC_FOC_MOTOR_SPEED_PID_INIT_KP            (0.0074f)
#define BLDC_FOC_MOTOR_SPEED_PID_INIT_KI            (0.0001f)
#define BLDC_FOC_MOTOR_SPEED_PID_INIT_INTEGRAL_MAX  (100.0f)
#define BLDC_FOC_MOTOR_SPEED_PID_INIT_INTEGRAL_MIN  (-100.0f)
#define BLDC_FOC_MOTOR_SPEED_PID_INIT_OUTPUT_MAX    (10.0f)
#define BLDC_FOC_MOTOR_SPEED_PID_INIT_OUTPUT_MIN    (-10.0f)

#define BLDC_FOC_MOTOR_SPEED_PID_SPEED_KP           (0.015f)
#define BLDC_FOC_MOTOR_SPEED_PID_SPEED_KI           (0.00015f)
#define BLDC_FOC_MOTOR_SPEED_PID_SPEED_INTEGRAL_MAX (1.0f)
#define BLDC_FOC_MOTOR_SPEED_PID_SPEED_INTEGRAL_MIN (-1.0f)
#define BLDC_FOC_MOTOR_SPEED_PID_SPEED_OUTPUT_MAX   (1.0f)
#define BLDC_FOC_MOTOR_SPEED_PID_SPEED_OUTPUT_MIN   (-1.0f)

#define BLDC_FOC_MOTOR_SPEED_PID_POSITION_KP           (0.015f)
#define BLDC_FOC_MOTOR_SPEED_PID_POSITION_KI           (0.00015f)
#define BLDC_FOC_MOTOR_SPEED_PID_POSITION_INTEGRAL_MAX (0.8f)
#define BLDC_FOC_MOTOR_SPEED_PID_POSITION_INTEGRAL_MIN (-0.8f)
#define BLDC_FOC_MOTOR_SPEED_PID_POSITION_OUTPUT_MAX   (0.8f)
#define BLDC_FOC_MOTOR_SPEED_PID_POSITION_OUTPUT_MIN   (-0.8f)

#define BLDC_FOC_MOTOR_POSITION_PID_INIT_KP            (6.0f)
#define BLDC_FOC_MOTOR_POSITION_PID_INIT_KI            (0.0f)
#define BLDC_FOC_MOTOR_POSITION_PID_INIT_INTEGRAL_MAX  (0.0f)
#define BLDC_FOC_MOTOR_POSITION_PID_INIT_INTEGRAL_MIN  (0.0f)
#define BLDC_FOC_MOTOR_POSITION_PID_INIT_OUTPUT_MAX    (8.0f)
#define BLDC_FOC_MOTOR_POSITION_PID_INIT_OUTPUT_MIN    (-8.0f)

#define BLDC_FOC_MOTOR_POSITION_PID_RUN_KP             (6.0f)
#define BLDC_FOC_MOTOR_POSITION_PID_RUN_KI             (0.0f)
#define BLDC_FOC_MOTOR_POSITION_PID_RUN_INTEGRAL_MAX   (100.0f)
#define BLDC_FOC_MOTOR_POSITION_PID_RUN_INTEGRAL_MIN   (-100.0f)
#define BLDC_FOC_MOTOR_POSITION_PID_RUN_OUTPUT_MAX     (68.0f)
#define BLDC_FOC_MOTOR_POSITION_PID_RUN_OUTPUT_MIN     (-68.0f)

/* QEI quality probe is opt-in until verified on the actual QEI motor. ;QEI 对齐质量探测默认不启用，需实际电机验证后显式开启。 */
#ifndef BLDC_FOC_ALIGNMENT_VERIFY_ENABLE
#define BLDC_FOC_ALIGNMENT_VERIFY_ENABLE \
    (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
#endif
#define BLDC_FOC_ALIGNMENT_PROBE_ELECTRICAL_RAD       (2.0f)
#define BLDC_FOC_ALIGNMENT_PROBE_CURRENT_A            (0.6f)
#define BLDC_FOC_ALIGNMENT_PROBE_MOVE_MS              (800U)
#define BLDC_FOC_ALIGNMENT_PROBE_RETURN_MS            (800U)
#define BLDC_FOC_ALIGNMENT_PROBE_HOLD_MS              (200U)
#define BLDC_FOC_ALIGNMENT_PROBE_MIN_RAD              (0.20f)
#define BLDC_FOC_ALIGNMENT_PROBE_MAX_RAD              (2.50f)
/**
 * @brief Return displacement is diagnostic only; zero is established from the
 * settled return position. No return-angle or speed acceptance threshold.
 *        ;回程位移仅作诊断，使用稳定后的回程位置建立零点，不增加回程角度或速度验收门限。
 */
#define BLDC_FOC_ALIGNMENT_PROBE_STABLE_MAX_RAD       (0.05f)
#define BLDC_FOC_ALIGNMENT_STABLE_WINDOW_MS           (50U)
/**
 * @brief Existing per-axis SH60 alignment tuning; intentionally retain differences.
 * These are current/voltage parameters, not board-specific SDM zero offsets.
 *        ;保留各轴既有的 RS485 对齐调参差异；这是电流、电压参数，不是 SDM 校零偏置。
 */
#define BLDC_FOC_SH60_ALIGNMENT_SCALE_M0              (0.40f)
#define BLDC_FOC_SH60_ALIGNMENT_SCALE_M1              (0.25f)
#define BLDC_FOC_SH60_ALIGNMENT_SCALE_M2              (0.40f)
#define BLDC_FOC_SH60_ALIGNMENT_SCALE_M3              (0.40f)
#define BLDC_FOC_SH60_ALIGNMENT_STAGE1_D_CURRENT      (4.0f)
#define BLDC_FOC_SH60_ALIGNMENT_STAGE2_D_CURRENT      (1.5f)
#define BLDC_FOC_SH60_ALIGNMENT_STAGE3_D_CURRENT      (1.0f)
#define BLDC_FOC_SH60_ALIGNMENT_VOLTAGE_M0            (1.2f)
#define BLDC_FOC_SH60_ALIGNMENT_VOLTAGE_M1            (1.0f)
#define BLDC_FOC_SH60_ALIGNMENT_VOLTAGE_M2            (1.2f)
#define BLDC_FOC_SH60_ALIGNMENT_VOLTAGE_M3            (0.8f)




/**
 * @brief Existing near-zero reference comparison in mechanical rad/s; this does
 * not clamp a received speed or introduce a new motion-start threshold.
 *        ;机械速度参考的近零判断，单位 rad/s，不钳制收到的速度，也不增加启动门限。
 */
#define BLDC_FOC_SH60_SPEED_REF_ZERO_EPS_RAD_S        (0.01f)



#define BLDC_FOC_MOTOR_ALIGNMENT_STAGE1_D_CURRENT      (0.7f)
#define BLDC_FOC_MOTOR_ALIGNMENT_STAGE1_Q_CURRENT      (0.15f)
#define BLDC_FOC_MOTOR_ALIGNMENT_STAGE1_DELAY_MS       (500U)
#define BLDC_FOC_MOTOR_ALIGNMENT_STAGE2_D_CURRENT      (0.4f)
#define BLDC_FOC_MOTOR_ALIGNMENT_STAGE2_DELAY_MS       (800U)
#define BLDC_FOC_MOTOR_ALIGNMENT_STAGE3_D_CURRENT      (0.25f)
#define BLDC_FOC_MOTOR_ALIGNMENT_STAGE3_DELAY_MS       (400U)
#define BLDC_FOC_MOTOR_ALIGNMENT_FINAL_DELAY_MS        (100U)

typedef struct {
    mcl_encoder_t encoder;
    mcl_filter_iir_df1_t encoder_iir;
    mcl_filter_iir_df1_memory_t encoder_iir_mem[MOTOR_ENCODER_IIR_SECTIONS];
    mcl_analog_t analog;
    mcl_drivers_t drivers;
    mcl_control_t control;
    mcl_loop_t loop;
    mcl_detect_t detect;
#if defined(MCL_HARDWARE_HYBRID_LOOP_ENABLE)
    mcl_hw_loop_t hw_loop;
#endif
    struct {
        mcl_cfg_t mcl;
        mcl_encoer_cfg_t encoder;
        mcl_filter_iir_df1_cfg_t encoder_iir;
        mcl_filter_iir_df1_matrix_t encoder_iir_mat[MOTOR_ENCODER_IIR_SECTIONS];
        mcl_analog_cfg_t analog;
        mcl_drivers_cfg_t drivers;
        mcl_control_cfg_t control;
        mcl_loop_cfg_t loop;
        mcl_detect_cfg_t detect;
        mcl_hardware_clc_cfg_t clc;
#if defined(MCL_HARDWARE_HYBRID_LOOP_ENABLE)
        mcl_hw_loop_cfg_t hw_loop;
#endif
    } cfg;
} motor_t;

typedef enum {
    MOTOR_ID_0,
    MOTOR_ID_1,
    MOTOR_ID_2,
    MOTOR_ID_3,
    MOTOR_ID_MAX = MOTOR_AXIS_COUNT,
} motor_id_t;

/* Sole feedback-independent 16 kHz execution entry; ISR context only. ;与反馈类型无关的唯一 16 kHz 控制入口，仅在中断上下文调用。 */
void motor_control_tick(void);

/**
 * @brief Enable the selected hardware control tick after startup preparation.
 *        ;启动准备完成后使能所选硬件控制节拍。
 */
void motor_control_tick_enable(void);

/**
 * @brief Latch an axis failure and force that axis inactive.
 *        ;锁存指定轴故障并强制关闭该轴。
 * @param [in] axis Logical axis index. ;逻辑轴索引。
 * @param [in] reason Stable diagnostic reason code. ;稳定的诊断原因编码。
 * @param [in] stage Failure stage. ;失败阶段。
 * @param [in] status Captured subsystem status. ;捕获的子系统状态。
 */
void motor_axis_stop(uint32_t axis, uint32_t reason, uint32_t stage, uint32_t status);
extern volatile uint32_t g_motor_alignment_pass_mask;

extern motor_t motor0;
extern motor_t motor1;
extern motor_t motor2;
extern motor_t motor3;

extern volatile uint32_t isr_count_motor0;
extern volatile uint32_t isr_count_motor1;
extern volatile uint32_t isr_count_motor2;
extern volatile uint32_t isr_count_motor3;

#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
extern volatile uint32_t g_rs485_active_axis_mask;
extern volatile uint32_t g_rs485_startup_ready;
/**
 * @brief Commissioning diagnostics: 1=first-frame timeout, 0x10+axis=alignment
 * failed, 0x100=DMA error, 0x200|axis-mask=stale encoder frame.
 *        ;调试停机原因包括首帧超时、对齐失败、DMA 错误和编码器过期掩码，数值参见共享原因定义。
 */
extern volatile uint32_t g_rs485_shutdown_reason;
extern volatile uint32_t g_rs485_shutdown_cycle;
extern volatile uint32_t g_rs485_active_encoder_mask;
extern const uint8_t g_rs485_channel_for_axis[MOTOR_AXIS_CAPACITY];
#endif

extern uint32_t adc_u_midpoint_motor0, adc_v_midpoint_motor0;
extern uint32_t adc_u_midpoint_motor1, adc_v_midpoint_motor1;
extern uint32_t adc_u_midpoint_motor2, adc_v_midpoint_motor2;
extern uint32_t adc_u_midpoint_motor3, adc_v_midpoint_motor3;
/* ADC DMA storage is declared only by motor_drv_adc.h. ;ADC DMA 存储仅由 motor_drv_adc.h 声明。 */

/**
 * @brief Initialize one axis FOC resources by motor ID.
 *        ;按电机 ID 初始化单轴 FOC 资源。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 */
void motor_init(motor_id_t motor_id);
/**
 * @brief Configure one axis speed-loop parameters.
 *        ;按电机 ID 配置单轴速度环参数。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 */
void motor_speed_loop_para_init(motor_id_t motor_id);
/**
 * @brief Configure one axis position-loop parameters.
 *        ;按电机 ID 配置单轴位置环参数。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 */
void motor_position_loop_para_init(motor_id_t motor_id);
/**
 * @brief Align the electrical angle of one axis.
 *        ;按电机 ID 对齐单轴电角度。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 */
void motor_angle_align(motor_id_t motor_id);
/**
 * @brief Set one axis speed in r/s.
 *        ;按电机 ID 设置单轴速度，单位 r/s。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @param [in] speed Speed command in r/s. ;速度指令，单位 r/s。
 */
void motor_speed_set(motor_id_t motor_id, float speed);
/**
 * @brief Set one axis position in encoder-count units.
 *        ;按电机 ID 设置单轴位置，单位编码器计数。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @param [in] position Position command in encoder counts. ;位置指令，单位编码器计数。
 */
void motor_position_set(motor_id_t motor_id, float position);
/* Core1-local RS485 DMA-chain precision path; not a shared int64 ABI. ;Core1 本地的 RS485 高精度多圈路径，不作为共享 int64 ABI。 */
bool motor_rs485_relative_counts(motor_id_t axis, int64_t *counts);
/**
 * @brief Set the position reference in CiA402 user units.
 *        ;按 CiA402 用户单位设置位置参考。
 * @param [in] axis Logical axis index. ;逻辑轴索引。
 * @param [in] units Position in user units per MOTOR_POSITION_UNITS_PER_REV. ;位置用户单位，每转单位数见共享位置配置。
 */
void motor_position_set_user_units(motor_id_t axis, int32_t units);
/**
 * @brief Set the current position of one axis as zero.
 *        ;按电机 ID 将当前单轴位置设为零点。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 */
void motor_position_set_zero(motor_id_t motor_id);
/**
 * @brief Set one axis position in radians.
 *        ;按电机 ID 设置单轴位置，单位 rad。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @param [in] position_rad Position command in radians. ;位置指令，单位 rad。
 */
void motor_position_set_rad(motor_id_t motor_id, float position_rad);

/**
 * @brief MCL encoder delay callback.
 *        ;MCL 编码器延时回调。
 *
 * @param [in] tick Delay duration in microseconds. ;延时时长，单位微秒。
 */
void mcl_user_delay_us(uint64_t tick);

/**
 * @brief Initialize all BLDC FOC motors.
 *        ;初始化全部 BLDC FOC 电机。
 */
void bldc_foc_motor_init(void);

/**
 * @brief Get the FOC fault latch state of one axis.
 *        ;获取指定轴的 FOC 故障锁存状态。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @return FOC fault latch state. ;FOC 故障锁存状态。
 */
uint8_t motor_foc_get_fault_triggered(motor_id_t motor_id);
/**
 * @brief Get the FOC fault counter of one axis.
 *        ;获取指定轴的 FOC 故障计数。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 * @return FOC fault counter. ;FOC 故障计数。
 */
uint32_t motor_foc_get_fault_count(motor_id_t motor_id);
/**
 * @brief Clear the software FOC fault latch of one axis.
 *        ;清除指定轴的软件 FOC 故障锁存。
 *
 * @param [in] motor_id Target motor ID. ;目标电机 ID。
 */
void motor_foc_clear_fault_triggered(motor_id_t motor_id);

#endif /* MOTOR_BLDC_FOC_H */
