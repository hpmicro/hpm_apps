/*
 * Copyright (c) 2023 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#ifndef OVER_ZERO_H
#define OVER_ZERO_H
#include <stdio.h>
#include <stdlib.h>
#include "hpm_common.h"
/**
 * @brief Motor Direction
 *
 */
typedef enum {
    motor_dir_forward = 0,  /**< forward */
    motor_dir_reverse = 3   /**< reverse */
} motor_dir_t;

typedef enum {
    interval_init   = 0,  /**< Initialization */
    interval_w_down = 1,  /**< w down */
    interval_v_up   = 2,  /**< v up */
    interval_u_down = 3,  /**< u down */
    interval_w_up   = 4,  /**< w up */
    interval_v_down = 5,  /**< v down */
    interval_u_up   = 6   /**< u up */
} over_zero_interval_t;

/**
 * @brief Over-zero method configuration data
 *
 */
typedef struct over_zero_cfg {
    int32_t  adc_u;                        /**< adc u value */
    int32_t  adc_v;                        /**< adc v value */
    int32_t  adc_w;                        /**< adc w value */
    uint32_t number_consecutive_zeros;     /**< Number of consecutive zero passes any phase */
    uint32_t number_consecutive_zeros_w;   /**< Number of consecutive zero passes w phase */
    uint32_t delay_degree_30;              /**< Thirty-degree delay value */
    uint32_t last_interval_tick;           /**< The cycle interval of the last commutation is used to deduce the moment of the next commutation of 30 degrees */
    uint32_t open_tick;                    /**< open ticks */
    uint32_t interval_tick;                /**< interval ticks */
    motor_dir_t           motor_dir;       /**< Motor Direction forward: Positive(1-6), reverse Reverse(6-1) */
    uint8_t               adc_zero_ph;     /**< Phase of adc over zero 1: u, 2: v, 3: w */
    over_zero_interval_t  last_interval;   /**< last interval */
    over_zero_interval_t  next_interval;   /**< next interval */
    uint32_t              speed_tick;      /**< Speed count, unit cycle */
    over_zero_interval_t  interval;        /**< The phase sequence number corresponding to the passing zero point */
    uint8_t               pole_num;        /**< Number of motor pole pairs */
    float                 loop_time_in_sec; /**< Time interval to get the position, unit: s */
    volatile uint8_t      switch_flag;
} over_zero_cfg_t;

/**
 * @brief Filtering and phase-locked loop parameters
 *
 */
typedef struct over_zero_spd_par {
    float speed;        /**< speed */
    float err;          /**< speed error */
    float err_last;     /**< Last error */
    float filter_coef;  /**< Low-pass filter, filter coefficient */
    float speedout;     /**< Post-processing speed */
    float kp;           /**< pi kp */
    float ki;           /**< pi ki */
    float mem;          /**< integral storage space */
    float integral_max; /**< integral max */
    float integral_min; /**< integral min */
    float output_max;   /**< output max */
    float output_min;   /**< output min */
    void (*func_getspd)(void *str);
} over_zero_spd_para_t;

/**
 * @brief Speed PID control
 *
 */
typedef struct over_zero_pi_para {
    float dt;
    float kp;           /**< Kp */
    float ki;           /**< Ki */
    float integral_max; /**< integral max */
    float integral_min; /**< integral min */
    float output_max;   /**< output max */
    float output_min;   /**< output min */
    float target;       /**< Target parameters */
    float mem;          /**< integral Data */
    float cur;          /**< Sampling data */
    float outval;       /**< Output Data */
} over_zero_pi_para_t;

int8_t over_zero_location(volatile over_zero_cfg_t *cfg);

/**
 * @brief Get commutation position
 *
 * @param[inout] cfg @ref over_zero_cfg_t
 * @return Current commutation interval
 */
uint8_t over_zero_step_get(volatile over_zero_cfg_t *cfg, uint8_t filter_num, uint8_t degree_30_offset);

typedef struct esc_para esc_para_t;

/**
 * @brief Speed filter
 *
 * @param[inout] par @ref over_zero_spd_para_t
 * @return speed value
 */
float over_zero_speed_filter(over_zero_spd_para_t *par);

/**
 * @brief Speed pi control
 *
 * @param[in] par @ref over_zero_pi_para_t
 * @return  pwm duty cycle
 */
float over_zero_pi_contrl(over_zero_pi_para_t *par);

/**
 * @brief Feed three-phase ADC samples into the zero-crossing detection structure.
 *
 * @param[out] cfg   Zero-crossing detection config handle
 * @param[in]  adc_u U-phase ADC raw value
 * @param[in]  adc_v V-phase ADC raw value
 * @param[in]  adc_w W-phase ADC raw value
 */
void over_zero_step_get_samples(volatile over_zero_cfg_t *cfg, uint16_t adc_u, uint16_t adc_v, uint16_t adc_w);

#endif
