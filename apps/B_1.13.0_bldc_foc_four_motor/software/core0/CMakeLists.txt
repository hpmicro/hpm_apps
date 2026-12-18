# Copyright (c) 2022 HPMicro
# SPDX-License-Identifier: BSD-3-Clause

cmake_minimum_required(VERSION 3.13)

set(APP_VERSION_STRING "\"1.13.0\"")

set(CONFIG_IPC_EVENT_MGR 1)
set(CONFIG_IPC_EVENT_MGR_MBX 1)

set(CONFIG_ECAT_FOE_CHANNEL 1)
set(CONFIG_EEPROM_EMULATION 1)
set(CONFIG_CIA402_USING_ACTUAL_MOTOR 1)
set(CONFIG_MBEDTLS 1)
set(CONFIG_MBEDTLS_USE_HPM_SDP 1)

# HPM Monitor is built into Core0. Select "usb" or "uart" when generating
# the SES project. USB is the default and uses USB0 DP/DN as a CDC device.
set(CONFIG_A_HPMMONITOR 1)
set(CONFIG_MONITOR_INTERFACE "usb" CACHE STRING "HPM Monitor transport: usb or uart")
set_property(CACHE CONFIG_MONITOR_INTERFACE PROPERTY STRINGS usb uart)
if("${CONFIG_MONITOR_INTERFACE}" STREQUAL "usb")
    set(CONFIG_CHERRYUSB 1)
    set(CONFIG_USB_DEVICE 1)
    set(CONFIG_USB_DEVICE_CDC 1)
    set(CONFIG_USB_DEVICE_CDC_ACM 1)
elseif("${CONFIG_MONITOR_INTERFACE}" STREQUAL "uart")
else()
    message(FATAL_ERROR "CONFIG_MONITOR_INTERFACE must be usb or uart")
endif()

set(DISABLE_LINKED_PROJECT_BUILD TRUE)
# The user application executes from APP1 (0x43000); bootuser remains at
# 0x3000 and selects a verified APP1/APP2 image after reset.
set(CUSTOM_GCC_LINKER_FILE ${CMAKE_CURRENT_SOURCE_DIR}/linker/HPM6E80/gcc/user_app_flash_xip.ld)
set(CUSTOM_SES_LINKER_FILE ${CMAKE_CURRENT_SOURCE_DIR}/linker/HPM6E80/segger/user_app_flash_xip.icf)
find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

# Use the shared HPM Apps Monitor middleware; USB CDC is provided by the SDK.
add_subdirectory(../../../../middleware/hpm_monitor hpm_monitor_build_tmp)

project(bldc_foc_core0)
sdk_compile_definitions(-DBLDC_FOC_FOUR_APP=1)
if(DEFINED MOTOR_AXIS_COUNT)
    sdk_compile_definitions(-DMOTOR_AXIS_COUNT=${MOTOR_AXIS_COUNT})
endif()

# Defaults live in the shared source headers, not in generated project flags.
if(DEFINED BLDC_FOC_MOTOR_PROFILE)
    sdk_compile_definitions(-DBLDC_FOC_MOTOR_PROFILE=${BLDC_FOC_MOTOR_PROFILE})
endif()
if(DEFINED BLDC_FOC_MOTOR_PROFILE_SOURCE_OVERRIDE)
    sdk_compile_definitions(-DBLDC_FOC_MOTOR_PROFILE_SOURCE_OVERRIDE=${BLDC_FOC_MOTOR_PROFILE_SOURCE_OVERRIDE})
endif()
if(DEFINED MOTOR_PWM_FAULT_LINK_ALL_ENABLE)
    sdk_compile_definitions(-DMOTOR_PWM_FAULT_LINK_ALL_ENABLE=${MOTOR_PWM_FAULT_LINK_ALL_ENABLE})
endif()
if(DEFINED MOTOR_CURRENT_ADC_BOARD_VARIANT)
    if(NOT DEFINED MOTOR_CURRENT_FEEDBACK_SELECTED)
        message(FATAL_ERROR "Use MOTOR_CURRENT_FEEDBACK_SELECTED instead of MOTOR_CURRENT_ADC_BOARD_VARIANT")
    endif()
    # The release script explicitly supplies the new selector. Discard only
    # the obsolete cache entry so existing build directories can regenerate.
    unset(MOTOR_CURRENT_ADC_BOARD_VARIANT CACHE)
    unset(MOTOR_CURRENT_ADC_BOARD_VARIANT)
endif()
if(DEFINED MOTOR_CURRENT_FEEDBACK_SELECTED)
    sdk_compile_definitions(-DMOTOR_CURRENT_FEEDBACK_SELECTED=${MOTOR_CURRENT_FEEDBACK_SELECTED})
endif()
if(DEFINED MOTOR_SDM_CONTROL_IRQ_ENABLE)
    sdk_compile_definitions(-DMOTOR_SDM_CONTROL_IRQ_ENABLE=${MOTOR_SDM_CONTROL_IRQ_ENABLE})
endif()
if(DEFINED BLDC_FOC_CORE0_NDEBUG_CONSOLE)
    sdk_compile_definitions(-DCONFIG_NDEBUG_CONSOLE=${BLDC_FOC_CORE0_NDEBUG_CONSOLE})
endif()
if(DEFINED FEATURE_OCP_PWM_FAULT)
    sdk_compile_definitions(-DFEATURE_OCP_PWM_FAULT=${FEATURE_OCP_PWM_FAULT})
endif()

sdk_compile_definitions(-DHPM_FEATURE_MBX_SIDE_A)
sdk_compile_definitions(-DCONFIG_ECAT_FOE_CHANNEL=1)
sdk_compile_definitions(-DCONFIG_CIA402_USING_ACTUAL_MOTOR=1)
sdk_compile_options(-fno-exceptions)
sdk_compile_definitions(-DMBEDTLS_CONFIG_FILE="hpm_sdk_mbedtls_config.h")
sdk_inc(${HPM_SDK_BASE}/middleware/mbedtls/include)
sdk_inc(${HPM_SDK_BASE}/samples/mbedtls/inc)

sdk_inc(app)
sdk_inc(generated)
sdk_inc(../common/config)
sdk_inc(../common/shared_mem)
sdk_inc(monitor)
sdk_inc(ota)
sdk_inc(protection)

if("${CONFIG_MONITOR_INTERFACE}" STREQUAL "usb")
    sdk_compile_definitions(-DCONFIG_USB_CHANNEL=1)
elseif("${CONFIG_MONITOR_INTERFACE}" STREQUAL "uart")
    sdk_compile_definitions(-DCONFIG_UART_CHANNEL=1)
    sdk_compile_definitions(-DCONFIG_USE_CONSOLE_UART=1)
endif()

sdk_app_src(app/main_core0.c)
sdk_app_src(app/multicore_common.c)
sdk_app_src(monitor/motor_monitor_proxy.c)
sdk_app_src(generated/sec_core_img.c)
sdk_app_src(protection/board_health_monitor.c)
sdk_app_src(protection/motor_drv_protection.c)
sdk_app_src(../common/shared_mem/motor_ipc_shm.c)

# OTA header, APP bank handling, hash verification and flash writer.
sdk_app_src(ota/hpm_appheader.c)
sdk_app_src(ota/hpm_ota.c)
sdk_app_src(ota/hpm_platform.c)
sdk_app_src(ota/hpm_hashs.c)

# EtherCAT ECAT channel
if(CONFIG_ECAT_FOE_CHANNEL)
    # ECAT SSC stack
    sdk_inc(ecat/SSC/Src)
    sdk_src(ecat/SSC/Src/bootmode.c)
    sdk_src(ecat/SSC/Src/coeappl.c)
    sdk_src(ecat/SSC/Src/ecatappl.c)
    sdk_src(ecat/SSC/Src/ecatcoe.c)
    sdk_src(ecat/SSC/Src/ecatfoe.c)
    sdk_src(ecat/SSC/Src/ecatslv.c)
    sdk_src(ecat/SSC/Src/mailbox.c)
    sdk_src(ecat/SSC/Src/objdef.c)
    sdk_src(ecat/SSC/Src/sdoserv.c)
    sdk_src(ecat/SSC/Src/foeappl.c)
    sdk_src(ecat/SSC/Src/cia402appl.c)

    # hpm ecat port
    sdk_inc(${HPM_SDK_BASE}/samples/ethercat/port)
    sdk_src(${HPM_SDK_BASE}/samples/ethercat/port/hpm_ecat_hw.c)
    sdk_src(${HPM_SDK_BASE}/samples/ethercat/port/hpm_ecat_phy.c)
    if(CONFIG_EEPROM_EMULATION)
        sdk_src(${HPM_SDK_BASE}/samples/ethercat/port/hpm_ecat_e2p_emulation.c)
    endif()
    sdk_src(${HPM_SDK_BASE}/samples/ethercat/port/hpm_ecat_foe.c)

    sdk_inc(ecat)
    sdk_src(ecat/ssc_application.c)
    sdk_src(ecat/diag_log.c)
    sdk_src(ecat/ecat_foe_support.c)
    sdk_src(ecat/ecat_foe.c)
    sdk_src(ecat/motor_shim.c)
endif()

sdk_ld_options("--std=c++11")
if(DEFINED MOTOR_STANDALONE_TEST_ENABLE)
    sdk_compile_definitions(-DMOTOR_STANDALONE_TEST_ENABLE=${MOTOR_STANDALONE_TEST_ENABLE})
endif()

if(DEFINED MOTOR_STANDALONE_TEST_MOTION_ENABLE)
    sdk_compile_definitions(-DMOTOR_STANDALONE_TEST_MOTION_ENABLE=${MOTOR_STANDALONE_TEST_MOTION_ENABLE})
endif()

generate_ide_projects()


