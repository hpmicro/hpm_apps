/*
 * Copyright (c) 2025, sakumisu
 * SPDX-License-Identifier: Apache-2.0
 *
 * 本文件照抄 hpm_apps/apps/ethercat_master/software/inc/ec_config.h，
 * 只改一处：CONFIG_EC_PER_SM_MAX_PDOS 从 3 提到 4（本项目一个从站
 * 的 SM2/SM3 各挂 4 个 PDO，官方默认 3 会截断第 4 轴）。
 *
 * CherryECAT 的 ec_master.h 用 #include "ec_config.h" 找它，CMake 里
 * 必须由 sdk_inc(inc) 把本目录放进头文件搜索路径，否则编译报找不到。
 */
#ifndef EC_CONFIG_H
#define EC_CONFIG_H

#define CONFIG_EC_PRINTF(...) printf(__VA_ARGS__)

#ifndef CONFIG_EC_DBG_LEVEL
#define CONFIG_EC_DBG_LEVEL EC_DBG_INFO
#endif

#ifndef CONFIG_EC_SLAVE_DBG_LEVEL
#define CONFIG_EC_SLAVE_DBG_LEVEL EC_DBG_INFO
#endif

#define CONFIG_EC_PRINTF_COLOR_ENABLE

#define EC_FAST_CODE_SECTION __attribute__((section(".fast")))

#define CONFIG_EC_CMD_ENABLE

/*
 * CherryECAT port/netdev_hpmicro.c 第 13 行用
 *   #if !defined(RMII) && !defined(RGMII) #error ...
 * 强制要求指定 ENET 接口类型，否则直接编译失败；报错文本也明确要求
 * "define RMII or RGMII in ec_config.h"。
 *
 * 但 SDK 1.13.0 的 hpm6800evk 板级 CMakeLists 只定义 HPM_ENET_RGMII=1，
 * 并不定义 RGMII，于是 netdev_hpmicro.c 会落到 RMII 分支去引用
 * BOARD_ENET_RMII —— 而该板 board.h 根本没有这个宏，编译直接报错。
 * 这里按板级配置补齐，头文件与 CMake 命令行宏是双保险。
 *
 * ec_master.h 第 14 行会包含本文件，且 netdev_hpmicro.c 在接口判断之前
 * 就 include 了 ec_master.h，所以这里的定义对判断是可见的。
 *
 * 命令行 -DRGMII=1 / -DRMII=1 优先；换 RMII 板时只需在 CMake 传
 * -DEC_ENET_INF=RMII，下面的兜底不会覆盖它。
 */
#if defined(HPM_ENET_RGMII) && !defined(RMII) && !defined(RGMII)
#define RGMII 1
#endif
#if !defined(RMII) && !defined(RGMII)
#define RGMII 1 /* 本工程目标板 hpm6800evk 仅支持 RGMII */
#endif

#ifndef CONFIG_EC_MAX_NETDEVS
#define CONFIG_EC_MAX_NETDEVS 1
#endif

#ifndef CONFIG_EC_NONPERIOD_PRIO
#define CONFIG_EC_NONPERIOD_PRIO 0
#endif

#ifndef CONFIG_EC_NONPERIOD_STACKSIZE
#define CONFIG_EC_NONPERIOD_STACKSIZE 2048
#endif

#ifndef CONFIG_EC_NONPERIOD_INTERVAL_MS
#define CONFIG_EC_NONPERIOD_INTERVAL_MS 10
#endif

#ifndef CONFIG_EC_NONPERIOD_WAITERS
#define CONFIG_EC_NONPERIOD_WAITERS 20
#endif

#ifndef CONFIG_EC_SCAN_PRIO
#define CONFIG_EC_SCAN_PRIO 10
#endif

#ifndef CONFIG_EC_SCAN_STACKSIZE
#define CONFIG_EC_SCAN_STACKSIZE 4096
#endif

#ifndef CONFIG_EC_SCAN_INTERVAL_MS
#define CONFIG_EC_SCAN_INTERVAL_MS 100
#endif

/* 四轴：每个 SyncManager 上挂 4 个 PDO，不能沿用官方单轴例程的 3 */
#ifndef CONFIG_EC_PER_SM_MAX_PDOS
#define CONFIG_EC_PER_SM_MAX_PDOS 4
#endif

#ifndef CONFIG_EC_PER_PDO_MAX_PDO_ENTRIES
#define CONFIG_EC_PER_PDO_MAX_PDO_ENTRIES 8
#endif

#ifndef CONFIG_EC_MAX_PDO_BUFSIZE
#define CONFIG_EC_MAX_PDO_BUFSIZE 2048
#endif

#ifndef CONFIG_EC_MAX_ENET_TXBUF_COUNT
#define CONFIG_EC_MAX_ENET_TXBUF_COUNT 10
#endif

#ifndef CONFIG_EC_MAX_ENET_RXBUF_COUNT
#define CONFIG_EC_MAX_ENET_RXBUF_COUNT 10
#endif

#ifndef CONFIG_EC_EOE_PRIO
#define CONFIG_EC_EOE_PRIO 30
#endif

#ifndef CONFIG_EC_EOE_STACKSIZE
#define CONFIG_EC_EOE_STACKSIZE 4096
#endif

#endif /* EC_CONFIG_H */
