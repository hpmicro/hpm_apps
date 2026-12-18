cmake_minimum_required(VERSION 3.13)

set(APP_VERSION_STRING "\"1.13.0\"")

find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

# SDK 版本校验（与 hpm_apps/CMakeLists.txt 根框架的判断条件一致）：
# APP_VERSION_STRING 由本文件顶部声明，必须与 SDK 提供的 SDK_VERSION_STRING 完全相同。
if(APP_VERSION_STRING AND NOT (SDK_VERSION_STRING STREQUAL APP_VERSION_STRING))
    message(FATAL_ERROR "SDK version mismatch, current case adapted SDK version: ${APP_VERSION_STRING}")
endif()

project(usb6in1_slave)

sdk_app_src(src/main.c src/can_slave.c src/spi_slave.c src/i2c_slave.c src/slave_cmd.c)
generate_ide_projects()
