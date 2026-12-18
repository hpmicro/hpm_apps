# Copyright (c) 2022-2026 HPMicro
# SPDX-License-Identifier: BSD-3-Clause

cmake_minimum_required(VERSION 3.13)

set(APP_VERSION_STRING "\"1.13.0\"")

set(HPM_BUILD_TYPE "sec_core_img")
set(SEC_CORE_IMG_C_ARRAY_OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/../core0/generated/sec_core_img.c)
set(GEN_SEC_CORE_IMG_C_ARRAY 1)

set(CONFIG_IPC_EVENT_MGR 1)
set(CONFIG_IPC_EVENT_MGR_MBX 1)
set(CONFIG_MOTORCTRL_V2 1)
set(CONFIG_HPM_ADC 1)

set(RV_ABI "ilp32f")
set(RV_ARCH "rv32imafc")

find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

project(bldc_foc_core1)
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
if(DEFINED ENABLE_ISR_TIMING)
    sdk_compile_definitions(-DENABLE_ISR_TIMING=${ENABLE_ISR_TIMING})
endif()
if(DEFINED SH60_RS485_READ_HZ)
    sdk_compile_definitions(-DSH60_RS485_READ_HZ=${SH60_RS485_READ_HZ})
endif()
foreach(axis RANGE 0 3)
    if(DEFINED BLDC_FOC_RS485_M${axis}_SEI_CHANNEL)
        sdk_compile_definitions(-DBLDC_FOC_RS485_M${axis}_SEI_CHANNEL=${BLDC_FOC_RS485_M${axis}_SEI_CHANNEL})
    endif()
endforeach()

sdk_compile_definitions(-DCONFIG_MCL_HAS_EXTRA_CONFIG="mcl_app_config.h")
sdk_compile_definitions(-DHPM_FEATURE_MBX_SIDE_B)
sdk_compile_definitions(-DCORE1_BUILD=1)
sdk_compile_definitions(-DBOARD_RUNNING_CORE=HPM_CORE1)

sdk_compile_options(-Os)
sdk_ld_options("-lm")
sdk_compile_options(-fno-exceptions)

sdk_inc(app)
sdk_inc(../common/config)
sdk_inc(../common/shared_mem)
sdk_inc(motor)
sdk_inc(motor/control)
sdk_inc(motor/drivers)
sdk_inc(${HPM_SDK_BASE}/middleware/hpm_mcl_v2)
sdk_inc(${HPM_SDK_BASE}/middleware/hpm_mcl_v2/core/loop)
sdk_inc(${HPM_SDK_BASE}/middleware/hpm_mcl_v2/core/sensor)
sdk_inc(${HPM_SDK_BASE}/middleware/hpm_mcl_v2/core/control)
sdk_inc(${HPM_SDK_BASE}/middleware/hpm_mcl_v2/drivers)

sdk_app_src(motor/drivers/motor_drv_adc.c)
sdk_app_src(motor/drivers/motor_drv_encoder.c)
sdk_app_src(motor/drivers/motor_qei_drv.c)
# Both drivers are listed; source guards follow the shared profile selector.
# Switching the header must not require changing the generated source list.
sdk_app_src(motor/drivers/motor_sei_drv.c)
sdk_app_src(motor/drivers/motor_drv_timer.c)
sdk_app_src(motor/drivers/motor_drv_pwm.c)
sdk_app_src(motor/drivers/motor_drv_sdm.c)
sdk_app_src(motor/control/bldc_foc.c)
sdk_app_src(../common/shared_mem/motor_ipc_shm.c)

sdk_app_src(app/main_core1.c)
sdk_app_src(app/bldc_foc_core1.c)

# PWM FAULT ownership is Core0; no Core1 protection implementation is built.


sdk_ld_options("--std=c++11")
if(DEFINED MOTOR_STANDALONE_TEST_ENABLE)
    sdk_compile_definitions(-DMOTOR_STANDALONE_TEST_ENABLE=${MOTOR_STANDALONE_TEST_ENABLE})
endif()

if(DEFINED MOTOR_STANDALONE_TEST_MOTION_ENABLE)
    sdk_compile_definitions(-DMOTOR_STANDALONE_TEST_MOTION_ENABLE=${MOTOR_STANDALONE_TEST_MOTION_ENABLE})
endif()

generate_ide_projects()


