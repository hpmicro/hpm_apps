/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#ifndef SSC_CONFIG_H
#define SSC_CONFIG_H

#include "board.h"

#define PWM_FREQUENCY               (90000) /*PWM HZ*/
#define PWM_RELOAD                  (1999)
#define PWM_RELOADO                 (2000)

#define MOTOR1 0
#define MOTOR2 1
#define MOTOR3 2
#define MOTOR4 3

#define MOTOR_PWM_TRIGGER_ADC_TRGM_UP_OFFSET1 90 
#define MOTOR_PWM_TRIGGER_ADC_TRGM_DOWN_OFFSET1 85
#define MOTOR_PWM_TRIGGER_ADC_TRGM_UP_OFFSET2 705
#define MOTOR_PWM_TRIGGER_ADC_TRGM_DOWN_OFFSET2 700
#define OVER_ZERO_SWITCH_HIGH_DUTY_MOTOR 1500
#define OVER_ZERO_SWITCH_LOW_DUTY_MOTOR  1400

/* ---- Open-loop ramp parameters ---- */
#define OVER_ZERO_ALIGN_MS              500
#define OVER_ZERO_RAMP_STEPS            500
#define OVER_ZERO_RAMP_PRE_NUM          20000
#define OVER_ZERO_RAMP_START_US         5000
#define OVER_ZERO_RAMP_END_US           2500

#define OVER_ZERO_ALIGN_DUTY_MOTOR1     900
#define OVER_ZERO_RAMP_DUTY_MOTOR1      900
#define OVER_ZERO_INIT_DUTY_MOTOR1      650
#define OVER_ZERO_FILTER_NUM_MOTOR1     1
#define OVER_ZERO_30_OFFSET_MOTOR1      1

#define OVER_ZERO_ALIGN_DUTY_MOTOR2     900
#define OVER_ZERO_RAMP_DUTY_MOTOR2      900
#define OVER_ZERO_INIT_DUTY_MOTOR2      650
#define OVER_ZERO_FILTER_NUM_MOTOR2     1
#define OVER_ZERO_30_OFFSET_MOTOR2      1

#define OVER_ZERO_ALIGN_DUTY_MOTOR3     900
#define OVER_ZERO_RAMP_DUTY_MOTOR3      900
#define OVER_ZERO_INIT_DUTY_MOTOR3      650
#define OVER_ZERO_FILTER_NUM_MOTOR3     1
#define OVER_ZERO_30_OFFSET_MOTOR3      1

#define OVER_ZERO_ALIGN_DUTY_MOTOR4     900
#define OVER_ZERO_RAMP_DUTY_MOTOR4      900
#define OVER_ZERO_INIT_DUTY_MOTOR4      650
#define OVER_ZERO_FILTER_NUM_MOTOR4     1
#define OVER_ZERO_30_OFFSET_MOTOR4      1

/* ---- Speed low-pass filter parameters (per motor) ---- */
#define OVER_ZERO_FILTER_FC_HZ_MOTOR1   500
#define OVER_ZERO_FILTER_TS_MOTOR1      0.0001f

#define OVER_ZERO_FILTER_FC_HZ_MOTOR2   500
#define OVER_ZERO_FILTER_TS_MOTOR2      0.0001f

#define OVER_ZERO_FILTER_FC_HZ_MOTOR3   500
#define OVER_ZERO_FILTER_TS_MOTOR3      0.0001f

#define OVER_ZERO_FILTER_FC_HZ_MOTOR4   500
#define OVER_ZERO_FILTER_TS_MOTOR4      0.0001f

#define OVER_ZERO_INIT_FILTER_TIMES 15
#define OVER_ZERO_INDEX_GET(interval, dir) (interval << dir)

#define OVER_ZERO_PI_PWM_OUT_MAX        (1990)
#define OVER_ZERO_PI_PWM_OUT_MIN        (200)
#define OVER_ZERO_PI_P_VAL              (40) 
#define OVER_ZERO_PI_I_VAL              (0.15) 

typedef struct esc_para {
    ADC16_Type *adc_ptr;
    PWM_Type *pwm_ptr;
    uint8_t motor;
    uint8_t filter_num;
    uint8_t degree_30_offset;
    uint16_t align_duty;
    uint16_t ramp_duty;
    uint16_t duty;
    uint16_t switch_high_duty;
    uint16_t switch_low_duty;
} esc_para_t;

/**
 * @brief Initialize a single motor's ESC parameter structure.
 *
 * Uses token pasting (##) to select the BOARD_MOTORx_* and
 * OVER_ZERO_*_MOTORx macros for motor number @p N (1-4).
 *
 * @param[out] para  Pointer to esc_para_t to fill.
 * @param[in]  N     Motor index (1, 2, 3, or 4).
 */
#define ESC_PARA_INIT(para, N)                                              \
    do {                                                                    \
        (para)->adc_ptr          = BOARD_MOTOR##N##_ADC;                   \
        (para)->pwm_ptr          = BOARD_MOTOR##N##_PWM;                   \
        (para)->motor            = MOTOR##N;                                \
        (para)->filter_num       = OVER_ZERO_FILTER_NUM_MOTOR##N;          \
        (para)->degree_30_offset = OVER_ZERO_30_OFFSET_MOTOR##N;          \
        (para)->align_duty       = OVER_ZERO_ALIGN_DUTY_MOTOR##N;          \
        (para)->ramp_duty        = OVER_ZERO_RAMP_DUTY_MOTOR##N;           \
        (para)->duty             = OVER_ZERO_INIT_DUTY_MOTOR##N;           \
        (para)->switch_high_duty = OVER_ZERO_SWITCH_HIGH_DUTY_MOTOR;     \
        (para)->switch_low_duty  = OVER_ZERO_SWITCH_LOW_DUTY_MOTOR;      \
    } while (0)

/**
 * @brief Initialize ESC parameters for all four motors at once.
 *
 * @param[out] para_array  esc_para_t array with at least 4 elements.
 */
#define ESC_PARA_INIT_ALL(para_array)   \
    do {                                \
        ESC_PARA_INIT(&(para_array)[0], 1); \
        ESC_PARA_INIT(&(para_array)[1], 2); \
        ESC_PARA_INIT(&(para_array)[2], 3); \
        ESC_PARA_INIT(&(para_array)[3], 4); \
    } while (0)

/**
 * @brief Initialize speed low-pass filter for a single motor.
 *
 * Uses per-motor OVER_ZERO_FILTER_FC_HZ_MOTORx / _TS_MOTORx defines.
 *
 * @param[out] filter  Pointer to over_zero_lpf_t to fill.
 * @param[in]  N       Motor index (1-4).
 */
#define OVER_ZERO_FILTER_INIT(filter, N)                                    \
    do {                                                                    \
        over_zero_filter_init((filter),                                     \
                              OVER_ZERO_FILTER_FC_HZ_MOTOR##N,              \
                              OVER_ZERO_FILTER_TS_MOTOR##N);                \
    } while (0)

/**
 * @brief Initialize speed low-pass filters for all four motors.
 *
 * @param[out] filter_array  over_zero_lpf_t array with at least 4 elements.
 */
#define OVER_ZERO_FILTER_INIT_ALL(filter_array)         \
    do {                                                \
        OVER_ZERO_FILTER_INIT(&(filter_array)[0], 1);  \
        OVER_ZERO_FILTER_INIT(&(filter_array)[1], 2);  \
        OVER_ZERO_FILTER_INIT(&(filter_array)[2], 3);  \
        OVER_ZERO_FILTER_INIT(&(filter_array)[3], 4);  \
    } while (0)

/**
 * @brief Initialize over-zero cfg and PI parameters for a single motor.
 *
 * @param[out] cfg     Pointer to over_zero_cfg_t to fill.
 * @param[out] pi_para Pointer to over_zero_pi_para_t to fill.
 */
#define ESC_OVER_ZERO_PARA_INIT(cfg, pi_para)                                   \
    do {                                                                        \
        (cfg)->motor_dir                  = motor_dir_forward;                  \
        (cfg)->pole_num                   = 7;                                  \
        (cfg)->loop_time_in_sec           = 1.0f / PWM_FREQUENCY;               \
        (cfg)->last_interval              = interval_init;                      \
        (cfg)->delay_degree_30            = 0;                                  \
        (cfg)->number_consecutive_zeros_w = 0;                                  \
        (cfg)->adc_zero_ph                = 0;                                  \
        (cfg)->last_interval_tick         = 0;                                  \
        (cfg)->number_consecutive_zeros   = 0;                                  \
        (cfg)->open_tick                  = 0;                                  \
        (cfg)->interval_tick              = 0;                                  \
        (cfg)->speed_tick                 = 0;                                  \
        (cfg)->interval                   = interval_init;                      \
        (cfg)->switch_flag                = 0;                                  \
        (pi_para)->dt                     = 0.0001f;                            \
        (pi_para)->kp                     = 1.5f;                              \
        (pi_para)->ki                     = 5.5f;                               \
        (pi_para)->integral_max           = OVER_ZERO_PI_PWM_OUT_MAX * 2;       \
        (pi_para)->integral_min           = -OVER_ZERO_PI_PWM_OUT_MAX * 2;      \
        (pi_para)->output_max             = OVER_ZERO_PI_PWM_OUT_MAX/2;           \
        (pi_para)->output_min             = OVER_ZERO_PI_PWM_OUT_MIN;           \
        (pi_para)->target                 = 5000.0f;                            \
        (pi_para)->mem                    = 0;                                  \
        (pi_para)->cur                    = 0;                                  \
        (pi_para)->outval                 = 0;                                  \
    } while (0)

/**
 * @brief Initialize over-zero cfg and PI parameters for all four motors.
 *
 * @param[out] cfg_array     over_zero_cfg_t array with at least 4 elements.
 * @param[out] pi_para_array over_zero_pi_para_t array with at least 4 elements.
 */
#define ESC_OVER_ZERO_PARA_INIT_ALL(cfg_array, pi_para_array)                \
    do {                                                                     \
        ESC_OVER_ZERO_PARA_INIT(&(cfg_array)[0], &(pi_para_array)[0]);       \
        ESC_OVER_ZERO_PARA_INIT(&(cfg_array)[1], &(pi_para_array)[1]);       \
        ESC_OVER_ZERO_PARA_INIT(&(cfg_array)[2], &(pi_para_array)[2]);       \
        ESC_OVER_ZERO_PARA_INIT(&(cfg_array)[3], &(pi_para_array)[3]);       \
    } while (0)

#endif