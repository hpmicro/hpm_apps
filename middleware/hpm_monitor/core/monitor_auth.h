/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef __MONITOR_AUTH_H
#define __MONITOR_AUTH_H

#include <stdint.h>

/**
 * Handle an AUTH_CHALLENGE frame in place.
 *
 * On success, `data` is rewritten into a complete AUTH_RESPONSE frame
 * (payload + frame length); the caller still has to fill result/index/
 * timing/CRC via the usual ACK path.
 *
 * @return RESULT_SUCCESS or a MONITOR_RESULT error code.
 */
uint16_t monitor_auth_process(uint8_t *data, uint32_t length);

#endif /* __MONITOR_AUTH_H */
