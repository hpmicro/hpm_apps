# Copyright (c) 2025 HPMicro
# SPDX-License-Identifier: BSD-3-Clause
cmake_minimum_required(VERSION 3.13)
set(RV_ABI "ilp32f")
set(RV_ARCH "rv32imafc")

find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

sdk_ld_options("-lm")

project(one_control_four_escm)

set(VERSION_MAJOR 1)
set(VERSION_MINOR 0)
set(VERSION_PATCH 0)

configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/version.h.in
    ${CMAKE_CURRENT_SOURCE_DIR}/inc/version.h
    @ONLY
)

sdk_inc(inc)
sdk_app_src(src/over_zero.c)
sdk_app_src(src/esc_adc.c)
sdk_app_src(src/esc_pwm.c)
sdk_app_src(src/esc_dshot.c)
sdk_app_src(src/esc_speed.c)
sdk_app_src(src/main.c)

add_subdirectory(../../../ hpm_apps/build_tmp)

generate_ide_projects()
