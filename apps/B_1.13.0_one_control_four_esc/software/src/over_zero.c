/*
 * Copyright (c) 2023 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

/**
 * @file    over_zero.c
 * @brief   BLDC sensorless BEMF zero-crossing detection & open-loop startup.
 *
 * This module implements:
 *   - BEMF zero-crossing detection  (over_zero_step_get)
 *   - Speed PI closed-loop control  (over_zero_pi_contrl)
 */

#include "over_zero.h"
#include "config.h"
#include "math.h"

inline void over_zero_step_get_samples(volatile over_zero_cfg_t *cfg,
                                uint16_t adc_u, uint16_t adc_v, uint16_t adc_w)
{
    cfg->adc_u = adc_u;
    cfg->adc_v = adc_v;
    cfg->adc_w = adc_w;
}

/* ===================================================================
 *  BEMF zero-crossing detection — core state machine
 * =================================================================== */
int8_t over_zero_location(volatile over_zero_cfg_t *cfg)
{
    int32_t adc_over_zero_w;
    
    /* Virtual neutral = (U + V) / 2, compare against W */
    adc_over_zero_w = (cfg->adc_u + cfg->adc_v) >> 1;

    if (cfg->adc_zero_ph == 0) {
        if (adc_over_zero_w - cfg->adc_w > 0) {
            cfg->number_consecutive_zeros_w++;
            if (cfg->number_consecutive_zeros_w > OVER_ZERO_INIT_FILTER_TIMES) {
                cfg->adc_zero_ph = 1;
                cfg->number_consecutive_zeros_w = 0;
            }
        } else {
            cfg->number_consecutive_zeros_w = 0;
            return -1;      /* Waiting for first zero-cross */
        }
    } else if (cfg->adc_zero_ph == 1) {
        if (adc_over_zero_w - cfg->adc_w > 0) {
            cfg->number_consecutive_zeros_w++;
            if (cfg->number_consecutive_zeros_w > OVER_ZERO_INIT_FILTER_TIMES) {
                cfg->adc_zero_ph = 2;
            }
        } else {
            cfg->number_consecutive_zeros_w = 0;
            return -1;      /* Waiting for second zero-cross */
        }
    } else if (cfg->adc_zero_ph == 2) {
        cfg->adc_zero_ph = 0;
        /* Location done — set initial sector and enter running state */
        cfg->last_interval = interval_w_down;
        cfg->interval      = cfg->last_interval;
        cfg->next_interval = interval_w_down;

        if (cfg->motor_dir == motor_dir_forward) {
            cfg->next_interval = (cfg->interval % 6) + 1;
        } else {
            cfg->next_interval -= 1;
            if (cfg->next_interval == 0) {
                cfg->next_interval = interval_u_up;
            }
        }

        cfg->delay_degree_30           = OVER_ZERO_INIT_FILTER_TIMES;
        cfg->interval_tick            = OVER_ZERO_INIT_FILTER_TIMES;
        cfg->number_consecutive_zeros = 0;
        return 0;  
    }
    return -1;
}

inline uint8_t over_zero_step_get(volatile over_zero_cfg_t *cfg, uint8_t filter_num, uint8_t degree_30_offset)
{
    int32_t adc_over_zero_u, adc_over_zero_v, adc_over_zero_w;

    cfg->interval_tick++;       /* PWM cycles elapsed in this sector */
    cfg->delay_degree_30++;

    /* Compute virtual neutral for each phase */
    adc_over_zero_u = (cfg->adc_w + cfg->adc_v) >> 1;
    adc_over_zero_v = (cfg->adc_w + cfg->adc_u) >> 1;
    adc_over_zero_w = (cfg->adc_u + cfg->adc_v) >> 1;

    /*
        * Look up the next expected sector and motor direction,
        * then check whether the floating phase crosses virtual neutral.
        */
    switch (OVER_ZERO_INDEX_GET(cfg->next_interval, cfg->motor_dir)) {
    /* ---- Forward ---- */
    case OVER_ZERO_INDEX_GET(interval_w_down, motor_dir_forward):
        if (adc_over_zero_w - cfg->adc_w > 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;
    case OVER_ZERO_INDEX_GET(interval_w_up, motor_dir_forward):
        if (adc_over_zero_w - cfg->adc_w < 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;
    case OVER_ZERO_INDEX_GET(interval_v_up, motor_dir_forward):
        if (adc_over_zero_v - cfg->adc_v < 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;
    case OVER_ZERO_INDEX_GET(interval_v_down, motor_dir_forward):
        if (adc_over_zero_v - cfg->adc_v > 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;
    case OVER_ZERO_INDEX_GET(interval_u_down, motor_dir_forward):
        if (adc_over_zero_u - cfg->adc_u > 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;
    case OVER_ZERO_INDEX_GET(interval_u_up, motor_dir_forward):
        if (adc_over_zero_u - cfg->adc_u < 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;

    /* ---- Reverse ---- */
    case OVER_ZERO_INDEX_GET(interval_w_down, motor_dir_reverse):
        if (adc_over_zero_w - cfg->adc_w < 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;
    case OVER_ZERO_INDEX_GET(interval_w_up, motor_dir_reverse):
        if (adc_over_zero_w - cfg->adc_w > 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;
    case OVER_ZERO_INDEX_GET(interval_v_up, motor_dir_reverse):
        if (adc_over_zero_v - cfg->adc_v > 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;
    case OVER_ZERO_INDEX_GET(interval_v_down, motor_dir_reverse):
        if (adc_over_zero_v - cfg->adc_v < 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;
    case OVER_ZERO_INDEX_GET(interval_u_down, motor_dir_reverse):
        if (adc_over_zero_u - cfg->adc_u < 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;
    case OVER_ZERO_INDEX_GET(interval_u_up, motor_dir_reverse):
        if (adc_over_zero_u - cfg->adc_u > 0)  cfg->number_consecutive_zeros++;
        else                                     cfg->number_consecutive_zeros = 0;
        break;

    default:
        break;
    }

    /* ---- Zero-cross confirmation (debounce) ---- */
    if (cfg->number_consecutive_zeros >= filter_num) {
        cfg->number_consecutive_zeros = 0;
        cfg->last_interval_tick       = cfg->interval_tick;
        cfg->interval_tick            = 0;
        cfg->delay_degree_30          = degree_30_offset;

        /* Pre-fetch next commutation sector */
        if (cfg->motor_dir == motor_dir_forward) {
            cfg->next_interval = (cfg->interval % 6) + 1;   /* 1→2→3→4→5→6→1 */
        } else {
            cfg->next_interval -= 1;                        /* 6→5→4→3→2→1→6 */
            if (cfg->next_interval == 0) {
                cfg->next_interval = interval_u_up;
            }
        }
    }

    /* ---- 30° electrical delay: commutate half a sector after ZC ---- */
    if (cfg->delay_degree_30 > (cfg->last_interval_tick >> 1)) {
        cfg->speed_tick = cfg->last_interval_tick;
        cfg->interval   = cfg->next_interval;
    }

    return cfg->interval;
}

/* ===================================================================
 *  Speed estimation & filtering
 * =================================================================== */

/**
 * @brief Speed low-pass filter + PI phase-locked loop.
 *
 * Applies a first-order low-pass filter to the raw speed, then runs a PI
 * loop to produce a smoothed speed output.  Helps suppress jitter caused
 * by commutation noise.
 *
 * @param[in,out] par Speed-filter parameter handle
 * @return Filtered speed value
 */
float over_zero_speed_filter(over_zero_spd_para_t *par)
{
    float portion_p;
    float portion_i;

    /* ---- First-order low-pass filter (EMA form) ----
     * err_last += coef * (err - err_last) is equivalent to
     * coef * err + (1 - coef) * err_last, but saves one multiply and
     * is numerically more stable for a small coef. */
    par->err      = par->speed - par->speedout;
    par->err_last += par->filter_coef * (par->err - par->err_last);

    /* ---- PI loop (both P and I act on the filtered error) ---- */
    portion_p = par->kp * par->err_last;            /* P: proportional */
    portion_i = par->ki * par->err_last + par->mem; /* I: integral accumulator */

    /* Integral clamping (anti-windup) */
    if (portion_i > par->integral_max) {
        portion_i = par->integral_max;
    } else if (portion_i < par->integral_min) {
        portion_i = par->integral_min;
    }
    par->mem = portion_i;

    portion_i += portion_p;                         /* PI sum */

    /* Output clamping */
    if (portion_i > par->output_max) {
        portion_i = par->output_max;
    } else if (portion_i < par->output_min) {
        portion_i = par->output_min;
    }

    par->speedout = portion_i;
    return par->speedout;
}

/* ===================================================================
 *  Speed PI closed-loop control
 * =================================================================== */

/**
 * @brief Speed PI controller (target → PWM duty).
 *
 * Computes PWM duty from the error between target speed and measured
 * feedback.  The integral term is scaled by the sampling period dt so the
 * ki gain stays sample-rate independent.  Includes integral anti-windup
 * clamping and output limiting to prevent deep saturation.
 *
 * @param[in,out] par PI parameter handle (@ref over_zero_pi_para_t)
 * @return PWM duty cycle output
 */
float over_zero_pi_contrl(over_zero_pi_para_t *par)
{
    float error;

    error = par->target - par->cur;

    /* Integral accumulator (scaled by dt) */
    par->mem += par->ki * error * par->dt;

    /* Integral clamping (anti-windup) */
    if (par->mem < par->integral_min) {
        par->mem = par->integral_min;
    } else if (par->mem > par->integral_max) {
        par->mem = par->integral_max;
    }

    /* PI sum */
    par->outval = par->kp * error + par->mem;

    /* Output clamping */
    if (par->outval < par->output_min) {
        par->outval = par->output_min;
    } else if (par->outval > par->output_max) {
        par->outval = par->output_max;
    }

    return par->outval;
}