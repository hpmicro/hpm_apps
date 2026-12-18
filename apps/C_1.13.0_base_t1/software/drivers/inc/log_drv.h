/*
 * Copyright (c) 2021-2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#ifndef __LOG_DRV_H_
#define __LOG_DRV_H_

#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#define LOG_LEVEL_DEBUG   0
#define LOG_LEVEL_INFO    1
#define LOG_LEVEL_WARNING 2
#define LOG_LEVEL_ERROR   3

#define CFG_LOG_LEVEL LOG_LEVEL_WARNING

#if (CFG_LOG_LEVEL <= LOG_LEVEL_ERROR)
#define LOG_ERROR(format, ...) \
    log_stash_info(LOG_LEVEL_ERROR, format, ##__VA_ARGS__)
#define LOG_ERROR_ARRAY(array, arraylenth, format, ...) \
    log_stash_array(LOG_LEVEL_ERROR, array, arraylenth, format, ##__VA_ARGS__)
#else
#define LOG_ERROR(format, ...)
#define LOG_ERROR_ARRAY(array, arraylenth, format, ...)
#endif

#if (CFG_LOG_LEVEL <= LOG_LEVEL_WARNING)
#define LOG_WARNING(format, ...) \
    log_stash_info(LOG_LEVEL_WARNING, format, ##__VA_ARGS__)
#define LOG_WARNING_ARRAY(array, arraylenth, format, ...) \
    log_stash_array(LOG_LEVEL_WARNING, array, arraylenth, format, ##__VA_ARGS__)
#else
#define LOG_WARNING(format, ...)
#define LOG_WARNING_ARRAY(array, arraylenth, format, ...)
#endif

#if (CFG_LOG_LEVEL <= LOG_LEVEL_INFO)
#define LOG_INFO(format, ...) \
    log_stash_info(LOG_LEVEL_INFO, format, ##__VA_ARGS__)
#define LOG_INFO_ARRAY(array, arraylenth, format, ...) \
    log_stash_array(LOG_LEVEL_INFO, array, arraylenth, format, ##__VA_ARGS__)
#else
#define LOG_INFO(format, ...)
#define LOG_INFO_ARRAY(array, arraylenth, format, ...)
#endif

#if (CFG_LOG_LEVEL <= LOG_LEVEL_DEBUG)
#define LOG_DEBUG(format, ...) \
    log_stash_info(LOG_LEVEL_DEBUG, format, ##__VA_ARGS__)
#define LOG_DEBUG_ARRAY(array, arraylenth, format, ...)\
    log_stash_array(LOG_LEVEL_DEBUG, array, arraylenth, format, ##__VA_ARGS__)
#else
#define LOG_DEBUG(format, ...)
#define LOG_DEBUG_ARRAY(array, arraylenth, format, ...)
#endif

void log_stash_info(int16_t s16Level, char* p_s8Info, ...);
void log_stash_array(int16_t s16Level, uint8_t* p_u8Array, uint16_t u16ArrayLenth, char* p_s8Info, ...);

#endif
