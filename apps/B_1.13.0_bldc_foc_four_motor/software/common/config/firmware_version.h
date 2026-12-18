/*
 * Copyright (c) 2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Firmware release identifiers; 固件发布标识。
 */

#ifndef FIRMWARE_VERSION_H
#define FIRMWARE_VERSION_H

#include <stdint.h>

/**
 * @brief Common product build identifier.
 *        ;双核共用的产品构建号。
 * @note Increment this value for every released Core0/Core1 image pair; 每次发布一组 Core0/Core1 镜像时递增此值。
 */
#define FW_BUILD_ID                 (0x00000004UL)
#define FW_RELEASE_ID               "FOUR-AXIS-1.35"

/**
 * @brief Core0 firmware release encoded as 0xMMNN.
 *        ;Core0 固件版本，编码格式为 0xMMNN。
 * @note The value 0x0135 is printed as 1.35, where both fields are hexadecimal; 0x0135 打印为 1.35，两个字段均为十六进制。
 */
#define CORE0_FW_VERSION            (0x0135U)

/**
 * @brief Core1 firmware release encoded as 0xMMNN.
 *        ;Core1 固件版本，编码格式为 0xMMNN。
 * @note Core1 publishes this value through shared memory after boot. Core0 must print the published value instead of assuming this definition; Core1 启动后通过共享内存发布此值，Core0 必须打印实际发布值而非假定此定义。
 */
#define CORE1_FW_VERSION            (0x0135U)

/**
 * @brief Extract the hexadecimal major version field.
 *        ;获取十六进制主版本字段。
 */
#define FW_VERSION_MAJOR(version)   (((uint32_t)(version) >> 8U) & 0xFFU)
/**
 * @brief Extract the hexadecimal minor version field.
 *        ;获取十六进制次版本字段。
 */
#define FW_VERSION_MINOR(version)   ((uint32_t)(version) & 0xFFU)

#endif /* FIRMWARE_VERSION_H */
