# Copyright (c) 2021 HPMicro
# SPDX-License-Identifier: BSD-3-Clause

cmake_minimum_required(VERSION 3.13)

message(STATUS "SDK_VERSION_STRING: ${SDK_VERSION_STRING}")
message(STATUS "APP_VERSION_STRING: ${APP_VERSION_STRING}")
#if(APP_VERSION_STRING AND NOT (SDK_VERSION_STRING STREQUAL APP_VERSION_STRING))
    #message(FATAL_ERROR "SDK version mismatch, current case adapted SDK version: ${APP_VERSION_STRING}")
#endif()


set(APP_VERSION_STRING "\"1.10.0\"")

set(CONFIG_CHERRYUSB 1)
set(CONFIG_CHERRYUSB_DEVICE 1)
set(CONFIG_USB_DEVICE 1)
set(CONFIG_USB_DEVICE_HID 1)

# All USB and acquisition buffers are statically allocated.
set(HEAP_SIZE 4096)

find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

project(hpm_adc_evm)

sdk_app_src(src/adc16_evm.c)
sdk_app_src(src/adc_board_descriptor.c)
sdk_app_src(src/adc_control.c)
sdk_app_src(src/adc_capture.c)
sdk_app_src(src/adc_bulk_stream.c)
sdk_app_src(src/adc_hid_device.c)
sdk_app_src(src/usb_descriptors.c)
sdk_inc(src)
sdk_inc(${HPM_SDK_BASE}/samples/cherryusb/config)

add_subdirectory(../../../../../ hpm_apps/build_tmp)

sdk_compile_options("-O3")
sdk_compile_options("-flto")
sdk_ld_options("-O3")

generate_ses_project()
