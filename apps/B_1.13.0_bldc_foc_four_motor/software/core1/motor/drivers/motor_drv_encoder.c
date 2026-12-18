/* Encoder-independent MCL callback binding. The selection happens once at
 * initialization; the 16 kHz ISR calls the bound function directly. */
#include "motor_profile_config.h"
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
#pragma GCC optimize ("O3")
#endif
#include "motor_drv_encoder.h"

#if BLDC_FOC_ENCODER_TYPE == BLDC_FOC_ENCODER_TYPE_QEI
#include "motor_qei_drv.h"
#elif BLDC_FOC_ENCODER_TYPE == BLDC_FOC_ENCODER_TYPE_SEI
#include "motor_sei_drv.h"
#endif

float abs_position_theta_motor0;
float abs_position_theta_motor1;
float abs_position_theta_motor2;
float abs_position_theta_motor3;

hpm_mcl_stat_t encoder_start_sample(void)
{
    return mcl_success;
}

void motor_encoder_bind(motor_id_t motor_id, motor_t *motor)
{
    if (motor_id >= MOTOR_ID_MAX) {
        return;
    }

#if BLDC_FOC_ENCODER_TYPE == BLDC_FOC_ENCODER_TYPE_QEI
    static hpm_mcl_stat_t (*const init_cb[MOTOR_AXIS_CAPACITY])(void) = {
        qei_init_motor0, qei_init_motor1, qei_init_motor2, qei_init_motor3,
    };
    static hpm_mcl_stat_t (*const theta_cb[MOTOR_AXIS_CAPACITY])(float *) = {
        encoder_get_theta_motor0, encoder_get_theta_motor1,
        encoder_get_theta_motor2, encoder_get_theta_motor3,
    };
    static hpm_mcl_stat_t (*const abs_cb[MOTOR_AXIS_CAPACITY])(float *) = {
        encoder_get_abs_theta_motor0, encoder_get_abs_theta_motor1,
        encoder_get_abs_theta_motor2, encoder_get_abs_theta_motor3,
    };
    static hpm_mcl_stat_t (*const speed_cb[MOTOR_AXIS_CAPACITY])(float, float *, float *) = {
        encoder_process_speed_motor0, encoder_process_speed_motor1,
        encoder_process_speed_motor2, encoder_process_speed_motor3,
    };
    motor->cfg.encoder.callback.init = init_cb[motor_id];
    motor->cfg.encoder.callback.get_theta = theta_cb[motor_id];
    motor->cfg.encoder.callback.get_absolute_theta = abs_cb[motor_id];
    motor->cfg.encoder.callback.process_by_user = speed_cb[motor_id];
#elif BLDC_FOC_ENCODER_TYPE == BLDC_FOC_ENCODER_TYPE_SEI
    static hpm_mcl_stat_t (*const init_cb[MOTOR_AXIS_CAPACITY])(void) = {
        motor_sei_init_motor0, motor_sei_init_motor1,
        motor_sei_init_motor2, motor_sei_init_motor3,
    };
    static hpm_mcl_stat_t (*const theta_cb[MOTOR_AXIS_CAPACITY])(float *) = {
        motor_sei_get_theta_motor0, motor_sei_get_theta_motor1,
        motor_sei_get_theta_motor2, motor_sei_get_theta_motor3,
    };
    static hpm_mcl_stat_t (*const abs_cb[MOTOR_AXIS_CAPACITY])(float *) = {
        motor_sei_get_abs_theta_motor0, motor_sei_get_abs_theta_motor1,
        motor_sei_get_abs_theta_motor2, motor_sei_get_abs_theta_motor3,
    };
    static hpm_mcl_stat_t (*const speed_cb[MOTOR_AXIS_CAPACITY])(float, float *, float *) = {
        motor_sei_process_speed_motor0, motor_sei_process_speed_motor1,
        motor_sei_process_speed_motor2, motor_sei_process_speed_motor3,
    };
    uint8_t channel = g_rs485_channel_for_axis[motor_id];
    motor->cfg.encoder.callback.init = init_cb[channel];
    motor->cfg.encoder.callback.get_theta = theta_cb[channel];
    motor->cfg.encoder.callback.get_absolute_theta = abs_cb[channel];
    motor->cfg.encoder.callback.process_by_user = speed_cb[channel];
#endif

#if defined(HW_CURRENT_FOC_ENABLE)
    motor->cfg.encoder.callback.init = NULL;
#endif
    motor->cfg.encoder.callback.start_sample = encoder_start_sample;
}

void motor_encoder_reset_speed(motor_id_t motor_id)
{
#if BLDC_FOC_ENCODER_TYPE == BLDC_FOC_ENCODER_TYPE_QEI
    switch (motor_id) {
    case MOTOR_ID_0: encoder_reset_speed_motor0(); break;
    case MOTOR_ID_1: encoder_reset_speed_motor1(); break;
    case MOTOR_ID_2: encoder_reset_speed_motor2(); break;
    case MOTOR_ID_3: encoder_reset_speed_motor3(); break;
    default: break;
    }
#else
    (void)motor_id;
#endif
}
