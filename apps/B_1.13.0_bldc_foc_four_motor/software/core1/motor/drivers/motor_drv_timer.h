/*
 * Copyright (c) 2025 hpmicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */


#ifndef MOTOR_DRV_TIMER_H
#define MOTOR_DRV_TIMER_H

#include "board.h" 

#if defined(__cplusplus)
extern "C" {
#endif /* __cplusplus */

/**
 * @brief Initialize FOC timing resources.
 *        ;初始化 FOC 定时资源。
 */
void timer_init(void);

#if defined(__cplusplus)
}
#endif /* __cplusplus */

#endif /* MOTOR_DRV_TIMER_H */
