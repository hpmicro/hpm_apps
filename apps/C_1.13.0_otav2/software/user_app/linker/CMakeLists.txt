# Copyright (c) 2021-2026 HPMicro
# SPDX-License-Identifier: BSD-3-Clause

if("${HPM_BUILD_TYPE}" STREQUAL "flash_xip")
    set(CONFIG_USER_FLASH_XIP 1)
endif()

if("${HPM_BUILD_TYPE}" STREQUAL "flash_sdram_xip")
    set(CONFIG_USER_FLASH_SDRAM_XIP 1)
endif()

if("${HPM_BUILD_TYPE}" STREQUAL "flash_xip_hybrid")
    set(CONFIG_USER_FLASH_HYBRID_XIP 1)
endif()

if("${HPM_BUILD_TYPE}" STREQUAL "ram")
    set(CONFIG_USE_RAM_TYPE 1 PARENT_SCOPE)
endif()

# ---------------------------------------------------------------------------
# SDK version based linker selection
#
# Linker files are organized per SDK minor version:
#   linker/v<major>.<minor>.x/<SoC>/<toolchain>/<linker file>
# (for example v1.10.x, v1.11.x, v1.12.x, v1.13.x).
# There is no fallback directory: the directory for the SDK in use must exist.
# ---------------------------------------------------------------------------
set(HPM_APP_SDK_VERSION "")
if(DEFINED SDK_VERSION_MAJOR AND DEFINED SDK_VERSION_MINOR)
    set(HPM_APP_SDK_VERSION "${SDK_VERSION_MAJOR}.${SDK_VERSION_MINOR}")
else()
    set(_hpm_app_sdk_base "$ENV{HPM_SDK_BASE}")
    if(NOT _hpm_app_sdk_base)
        set(_hpm_app_sdk_base "${HPM_SDK_BASE}")
    endif()
    if(NOT _hpm_app_sdk_base OR NOT EXISTS "${_hpm_app_sdk_base}/VERSION")
        # Fallback for a relative HPM_SDK_BASE: sdk_env layout
        # <sdk_env>/hpm_apps/apps/C_1.13.0_otav2/software/user_app/linker
        set(_hpm_app_sdk_base "${CMAKE_CURRENT_LIST_DIR}/../../../../../../hpm_sdk")
    endif()
    if(_hpm_app_sdk_base AND EXISTS "${_hpm_app_sdk_base}/VERSION")
        file(STRINGS "${_hpm_app_sdk_base}/VERSION" _hpm_app_ver_lines)
        foreach(_hpm_app_ver_line ${_hpm_app_ver_lines})
            if(_hpm_app_ver_line MATCHES "^VERSION_MAJOR[ \t]*=[ \t]*([0-9]+)")
                set(_hpm_app_sdk_major "${CMAKE_MATCH_1}")
            elseif(_hpm_app_ver_line MATCHES "^VERSION_MINOR[ \t]*=[ \t]*([0-9]+)")
                set(_hpm_app_sdk_minor "${CMAKE_MATCH_1}")
            endif()
        endforeach()
        if(DEFINED _hpm_app_sdk_major AND DEFINED _hpm_app_sdk_minor)
            set(HPM_APP_SDK_VERSION "${_hpm_app_sdk_major}.${_hpm_app_sdk_minor}")
        endif()
    endif()
endif()

if(NOT HPM_APP_SDK_VERSION)
    message(FATAL_ERROR
        "hpm_ota: unable to determine the hpm_sdk version. "
        "Please make sure HPM_SDK_BASE points to the hpm_sdk root.")
endif()

set(HPM_APP_LINKER_ROOT "${CMAKE_CURRENT_LIST_DIR}/v${HPM_APP_SDK_VERSION}.x")
if(NOT IS_DIRECTORY "${HPM_APP_LINKER_ROOT}")
    message(FATAL_ERROR
        "hpm_ota: no linker directory for hpm_sdk v${HPM_APP_SDK_VERSION}.x. "
        "Expected: ${HPM_APP_LINKER_ROOT}. "
        "Supported versions: v1.10.x, v1.11.x, v1.12.x, v1.13.x.")
endif()

function(hpm_app_pick_linker soc toolchain filename out_var)
    set(_file "${HPM_APP_LINKER_ROOT}/${soc}/${toolchain}/${filename}")
    if(NOT EXISTS "${_file}")
        message(FATAL_ERROR
            "hpm_ota: linker file not found: ${_file} "
            "(hpm_sdk v${HPM_APP_SDK_VERSION}.x, ${soc}/${toolchain}).")
    endif()
    set(${out_var} "${_file}" PARENT_SCOPE)
endfunction()

macro(hpm_app_set_linkers soc linker_name)
    hpm_app_pick_linker(${soc} gcc ${linker_name}.ld _hpm_app_gcc_linker)
    set(CUSTOM_GCC_LINKER_FILE "${_hpm_app_gcc_linker}" PARENT_SCOPE)
    if(NOT DEFINED SES_TOOLCHAIN_VARIANT)
        hpm_app_pick_linker(${soc} segger ${linker_name}.icf _hpm_app_ses_linker)
        hpm_app_pick_linker(${soc} iar ${linker_name}.icf _hpm_app_iar_linker)
        set(CUSTOM_SES_LINKER_FILE "${_hpm_app_ses_linker}" PARENT_SCOPE)
        set(CUSTOM_IAR_LINKER_FILE "${_hpm_app_iar_linker}" PARENT_SCOPE)
    endif()
endmacro()

string(FIND ${BOARD} "67" found)
if(${found} GREATER_EQUAL 0)

    if(DEFINED CONFIG_USER_FLASH_XIP)
        hpm_app_set_linkers(HPM6750 user_app_flash_xip)
    endif()

    if(DEFINED CONFIG_USER_FLASH_SDRAM_XIP)
        hpm_app_set_linkers(HPM6750 user_app_flash_sdram_xip)
    endif()

endif()

string(FIND ${BOARD} "63" found)
if(${found} GREATER_EQUAL 0)

    if(DEFINED CONFIG_USER_FLASH_XIP)
        hpm_app_set_linkers(HPM6360 user_app_flash_xip)
    endif()

    if(DEFINED CONFIG_USER_FLASH_SDRAM_XIP)
        hpm_app_set_linkers(HPM6360 user_app_flash_sdram_xip)
    endif()
endif()

string(FIND ${BOARD} "62" found)
if(${found} GREATER_EQUAL 0)

    if(DEFINED CONFIG_USER_FLASH_XIP)
        hpm_app_set_linkers(HPM6280 user_app_flash_xip)
    endif()

endif()

string(FIND ${BOARD} "53" found)
if(${found} GREATER_EQUAL 0)

    set(CONFIG_USE_FLASH_1M 1 PARENT_SCOPE)

    if(DEFINED CONFIG_USER_FLASH_XIP)
        hpm_app_set_linkers(HPM5361 user_app_flash_xip)
    endif()
endif()

string(FIND ${BOARD} "68" found)
if(${found} GREATER_EQUAL 0)

    if(DEFINED CONFIG_USER_FLASH_XIP)
        hpm_app_set_linkers(HPM6880 user_app_flash_xip)
    endif()

    if(DEFINED CONFIG_USER_FLASH_SDRAM_XIP)
        hpm_app_set_linkers(HPM6880 user_app_flash_sdram_xip)
    endif()
endif()

string(FIND ${BOARD} "6e" found)
if(${found} GREATER_EQUAL 0)

    if(DEFINED CONFIG_USER_FLASH_XIP)
        hpm_app_set_linkers(HPM6E80 user_app_flash_xip)
    endif()

    if(DEFINED CONFIG_USER_FLASH_SDRAM_XIP)
        hpm_app_set_linkers(HPM6E80 user_app_flash_sdram_xip)
    endif()
endif()

string(FIND ${BOARD} "5e" found)
if(${found} GREATER_EQUAL 0)

    set(CONFIG_USE_FLASH_1M 1 PARENT_SCOPE)
    set(CONFIG_MBEDTLS 1 PARENT_SCOPE)

    if(DEFINED CONFIG_USER_FLASH_XIP)
        hpm_app_set_linkers(HPM5E31 user_app_flash_xip)
    endif()

    if(DEFINED CONFIG_USER_FLASH_HYBRID_XIP)
        hpm_app_set_linkers(HPM5E31 user_app_flash_xip_hybrid)
    endif()
endif()

string(FIND ${BOARD} "6p" found)
if(${found} GREATER_EQUAL 0)

    if(DEFINED CONFIG_USER_FLASH_XIP)
        hpm_app_set_linkers(HPM6P81 user_app_flash_xip)
    endif()

    if(DEFINED CONFIG_USER_FLASH_SDRAM_XIP)
        hpm_app_set_linkers(HPM6P81 user_app_flash_sdram_xip)
    endif()
endif()

# HPM5100 series (HPM5151), 1M on-chip flash, flash_xip only
string(FIND ${BOARD} "51" found)
if(${found} GREATER_EQUAL 0)

    set(CONFIG_USE_FLASH_1M 1 PARENT_SCOPE)
    set(CONFIG_MBEDTLS 1 PARENT_SCOPE)

    if(DEFINED CONFIG_USER_FLASH_XIP)
        hpm_app_set_linkers(HPM5151 user_app_flash_xip)
    endif()
endif()
