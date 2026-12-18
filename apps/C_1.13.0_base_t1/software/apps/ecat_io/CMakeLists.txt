# Copyright (c) 2024 HPMicro
# SPDX-License-Identifier: BSD-3-Clause

cmake_minimum_required(VERSION 3.13)

set(CONFIG_EEPROM_EMULATION 1) # using eeprom emulation compenent

find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

project(ecat_io)

sdk_inc(SSC/Src)
sdk_src(SSC/Src/coeappl.c)
sdk_src(SSC/Src/ecatappl.c)
sdk_src(SSC/Src/ecatcoe.c)
sdk_src(SSC/Src/ecatslv.c)
sdk_src(SSC/Src/mailbox.c)
sdk_src(SSC/Src/objdef.c)
sdk_src(SSC/Src/sdoserv.c)

sdk_inc(../../drivers/src/ecat_port)
sdk_src(../../drivers/src/ecat_port/hpm_ecat_hw.c)
sdk_src(../../drivers/src/ecat_port/hpm_ecat_phy.c)

sdk_inc(../../drivers/src/jl3105ar)
sdk_src(../../drivers/src/jl3105ar/jl3105ar.c)

sdk_inc(../../drivers/src/yt8010a)
sdk_src(../../drivers/src/yt8010a/yt8010a.c)

sdk_inc(./)
sdk_inc(../../drivers/inc)
# sdk_inc(../../drivers/inc/tsn)
sdk_app_src(../../drivers/src/log_drv.c)

if(CONFIG_EEPROM_EMULATION)
sdk_inc($ENV{HPM_SDK_BASE}/samples/ethercat/port)
sdk_src($ENV{HPM_SDK_BASE}/samples/ethercat/port/hpm_ecat_e2p_emulation.c)
endif()

sdk_src(application/digital_io.c)

sdk_inc(.)
sdk_app_src(main.c)
generate_ide_projects()

# Inject custom SES configurations from CSV (runs after IDE project generation)
set(SES_EMPROJECT "${CMAKE_CURRENT_BINARY_DIR}/segger_embedded_studio/${CMAKE_PROJECT_NAME}.emProject")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ses_configs.csv")
  execute_process(
    COMMAND "${PYTHON_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/ses_add_config.py"
            "${SES_EMPROJECT}" "${CMAKE_CURRENT_SOURCE_DIR}/ses_configs.csv"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  )
endif()
