# Copyright (c) 2026 HPMicro four-axis FOC project
# SPDX-License-Identifier: BSD-3-Clause
#
# MCU EtherCAT 主站工程。结构与 hpm_apps/apps/ecat_master_motor_control 同构，
# 但一个从站 = 四根轴，因此必须放宽 CherryECAT 的单 SM PDO 数量。
cmake_minimum_required(VERSION 3.13)

set(APP_VERSION_STRING "\"1.13.0\"")

set(CONFIG_FREERTOS 1)
set(CONFIG_CHERRYECAT 1)
set(CONFIG_A_CHERRYECAT 1)
set(CONFIG_CHERRYECAT_OSAL "freertos")

# CherryECAT 走通用 ENET MAC（片内 ESC 只能做从站），不要启用 ESC 从站侧
set(CONFIG_ENET_PHY 1)
set(APP_USE_ENET_PORT_COUNT 1)
# hpm6800evk 只支持 RGMII + RTL8211；显式指定接口可避免板级 CMakeLists
# 走 "default RGMII" 的 WARNING 分支，同时保证 HPM_ENET_RGMII 被定义。
set(APP_USE_ENET_ITF_RGMII 1)
set(APP_USE_ENET_PHY_RTL8211 1)

# CherryECAT 的 port/netdev_hpmicro.c 要求编译期定义 RMII 或 RGMII，
# 否则 #error。SDK 1.13.0 的 hpm6800evk 板级定义的是 HPM_ENET_RGMII，
# 名字不配套，所以这里必须自己补 -DRGMII=1；inc/ec_config.h 里另有
# 等价兜底，保证 SES / 手工 gcc 构建也不会漏。
# 换成 RMII 目标板时：同时换 -DBOARD=xxx 并传 -DEC_ENET_INF=RMII。
if(NOT DEFINED EC_ENET_INF)
    set(EC_ENET_INF "RGMII")
endif()

set(CONFIG_CHERRYSH 1)
set(CONFIG_CHERRYSH_INTERFACE "uart")

if("${HPM_BUILD_TYPE}" STREQUAL "")
    set(HPM_BUILD_TYPE flash_sdram_xip)
endif()

find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

project(ecat_master_four_axis)

# --- 关键：官方 ec_config.h 默认 CONFIG_EC_PER_SM_MAX_PDOS = 3，
#     本项目 SM2 / SM3 各有 4 个 PDO（四轴），不改会截断第 4 轴。
#     这些值同时写在 inc/ec_config.h 里（双保险）：命令行定义优先，
#     头文件定义保证在别的构建系统（SES / 手工 gcc）里也不会被截成 3。
sdk_compile_definitions(-DCONFIG_EC_PER_SM_MAX_PDOS=4)
sdk_compile_definitions(-DCONFIG_EC_PER_PDO_MAX_PDO_ENTRIES=8)
sdk_compile_definitions(-DCONFIG_EC_MAX_PDO_BUFSIZE=2048)
sdk_compile_definitions(-D${EC_ENET_INF}=1)

# --- 桥接 UART：按目标板在编译命令行覆盖，例如
#     -DHOST_BRIDGE_UART_BASE=BOARD_UART2_BASE
#     具体宏名见 src/bridge_io_uart.c

sdk_compile_options("-O2")
sdk_ld_options("-lm")

sdk_inc(inc)

sdk_app_src(src/four_axis_pdo.c)
sdk_app_src(src/cia402_four_axis.c)
sdk_app_src(src/host_bridge.c)
sdk_app_src(src/bridge_io_uart.c)
sdk_app_src(src/main.c)

# 从 tool/ecat_master 回到 hpm_apps 根目录
add_subdirectory(../../../.. hpm_apps/build_tmp)

generate_ide_projects()
