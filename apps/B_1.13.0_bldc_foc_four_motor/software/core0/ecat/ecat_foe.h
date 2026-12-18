/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

/**
 * @brief EtherCAT FoE and EEPROM-emulation service interface.
 *        ;EtherCAT FoE 与 EEPROM 仿真服务接口。
 */

#ifndef ECAT_FOE_H
#define ECAT_FOE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize EtherCAT FoE services.
 *        ;初始化 EtherCAT FoE 服务。
 *
 * @return Service initialization result. ;服务初始化结果。
 */
int hpm_ecat_foe_init(void);
/**
 * @brief Run the EtherCAT FoE main service loop.
 *        ;运行 EtherCAT FoE 主服务循环。
 *
 * @return Service processing result. ;服务处理结果。
 */
int hpm_ecat_foe_task(void);
int hpm_ecat_foe_cia402_init(void);

#ifdef __cplusplus
}
#endif

#endif /* ECAT_FOE_H */
