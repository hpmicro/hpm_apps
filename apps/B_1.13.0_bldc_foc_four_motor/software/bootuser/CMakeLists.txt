# Copyright (c) 2024 HPMicro
# SPDX-License-Identifier: BSD-3-Clause
#
# bootuser for bldc_foc_four_motor_dualcore_opt (HPM6E80 dual-core)
#
# Mirrors the upgrade-activation flow of
#   hpm5e_ecat_stepper2.0/software/bootuser
#
# Built with the DEFAULT flash_xip linker, so the produced image naturally
# lands at the ROM-expected bootuser slot:
#   nor_cfg_option @ 0x80000400   (provided by the board package)
#   boot header     @ 0x80001000   (provided by SDK hpm_bootheader.c)
#   code            @ 0x80003000   (BOOT_USER slot)
#
# ROM boots from the header at 0x1000, runs this bootuser, which then selects
# a valid APP (APP1/APP2) and jumps to it via hpm_appindex_jump().

cmake_minimum_required(VERSION 3.13)

set(APP_VERSION_STRING "\"1.13.0\"")

set(CONFIG_MBEDTLS 1)
# HPM6E80 has the SDP crypto peripheral; this supplies the mbedTLS alternate
# AES/SHA implementation required by the shared OTA verifier.
set(CONFIG_MBEDTLS_USE_HPM_SDP 1)
set(CONFIG_ECAT_FOE_CHANNEL 1)
set(CONFIG_EEPROM_EMULATION 1)
set(DISABLE_LINKED_PROJECT_BUILD TRUE)
# INCLUDE_BOOTHEADER=1 makes the SDK compile soc/.../boot/hpm_bootheader.c,
# emitting the .boot_header section that ROM reads at 0x1000 to launch this
# bootuser (code at 0x3000). Without it the boot header is empty and ROM
# cannot boot the image. Mirrors hpm5e_ecat_stepper2.0/software/bootuser.
set(INCLUDE_BOOTHEADER 1)
find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

project(boot_user)

sdk_compile_definitions(-DFLASH_XIP=1)
sdk_compile_definitions(-DBOARD_SHOW_CLOCK=0)
# BOOTUSER_ENABLE lets hpm_ota_get_flash_header_info() read the APP header
# straight from XIP (no flash read-back) while the bootuser is executing.
sdk_compile_definitions(-DBOOTUSER_ENABLE=1)

# mbedtls software crypto for image hash verification (SHA1/SHA256)
sdk_compile_definitions(-DMBEDTLS_CONFIG_FILE="hpm_sdk_mbedtls_config.h")
sdk_inc(${HPM_SDK_BASE}/middleware/mbedtls/include)
sdk_inc(${HPM_SDK_BASE}/samples/mbedtls/inc)

# ---- OTA / bank-selection sources reused from this project's core0 ----
# Shared SSC axis-count declarations use motor_control_config.h.
# Only compile-time configuration is shared; bootuser has no motor runtime.
sdk_inc(../common/config)
sdk_inc(../core0/ota)
sdk_inc(../core0/ecat)
sdk_inc(../core0/ecat/SSC/Src)
sdk_inc(inc)

sdk_app_src(../core0/ota/hpm_appheader.c)
sdk_app_src(../core0/ota/hpm_ota.c)
sdk_app_src(../core0/ota/hpm_platform.c)
sdk_app_src(../core0/ota/hpm_hashs.c)

# EtherCAT FoE bootstrap service.  Keep these sources aligned with the
# application-side SSC port, but use bootuser/src/ecat_foe_boot.c so this
# image remains independent of motor control and core1.
sdk_src(../core0/ecat/SSC/Src/bootmode.c)
sdk_src(../core0/ecat/SSC/Src/coeappl.c)
sdk_src(../core0/ecat/SSC/Src/ecatappl.c)
sdk_src(../core0/ecat/SSC/Src/ecatcoe.c)
sdk_src(../core0/ecat/SSC/Src/ecatfoe.c)
sdk_src(../core0/ecat/SSC/Src/ecatslv.c)
sdk_src(../core0/ecat/SSC/Src/mailbox.c)
sdk_src(../core0/ecat/SSC/Src/objdef.c)
sdk_src(../core0/ecat/SSC/Src/sdoserv.c)
sdk_src(../core0/ecat/SSC/Src/foeappl.c)
sdk_src(../core0/ecat/SSC/Src/cia402appl.c)
sdk_inc(${HPM_SDK_BASE}/samples/ethercat/port)
sdk_src(${HPM_SDK_BASE}/samples/ethercat/port/hpm_ecat_hw.c)
sdk_src(${HPM_SDK_BASE}/samples/ethercat/port/hpm_ecat_phy.c)
sdk_src(${HPM_SDK_BASE}/samples/ethercat/port/hpm_ecat_e2p_emulation.c)
sdk_src(${HPM_SDK_BASE}/samples/ethercat/port/hpm_ecat_foe.c)
sdk_src(../core0/ecat/ssc_application.c)
sdk_src(../core0/ecat/ecat_foe_support.c)
sdk_app_src(src/ecat_foe_boot.c)
sdk_app_src(src/boot_user.c)

generate_ide_projects()

