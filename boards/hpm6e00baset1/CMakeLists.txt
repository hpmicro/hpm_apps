# Copyright 2023-2024 hpmicro
# SPDX-License-Identifier: BSD-3-Clause

sdk_compile_definitions_ifdef(BUILD_FOR_SECONDARY_CORE BOARD_RUNNING_CORE=HPM_CORE1)

sdk_inc(.)
sdk_src(pinmux.c)
sdk_src(board.c)
#sdk_src(base_t1_key_drv.c)
#sdk_src(base_t1_led_drv.c)

if(APP_USE_ENET_PORT_COUNT EQUAL 1)
    set(ENV{CONFIG_ENET_PHY_YT8531C} 1)
    sdk_compile_definitions(-DRGMII=1)
endif()

set (CONFIG_EEPROM_EMULATION 0)
set (ESC_EEPROM_EMULATION 0)

sdk_ses_opt_debug_connection(J-Link)
