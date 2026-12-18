/*
 * Copyright (c) 2021-2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#ifndef __BASE_T1_DRIVERS_H_
#define __BASE_T1_DRIVERS_H_

#include "board.h"
#include "pinmux.h"
#include "hpm_gpio_drv.h"

/* Board driver error codes */
#define BASE_T1_EER_OK         (0)
#define BASE_T1_EER_ERROR      (-1)
#define BASE_T1_EER_INVALID_ID (-2)

/* IRQ callback type */
typedef void (*base_t1_irq_cb_func)(void);

#include "base_t1_key_drv.h"
#include "base_t1_led_drv.h"

#endif
