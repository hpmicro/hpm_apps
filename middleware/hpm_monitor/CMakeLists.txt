## Script for hpmicro ##
sdk_inc(core)
sdk_src(core/monitor_profile.c)
sdk_src(core/monitor_auth.c)
sdk_src(core/monitor_task.c)
sdk_src(core/monitor_report.c)
sdk_src(core/monitor_mem.c)
sdk_src(core/monitor_list.c)

# Device authentication (HMAC-SHA256 challenge/response).
# The implementation and the auth key live in the prebuilt libraries.
# Only the public header stays in this repository. Do not put its source back here.
#
# One variant per RISC-V ABI:
#   libhpm_auth_ilp32.a   -> soft-float
#   libhpm_auth_ilp32f.a  -> single-float (HPM5100/HPM6200 and similar)
#   libhpm_auth_ilp32d.a  -> double-float (HPM6800 and similar)
set(HPM_AUTH_ABI "${RV_ABI}")
if(NOT HPM_AUTH_ABI)
    set(HPM_AUTH_ABI "ilp32")
endif()
set(HPM_AUTH_LIB "${CMAKE_CURRENT_LIST_DIR}/port/hpm/auth/libhpm_auth_${HPM_AUTH_ABI}.a")
if(NOT EXISTS "${HPM_AUTH_LIB}")
    message(FATAL_ERROR
        "hpm_monitor: no prebuilt auth library for RV_ABI=${HPM_AUTH_ABI}.\n"
        "Supported variants: ilp32, ilp32f, ilp32d.\n"
        "Expected: ${HPM_AUTH_LIB}")
endif()
sdk_inc(port/hpm/auth)
sdk_ld_options("${HPM_AUTH_LIB}")

sdk_inc(components/monitor_bode)
sdk_src(components/monitor_bode/monitor_bode.c)

sdk_inc(components/monitor_pulse)
sdk_src(components/monitor_pulse/monitor_pulse.c)

# LOBS (HPM5E00 / HPM6E00 / HPM6P00)
if(EXISTS "${HPM_SDK_BASE}/soc/${HPM_SOC_SERIES}/ip/hpm_lobs_regs.h")
    sdk_inc(components/monitor_lobs)
    sdk_src(components/monitor_lobs/monitor_lobs.c)
endif()

sdk_inc(port/hpm)
sdk_src(port/hpm/monitor_ticktime.c)
sdk_src(port/hpm/monitor_timer.c)

if("${CONFIG_MONITOR_INTERFACE}" STREQUAL "uart")
    sdk_inc(port/hpm/barebone_uart)
    sdk_src(port/hpm/barebone_uart/monitor.c)
elseif("${CONFIG_MONITOR_INTERFACE}" STREQUAL "usb")
    sdk_inc(port/hpm/barebone_usb)
    sdk_src(port/hpm/barebone_usb/monitor.c)
elseif("${CONFIG_MONITOR_INTERFACE}" STREQUAL "enet")
    # The enet port uses the SDK-owned bring-up model: struct netif gnetif,
    # desc/mac and enet_init() are provided by samples/lwip/common/single/common.c.
    # SDK 1.10.x keeps them inside each lwIP sample instead, so require >= 1.11.0
    # and fail early with a clear message instead of "undeclared gnetif".
    set(MONITOR_LWIP_COMMON_C "${HPM_SDK_BASE}/samples/lwip/common/single/common.c")
    if(EXISTS "${MONITOR_LWIP_COMMON_C}")
        file(READ "${MONITOR_LWIP_COMMON_C}" MONITOR_LWIP_COMMON_SRC)
        if(NOT MONITOR_LWIP_COMMON_SRC MATCHES "enet_init")
            message(FATAL_ERROR
                "hpm_monitor: the enet channel requires SDK >= 1.11.0.\n"
                "  ${MONITOR_LWIP_COMMON_C} does not provide enet_init()/gnetif "
                "(SDK 1.10.x keeps them inside each lwIP sample).\n"
                "  Use CONFIG_MONITOR_INTERFACE \"uart\"/\"usb\" on this SDK, "
                "or upgrade the SDK.")
        endif()
    endif()

    # lwIP + monitor transport defines
    sdk_compile_definitions(-D__DISABLE_AUTO_NEGO=0)
    sdk_compile_definitions(-D__ENABLE_ENET_RECEIVE_INTERRUPT=0)
    sdk_compile_definitions(-DLWIP_DHCP=0)
    sdk_compile_definitions(-DLWIP_SUPPORT_CUSTOM_PBUF=1)

    # monitor ENET transport (thin TCP layer)
    sdk_inc(port/hpm/barebone_enet)
    sdk_src(port/hpm/barebone_enet/monitor.c)

    # SDK lwIP port layer (baremetal / single)
    # The SDK moved this port between releases:
    #   <= 1.12.x : samples/lwip/ports/baremetal/single
    #   >= 1.13.0 : samples/lwip/ports/baremetal  (the "single" level was flattened)
    # Detect it so the app builds against either SDK layout.
    if(EXISTS "${HPM_SDK_BASE}/samples/lwip/ports/baremetal/single")
        set(HPM_LWIP_BAREMETAL_PORT "${HPM_SDK_BASE}/samples/lwip/ports/baremetal/single")
    else()
        set(HPM_LWIP_BAREMETAL_PORT "${HPM_SDK_BASE}/samples/lwip/ports/baremetal")
    endif()

    sdk_inc(${HPM_LWIP_BAREMETAL_PORT})
    sdk_inc(${HPM_LWIP_BAREMETAL_PORT}/arch)
    sdk_src(${HPM_LWIP_BAREMETAL_PORT}/arch/sys_arch.c)
    sdk_src(${HPM_LWIP_BAREMETAL_PORT}/ethernetif.c)

    # SDK lwIP common layer (baremetal / single)
    # 1.10.x keeps the adaptive PHY glue inside common.c and has no
    # enet_phy_adaptive_lwip.c; newer SDKs split it out. Add it only if present.
    sdk_inc(${HPM_SDK_BASE}/samples/lwip/common)
    sdk_inc(${HPM_SDK_BASE}/samples/lwip/common/single)
    sdk_src(${HPM_SDK_BASE}/samples/lwip/common/single/common.c)
    sdk_src(${HPM_SDK_BASE}/samples/lwip/common/single/netconf.c)
    if(EXISTS "${HPM_SDK_BASE}/samples/lwip/common/enet_phy_adaptive_lwip.c")
        sdk_src(${HPM_SDK_BASE}/samples/lwip/common/enet_phy_adaptive_lwip.c)
    endif()
else()
    message(FATAL_ERROR "monitor currently not ported ${CONFIG_MONITOR_INTERFACE} with barebone")
endif()
