/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef ECAT_FOE_SUPPORT_H
#define ECAT_FOE_SUPPORT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "ecat_def.h"
#include "ecat_config.h"

#define FOE_FILE_MAX_SIZE FLASH_FILE_SIZE
#define FOE_FILE_TOTAL_SIZE (FLASH_ADDR_BASE + FLASH_USER_APP1_ADDR + FLASH_USER_APP1_SIZE) /* end address ;存储区域结束地址。 */
#define FOE_FILE_ADDR       (FLASH_ADDR_BASE + FLASH_USER_APP1_ADDR)

extern bool foe_reset_request;

/**
 * @brief Initialize the FoE flash backend.
 *        ;初始化 FoE Flash 后端。
 *
 * @return Initialization result. ;初始化结果。
 */
int8_t foe_support_init(void);
/**
 * @brief Reset the SoC after a completed FoE update.
 *        ;FoE 升级完成后复位 SoC。
 */
void foe_support_soc_reset(void);
/**
 * @brief Resolve the storage address of a FoE file.
 *        ;获取 FoE 文件的存储地址。
 *
 * @param [in] name FoE file name buffer. ;FoE 文件名缓冲区。
 * @param [in] name_size File name length in bytes. ;文件名长度，单位字节。
 * @return Flash storage address. ;Flash 存储地址。
 */
uint32_t foe_support_get_file_addr(uint16_t MBXMEM * name, uint16_t name_size);
/**
 * @brief Resolve the permitted size of a FoE file.
 *        ;获取 FoE 文件允许的大小。
 *
 * @param [in] name FoE file name buffer. ;FoE 文件名缓冲区。
 * @param [in] name_size File name length in bytes. ;文件名长度，单位字节。
 * @return Permitted file size in bytes. ;允许的文件大小，单位字节。
 */
uint32_t foe_support_get_file_size(uint16_t MBXMEM * name, uint16_t name_size);
/**
 * @brief Store one FoE data segment.
 *        ;存储一个 FoE 数据分段。
 *
 * @param [in] offset Segment offset in the target file. ;目标文件内的分段偏移量。
 * @param [in] data FoE data buffer. ;FoE 数据缓冲区。
 * @param [in] size Data length in bytes. ;数据长度，单位字节。
 * @param [in] data_following Nonzero when more data follows. ;非零表示后续还有数据。
 * @return Storage result. ;存储结果。
 */
int8_t foe_support_store_data(uint32_t offset, uint16_t MBXMEM * data, uint16_t size, uint8_t data_following);

#ifdef __cplusplus
}
#endif

#endif /* ECAT_FOE_SUPPORT_H */
