# Copyright (c) 2021-2024 HPMicro
# SPDX-License-Identifier: BSD-3-Clause
sdk_inc(inc)
sdk_inc(core)
sdk_inc(core/bsdiff)
sdk_inc(core/lzma)

sdk_src(core/hpm_ota.c)
sdk_src(core/hpm_appheader.c)

sdk_inc(port)
sdk_src(port/hpm_flash.c)
sdk_src(port/hpm_hashs.c)
sdk_src(port/hpm_timer.c)
add_subdirectory(port)

if(DEFINED CONFIG_USE_RAM_TYPE)
if (${CONFIG_USE_RAM_TYPE})
    sdk_compile_definitions("-DCONFIG_USE_RAM_TYPE=1")
endif()
endif()

if(DEFINED CONFIG_USE_FLASH_1M)
    if (${CONFIG_USE_FLASH_1M})
        sdk_compile_definitions("-DCONFIG_USE_FLASH_1M=1")
    endif()
endif()

if(DEFINED CONFIG_DIFF_IMAGE_ENABLE)
    if (${CONFIG_DIFF_IMAGE_ENABLE})
        sdk_compile_definitions("-DCONFIG_DIFF_IMAGE_ENABLE=1")
        sdk_inc(core/bsdiff)
        sdk_inc(core/lzma)
        sdk_src(core/bsdiff/bspatch.c)
        sdk_src(core/bsdiff/vFile.c)
        sdk_src(core/lzma/7zFile.c)
        sdk_src(core/lzma/LzFind.c)
        sdk_src(core/lzma/lzma_decompress.c)
        sdk_src(core/lzma/LzmaDec.c)
        sdk_src(core/lzma/LzmaEnc.c)
        sdk_src(core/hpm_diffmgr.c)
        sdk_src(core/hpm_lzma.c)
    endif()
endif()

if(DEFINED CONFIG_CAN_UDS_CHANNEL)
    if (${CONFIG_CAN_UDS_CHANNEL})
        sdk_src(core/hpm_uds.c)
    endif()
endif()

# EXiP counter word order:
# hpm_sdk v1.12.0 (commit 32885577e) aligned the counter endianness among all
# SoCs inside rom_xpi_nor_exip_region_config().  Older SDK releases expect the
# application to swap the two 32-bit counter words on these SoCs only.
if(DEFINED SDK_VERSION_MAJOR AND DEFINED SDK_VERSION_MINOR AND DEFINED HPM_SOC)
    if((SDK_VERSION_MAJOR EQUAL 1) AND (SDK_VERSION_MINOR LESS 12))
        if((HPM_SOC STREQUAL "HPM5E31") OR
           (HPM_SOC STREQUAL "HPM6E80") OR (HPM_SOC STREQUAL "HPM6P81"))
            sdk_compile_definitions("-DHPM_OTA_EXIP_CTR_SWAP=1")
        endif()
    endif()
endif()

# HPM5100 series ROM API rom_xpi_nor_exip_region_config() programs the EXiP
# AES key words into incorrect registers.  Up to hpm_sdk v1.13.x, route the
# middleware through the exip_api_if->configure_region() entry on these SoCs;
# other SoCs keep the default ROM API interface.
if(DEFINED SDK_VERSION_MAJOR AND DEFINED SDK_VERSION_MINOR AND DEFINED HPM_SOC)
    if((SDK_VERSION_MAJOR EQUAL 1) AND (SDK_VERSION_MINOR LESS_EQUAL 13))
        if(HPM_SOC STREQUAL "HPM5151")
            sdk_compile_definitions("-DHPM_OTA_EXIP_REGION_CONFIG_WA=1")
        endif()
    endif()
endif()
