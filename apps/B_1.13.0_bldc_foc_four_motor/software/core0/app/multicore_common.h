#ifndef MULTICORE_COMMON_H
#define MULTICORE_COMMON_H

#include <stdint.h>

/**
 * @brief Embedded Core1 image exported by the generated image source.
 *        ;由生成镜像源导出的嵌入式 Core1 镜像。
 */
extern const uint32_t sec_core_img_size;
extern const uint8_t sec_core_img[];

/**
 * @brief Hold a secondary CPU during the Core0 boot sequence.
 *        ;在 Core0 启动流程中保持从核。
 *
 * @param [in] cpu_id Secondary CPU ID. ;从核 CPU ID。
 */
void multicore_hold_cpu(uint8_t cpu_id);
/**
 * @brief Release a secondary CPU at an image start address.
 *        ;从指定镜像起始地址释放从核。
 *
 * @param [in] cpu_id Secondary CPU ID. ;从核 CPU ID。
 * @param [in] start_addr Secondary image start address. ;从核镜像起始地址。
 */
void multicore_release_cpu(uint8_t cpu_id, uint32_t start_addr);

#endif /* MULTICORE_COMMON_H */
