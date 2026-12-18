/* Encoder-independent axis binding for the MCL callback interface. ;与编码器后端独立的 MCL 轴回调绑定接口。 */
#ifndef MOTOR_DRV_ENCODER_H
#define MOTOR_DRV_ENCODER_H

#include "../control/bldc_foc.h"

/* Learned mechanical zero offsets are shared by the selected backend. ;所选编码器后端共用学习得到的机械零偏。 */
extern float abs_position_theta_motor0;
extern float abs_position_theta_motor1;
extern float abs_position_theta_motor2;
extern float abs_position_theta_motor3;

/**
 * @brief Bind the selected encoder backend to one MCL axis.
 *        ;将所选编码器后端绑定到指定 MCL 轴。
 * @param [in] motor_id Logical motor index. ;逻辑电机索引。
 * @param [in] motor MCL motor instance, must be non-null. ;MCL 电机实例，必须非空。
 */
void motor_encoder_bind(motor_id_t motor_id, motor_t *motor);
/**
 * @brief Reset the selected axis encoder speed estimator.
 *        ;清除指定轴编码器速度估计状态。
 * @param [in] motor_id Logical motor index. ;逻辑电机索引。
 */
void motor_encoder_reset_speed(motor_id_t motor_id);
/**
 * @brief Start sampling for the selected encoder backend.
 *        ;启动所选编码器后端的采样。
 * @return MCL operation status. ;MCL 操作状态。
 */
hpm_mcl_stat_t encoder_start_sample(void);

#endif /* MOTOR_DRV_ENCODER_H */
