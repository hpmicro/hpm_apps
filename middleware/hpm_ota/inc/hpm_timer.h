/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef __HPM_TIMER_H
#define __HPM_TIMER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the HPM machine timer.
 */
void hpm_timer_init(void);

/**
 * @brief Clear the timer reference point.
 */
void hpm_timer_clear(void);

/**
 * @brief Get elapsed time in milliseconds since init/clear.
 *
 * @return elapsed milliseconds.
 */
uint32_t hpm_timer_get_ms(void);

/**
 * @brief Get elapsed time in microseconds since init/clear.
 *
 * @return elapsed microseconds.
 */
uint32_t hpm_timer_get_us(void);

/**
 * @brief Blocking delay in milliseconds.
 *
 * @param [in] ms delay time in milliseconds.
 */
void hpm_timer_delay_ms(uint32_t ms);

/**
 * @brief Blocking delay in microseconds.
 *
 * @param [in] us delay time in microseconds.
 */
void hpm_timer_delay_us(uint32_t us);

#ifdef __cplusplus
}
#endif

#endif /* __HPM_TIMER_H */
