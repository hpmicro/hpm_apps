/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#ifndef ESC_PWM_H
#define ESC_PWM_H

#include "board.h"
#include "hpm_pwm_drv.h"
#include "over_zero.h"
#include "config.h"
#include "esc_adc.h"

typedef struct esc_para esc_para_t;

/**
 * @brief Initialize ESC PWM module with six-channel complementary output.
 *
 * Configures the PWM timer with the given reload value and sets up six
 * waveform output channels (U/V/W high-side and low-side) for BLDC motor
 * control. A hardware-triggered shadow register update is also configured
 * for synchronized duty-cycle changes.
 *
 * @param[in] ptr Pointer to the PWM peripheral instance (e.g. HPM_PWM0).
 * @param[in] uh  PWM output channel index for U-phase high-side.
 * @param[in] ul  PWM output channel index for U-phase low-side.
 * @param[in] vh  PWM output channel index for V-phase high-side.
 * @param[in] vl  PWM output channel index for V-phase low-side.
 * @param[in] wh  PWM output channel index for W-phase high-side.
 * @param[in] wl  PWM output channel index for W-phase low-side.
 */
void esc_pwm_init(PWM_Type *ptr, uint8_t uh, uint8_t ul, uint8_t vh, uint8_t vl, uint8_t wh, uint8_t wl);

/**
 * @brief Set PWM duty cycle for forward rotation at a given commutation step.
 *
 * Updates the compare values for the two active phases according to the
 * six-step commutation sequence (forward direction). The high-side of the
 * driving phase is set to (PWM_RELOAD - duty) while the complementary
 * low-side is forced to PWM_RELOADO (always off).
 *
 * @param[in] ptr  Pointer to the PWM peripheral instance.
 * @param[in] duty PWM duty-cycle value (compare threshold).
 * @param[in] step Current commutation step (@ref over_zero_interval_t).
 */
void esc_pwm_set_duty_forward(PWM_Type *ptr, uint16_t duty, uint8_t step);

/**
 * @brief Set PWM duty cycle for reverse rotation at a given commutation step.
 *
 * Updates the compare values for the two active phases according to the
 * six-step commutation sequence (reverse direction). The high-side of the
 * driving phase is set to (PWM_RELOAD - duty) while the complementary
 * low-side is forced to PWM_RELOADO (always off).
 *
 * @param[in] ptr  Pointer to the PWM peripheral instance.
 * @param[in] duty PWM duty-cycle value (compare threshold).
 * @param[in] step Current commutation step (@ref over_zero_interval_t).
 */
void esc_pwm_set_duty_reverse(PWM_Type *ptr, uint16_t duty, uint8_t step);

/**
 * @brief Set PWM duty cycle with automatic direction selection.
 *
 * Dispatches to @ref esc_pwm_set_duty_forward or @ref esc_pwm_set_duty_reverse
 * based on the motor direction stored in the configuration.
 *
 * @param[in] para Pointer to the ESC parameter structure (provides pwm_ptr).
 * @param[in] cfg  Pointer to the zero-crossing configuration (for direction and interval).
 */
void esc_pwm_set_duty(volatile esc_para_t *para, volatile over_zero_cfg_t *cfg);

/**
 * @brief Disable all six PWM output channels.
 *
 * Sets the compare value of every U/V/W high-side and low-side channel
 * to PWM_RELOADO, effectively turning off all power-stage outputs.
 *
 * @param[in] ptr Pointer to the PWM peripheral instance.
 */
void esc_pwm_disable(PWM_Type *ptr);

/**
 * @brief Initialize the hardware sync timer (SYNT) for PWM triggering.
 *
 * Configures the TRGM to route the PWM sync trigger to all four motor
 * PWM modules, then sets up a one-shot SYNT counter that fires a single
 * synchronization pulse after the configured delay.
 */
void esc_pwm_synt_init(void);

/**
 * @brief Initialize TRGM output routing for external PWM monitoring.
 *
 * Routes PWM3 trigger outputs 8 and 9 through TRGM to external I/O pins
 * (TRGM_P_14 and TRGM_P_15), and enables the corresponding I/O outputs.
 * This allows external observation of the PWM switching pattern.
 */
void esc_pwm_out_by_trgm_init(void);

/**
 * @brief Configure PWM trigger-to-ADC via TRGM for synchronized sampling.
 *
 * Sets up a dedicated PWM output compare channel that fires at (PWM_RELOAD - offset),
 * and routes the trigger through TRGM to the specified ADC trigger input.
 * This allows ADC sampling to be synchronized with a specific point in the PWM cycle.
 *
 * @param[in] ptr         Pointer to the PWM peripheral instance.
 * @param[in] trgm_input  TRGM input source for the PWM trigger signal.
 * @param[in] trgm_output TRGM output destination (ADC trigger input).
 */
void esc_pwm_trigger_adc_by_trgm_init(PWM_Type *ptr, uint8_t trgm_input, uint8_t trgm_output);

/**
 * @brief Generate an audible beep using PWM on two motor phases.
 *
 * Reconfigures the PWM module to produce an audible tone at @p beep_freq Hz.
 * Two complementary channels (typically U-phase high-side and V-phase low-side)
 * are driven to vibrate the motor windings. After calling this function, the
 * PWM is left running at the beep frequency; re-initialization via
 * esc_pwm_init() is required to resume normal motor operation.
 *
 * @param[in] ptr       Pointer to the PWM peripheral instance.
 * @param[in] uh        PWM output channel index for the first phase (e.g. U high-side).
 * @param[in] vl        PWM output channel index for the second phase (e.g. V low-side).
 * @param[in] beep_freq Desired beep frequency in Hz.
 */
void esc_pwm_sound(PWM_Type *ptr, uint8_t uh, uint8_t vl, uint16_t beep_freq);

/**
 * @brief Initialize PWM hardware for a single motor.
 *
 * Calls esc_pwm_init() with BOARD_MOTORx_PWM and the six output-pin
 * definitions for motor @p N (1-4).
 *
 * @param[in] N  Motor index (1, 2, 3, or 4).
 */
#define ESC_PWM_INIT(N)                                                     \
    do {                                                                    \
        esc_pwm_init(BOARD_MOTOR##N##_PWM,                                  \
                     BOARD_MOTOR##N##_UH_PWM_OUTPIN,                        \
                     BOARD_MOTOR##N##_UL_PWM_OUTPIN,                        \
                     BOARD_MOTOR##N##_VH_PWM_OUTPIN,                        \
                     BOARD_MOTOR##N##_VL_PWM_OUTPIN,                        \
                     BOARD_MOTOR##N##_WH_PWM_OUTPIN,                        \
                     BOARD_MOTOR##N##_WL_PWM_OUTPIN);                       \
    } while (0)

/**
 * @brief Initialize PWM hardware for all four motors at once.
 */
#define ESC_PWM_INIT_ALL()      \
    do {                        \
        ESC_PWM_INIT(1);        \
        ESC_PWM_INIT(2);        \
        ESC_PWM_INIT(3);        \
        ESC_PWM_INIT(4);        \
    } while (0)

#endif /* ESC_PWM_H */
