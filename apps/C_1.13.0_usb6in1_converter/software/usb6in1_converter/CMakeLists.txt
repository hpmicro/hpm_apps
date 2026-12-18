cmake_minimum_required(VERSION 3.13)

set(APP_VERSION_STRING "\"1.13.0\"")

set(CONFIG_CHERRYUSB 1)
set(CONFIG_USB_DEVICE 1)
set(CONFIG_CHERRYUSB_DEVICE 1)
set(CONFIG_USB_DEVICE_CDC_ACM 1)
set(CONFIG_FREERTOS 1)
set(CONFIG_HPM_SPI 1)
set(CONFIG_HPM_I2C 1)
set(CONFIG_DMA_MGR 1)

find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

if(APP_VERSION_STRING AND NOT (SDK_VERSION_STRING STREQUAL APP_VERSION_STRING))
    message(FATAL_ERROR "SDK version mismatch, current case adapted SDK version: ${APP_VERSION_STRING}")
endif()

project(usb6in1_converter)

sdk_compile_definitions(-DUSE_NONVECTOR_MODE=1)
sdk_compile_definitions(-DDISABLE_IRQ_PREEMPTIVE=1)

sdk_inc(config)
sdk_app_src(src/main.c)
sdk_app_src(src/usb_desc.c)
sdk_app_src(src/usb_ep.c)
sdk_app_src(src/cdc_acm.c)
sdk_app_src(src/uart_dma.c)
sdk_app_src(src/tun_spi.c)
sdk_app_src(src/tun_pwm.c)
sdk_app_src(src/tun_can.c)
sdk_app_src(src/tun_i2c.c)
sdk_app_src(src/tun_gpio.c)

generate_ide_projects()
