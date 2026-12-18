# hpm_monitor

[中文](./README_zh.md)

## Introduction

hpm_monitor is a highly efficient, user-friendly, and portable service designed for real-time viewing and configuration of global variables within devices, as well as high-speed reporting of global variables. It is commonly used as a monitoring data oscilloscope and is particularly well-suited for debugging motors, power supplies, and similar equipment.

The hpm_monitor service requires the HPMicro Monitor Studio tool on a PC host computer. For detailed instructions on using the HP MicroMonitor Studio tool, please refer to the tool's help documentation.

## Features

- **High Portability**: Requires only adaptation to relevant communication ports
- **Simple Invocation**: Only two interfaces needed (init and handle polling), with no modifications to original project logic
- **Lightweight Protocol**: Minimal communication protocol with easy scalability
- **Versatile Operations**: Supports active retrieval (GET) and configuration (SET) of global variables
- **High-Speed Reporting**: Multiple modes for rapid global variable updates
- **Diverse Sampling Modes**: Notify, Stream, and Buffer modes supported
- **Custom Reporting**: Supports manual data reporting via user-defined channels
- **Independent Memory Pool**: Completely isolated from user memory, ensuring no mutual interference
- **Separate Sampling and Transport**: Notify uses CPU polling or application-pushed samples; Stream/Buffer address sampling uses GPTMR + DMA. UART optionally uses DMA; USB uses CDC endpoint transfers


## Protocol Version

The current middleware implements **V3**, defined in `core/monitor_profile.h`:

```c
#define MONITOR_PROFILE_VERSION (3)
```

V3 changes the wire format incompatibly. Changing the version macro alone does not switch this implementation back to V2. Host encoding and decoding must match the firmware. See the [V3 protocol specification](hpm_monitor_profile_v3.md); the [V2 specification](hpm_monitor_profile_v2.md) is retained for migration reference.

### What changes in V3

| Area | V3 behavior |
| --- | --- |
| Framing | 22-byte fixed header; 24-byte minimum complete frame; legacy extension fields removed |
| Early length | A 16-bit `FRM_LEN` at offset 6 describes the entire frame, including header and trailer |
| Explicit addressing | An 8-byte descriptor uses `mode` to select memory-address or channel access |
| Operation without ELF | `CMD_CHANNEL_LIST` discovers names, IDs, types, counts and frequencies |
| Channel GET/SET | Registered variables are read/written automatically; per-channel handlers provide validation or side effects |
| Capabilities | GETINFO reports frame size, memory pool, wire count limit, registered channels and concurrent STREAM/BUFFER limit |
| Application integration | Basic initialization and polling remain `monitor_init()` and `monitor_handle()` |

### Frame and payload layout

Multibyte values use little-endian encoding in the current implementation. Do not reuse V2 offsets or serialize native pointer-containing structures.

| Field | Byte offset | Bytes | Meaning |
| --- | --- | --- | --- |
| `START` | 0 | 2 | `0x4850` |
| `MAGIC` | 2 | 2 | `0x4D44` |
| `VER` | 4 | 2 | `0x0003` |
| `FRM_LEN` | 6 | 2 | Complete frame size |
| `CRC32` | 8 | 4 | Covers offset 12 through END, inclusive |
| `INDEX` | 12 | 2 | Sequence number |
| `CMD` | 14 | 2 | Host requests set bit `0x8000` |
| `RESULT` | 16 | 2 | ACK responses set bit `0x8000` |
| `TIMING` | 18 | 4 | Report timestamp in microseconds |
| `PAYLOAD` | 22 | Variable | `FRM_LEN - 24` bytes |
| `END` | `FRM_LEN - 2` | 2 | `0xA55A` |

CRC uses polynomial `0xBEAF5AA5`, initial value `0xFFFFFFFF`, byte-wise XOR followed by right shifts, and no final XOR. Fill END before calculating CRC; validate received lengths before calculating it.

GET/SET and sampling payloads use a 10-byte header (`pkt_count / flag / dat_count / freq / rsvd`) and 8-byte descriptors (`type / mode / data_len / addr_or_ch`).

- `mode=0` (`DESC_MODE_ADDR`): access a 32-bit address, typically obtained from a matching ELF.
- `mode=1` (`DESC_MODE_CHANNEL`): access a 16-bit channel ID without ELF; registered variables use their bound addresses internally.
- `data_len` is the element size in bytes and must match `type`, not the entire sample block size.
- `flag=0` uses per-item layout: data follows each descriptor for SET requests and GET responses. `flag=1` uses sampling-block layout: descriptors precede the data blocks. See the specification for command-specific formats.

### Registering variables without ELF

Declare the actual C objects before registering them:

```c
#include <stdbool.h>
#include <stdint.h>
#include "monitor_profile.h"

volatile int32_t control_value = 0;
volatile bool control_enable = false;

MONITOR_DEFINE_GLOBAL_VAR(control_value, 8, int32_t, 1000, 0);
MONITOR_DEFINE_GLOBAL_VAR(control_enable, 9, bool, 1000, 0);
```

After connecting, query GETINFO and refresh channels with `CMD_CHANNEL_LIST` (base command `0x0003`, host request `0x8003`). Bind controls by discovered name/ID and confirm writes by reading them back. Do not overwrite control-only variables in the application loop.

The macro registers an existing variable; it does not declare it. Use `count=0` for a scalar. `frequency` is sampling/report metadata and does not start an application sampling task. GET/SET needs no manual reporting calls. For application-driven reports, call `monitor_channel_add_data()` or `monitor_channel_report_array()` at the application sampling cadence.

GET/SET dispatch order is: per-channel handler, registered variable, then global callback when earlier stages do not match. Automatic access validates type but does not validate business ranges or synchronize concurrent access. Use `monitor_channel_register_handler()` when those behaviors are needed. Keep IDs unique and avoid channels used by enabled components.

### Capacity and host migration

- Wire channel IDs range from 0 to 65535. Registry capacity is configured by `MONITOR_CHANNEL_MAXCOUNT`; the example uses 256 entries. This does not mean 256 simultaneous DMA sampling channels.
- The 28-byte GETINFO payload is `vid / pid / monitor_version / maxsize / memsize / maxcount / threshold / ch_count / rsvd`. `monitor_version` is the build timestamp `YYYYMMDDHHMMSS`, not the frame protocol version. `rsvd` currently reports the concurrent STREAM/BUFFER channel limit.
- `maxcount=0xFFFF` is the wire-field ceiling. Usable sample counts also depend on memory pool, types, channel count and frame capacity; plan captures from device-reported capabilities.
- CHANNEL_LIST currently returns one response. Names are limited to 63 transmitted bytes; an oversized list returns `RESULT_PROFILE_OVERFLOW`, with no automatic pagination. Registry capacity alone does not guarantee the list fits the configured frame size.
- Update offsets, CRC coverage, descriptors, GETINFO decoding and channel discovery together. A mismatch produces `RESULT_VER_ERR`; changing a V2 packet's version field to 3 is insufficient.
- The current host and firmware use V3 only, without V2/V3 auto-detection, switching or fallback. Upgrade V2 firmware before use and check host/firmware versions on a mismatch.
- Address mode still requires valid addresses and object lifetimes; reload the matching ELF after firmware updates. Channel mode tolerates address changes, but refresh discovery and bindings if IDs, names or types change.

V3 also defines `CMD_AUTH_CHALLENGE` / `CMD_AUTH_RESPONSE` (base commands `0x0004` / `0x0005`), with the integration entry in `core/monitor_auth.c`. Follow the host/authentication-library contract and keep keys out of application documentation. LOBS, pulse and Bode support are component features with separate application, hardware and host requirements, rather than properties of the base frame format.

### Sampling, transport and variable capacity

Notify reads address variables by CPU polling in the `monitor_handle()` call chain. Applications push channel samples through `monitor_channel_add_data()` or `monitor_channel_report_array()`. Notify does not use GPTMR + DMA to sample variables. The resulting frames still pass through the selected transport.

| Layer | Current implementation |
| --- | --- |
| Notify sampling | CPU address reads or application-pushed channel values |
| Stream/Buffer address sampling | GPTMR-triggered DMA |
| UART transport | DMA RX/TX when `MONITOR_UART_DMA_ENABLE` is enabled; foreground polling tracks RX progress. Otherwise ordinary UART I/O |
| USB transport | CDC endpoint reads/writes through `usbd_ep_start_read/write()`; `CONFIG_USB_POLLING_ENABLE` processes USB events in `monitor_handle()`. Controller transfers are separate from variable sampling |

`MONITOR_REPORT_MAXCOUNT` is the firmware descriptor-storage capacity for one active capture configuration, default 16 and configurable by the application. Address Notify and pushed channels share this capacity. It is not a V3 wire limit, a control/widget limit or the total number of GET/SET variables. Registry capacity uses `MONITOR_CHANNEL_MAXCOUNT` instead.

**Current implementation gap**: `monitor_channel_add()` and `monitor_notify_add()` reject excess entries, but `monitor_notify_set()` ignores their return values. Entries beyond capacity may be skipped while capture still starts. Adding more variables in the host UI does not prove that every variable was sampled; inspect returned descriptors, updates and firmware logs. GETINFO does not separately expose this Notify capacity. This documents the gap rather than claiming complete rejection is implemented.

UART baud rate comes from the application's `MONITOR_UART_BAUDRATE` or console configuration and must match the host. It is a link configuration, not a V3 field or negotiated protocol parameter; V3 specifies neither a fixed baud rate nor a per-chip rate.

## Sampling Mode

hpm_monitor V3 retains the following three sampling modes:

### 1. Notify Mode

- **Sampling Method**: Data sampling performed by the CPU
- **Features**: Supports batch reporting via multipack mechanism; sampling jitter and accuracy affected by CPU load
- **Suitable Scenarios**: Low CPU load scenarios requiring real-time sampling and reporting

### 2. Stream Mode

- **Sampling Method**: Data sampling performed by GPTMR + DMA
- **Features**: High sampling frequency, low jitter, no CPU resource consumption; sampling frequency limited by communication channel bandwidth
- **Resource Usage**: Utilizes DMA and GPTMR resources
- **Suitable Scenarios**: Applications requiring high-frequency, low-jitter real-time sampling
- **Note**: Since sampling is performed by DMA, ensure data cache coherence is maintained.

### 3. Buffer Mode

- **Sampling Method**: Data sampling performed by GPTMR + DMA
- **Features**: Extremely high sampling frequency, minimal jitter, no CPU resource consumption, large buffer per sampling cycle
- **Advantages**: Sampling frequency unrestricted by communication channel bandwidth
- **Resource Usage**: Utilizes DMA and GPTMR resources
- **Suitable Scenarios**: Applications requiring ultra-high-frequency sampling that do not depend on real-time communication
- **Note**: Since sampling is performed by DMA, ensure data cache consistency.

### 4. User-defined channel

- **Sampling Method**: User-initiated manual sampling and reporting
- **Features**: Supports reporting of individual data points or entire data arrays
- **Applicable Scenarios**: Prevents sampling loss due to CPU or DMA constraints, such as adding current values within a motor current loop

## Instructions for Use

The hpm_monitor service is simple to call. To enable the current tool, simply call monitor_init() during initialization and poll monitor_handle() in the main loop.

### 1. APPS CMakeLists.txt Config

``` cmake

cmake_minimum_required(VERSION 3.13)
set(APP_VERSION_STRING "\"1.10.0\"")

# Launch HPMMONITOR
set(CONFIG_A_HPMMONITOR 1)
# Select communication interface: UART or USB or Ethernet
set(CONFIG_MONITOR_INTERFACE "uart")
# set(CONFIG_MONITOR_INTERFACE "usb")
# set(CONFIG_MONITOR_INTERFACE "enet")

if("${CONFIG_MONITOR_INTERFACE}" STREQUAL "uart")

elseif("${CONFIG_MONITOR_INTERFACE}" STREQUAL "usb")
    # USB Configuration (The following options must be enabled)
    set(CONFIG_CHERRYUSB 1)
    set(CONFIG_USB_DEVICE 1)
    set(CONFIG_USB_DEVICE_CDC 1)
elseif("${CONFIG_MONITOR_INTERFACE}" STREQUAL "enet")
    # ENET Configuration (The following options must be enabled)
    set(CONFIG_LWIP 1)
    set(CONFIG_ENET_PHY 1)
    set(APP_USE_ENET_PORT_COUNT 1)
    #set(APP_USE_ENET_ITF_RGMII 1)
    #set(APP_USE_ENET_ITF_RMII 1)
    #set(APP_USE_ENET_PHY_DP83867 1)
    #set(APP_USE_ENET_PHY_RTL8211 1)
    #set(APP_USE_ENET_PHY_DP83848 1)
    #set(APP_USE_ENET_PHY_RTL8201 1)
    if(NOT DEFINED APP_USE_ENET_PORT_COUNT)
        message(FATAL_ERROR "APP_USE_ENET_PORT_COUNT is undefined!")
    endif()

    if(NOT APP_USE_ENET_PORT_COUNT EQUAL 1)
        message(FATAL_ERROR "This sample supports only one Ethernet port!")
    endif()

    if (APP_USE_ENET_ITF_RGMII AND APP_USE_ENET_ITF_RMII)
        message(FATAL_ERROR "This sample doesn't support more than one Ethernet phy!")
    endif()
endif()

find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

# Define enabled port macros
if("${CONFIG_MONITOR_INTERFACE}" STREQUAL "uart")
    sdk_compile_definitions("-DCONFIG_UART_CHANNEL=1")
    sdk_compile_definitions("-DCONFIG_USE_CONSOLE_UART=1")
    sdk_compile_definitions("-DCONFIG_MONITOR_DBG_LEVEL=0")
elseif("${CONFIG_MONITOR_INTERFACE}" STREQUAL "usb")
    sdk_compile_definitions("-DCONFIG_USB_CHANNEL=1")
elseif("${CONFIG_MONITOR_INTERFACE}" STREQUAL "enet")
    sdk_compile_definitions("-DCONFIG_ENET_CHANNEL=1")
    sdk_inc(inc/enet)
endif()

```

### 2. monitor_config.h Config
monitor_config.h is the configuration header file for the hpm_monitor service. By default, it references core/monitor_kconfig.h.

``` C
/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#ifndef __MONITOR_CONFIG_H
#define __MONITOR_CONFIG_H


#define MONITOR_PID                  (0x6FFF)
#define MONITOR_VID                  (0x34B7) /* HPMicro VID */

#define MONITOR_PROFILE_MAXSIZE      (4096)

/*Monitor memory pool size*/
#define MONITOR_MEM_SIZE             (40*1024)

/*--------monitor log--------*/
#define CONFIG_MONITOR_PRINTF(...) printf(__VA_ARGS__)

#ifndef CONFIG_MONITOR_DBG_LEVEL
#define CONFIG_MONITOR_DBG_LEVEL MONITOR_DBG_INFO
#endif

/* Enable print with color */
#define CONFIG_MONITOR_PRINTF_COLOR_ENABLE
/*-----------------------------*/
/* attribute data into no cache ram */
#define MONITOR_NOCACHE_RAM_SECTION __attribute__((section(".fast_ram")))
#define MONITOR_NOCACHE_AHB_SECTION __attribute__((section(".ahb_sram")))
#define MONITOR_ATTR_ALIGN(alignment) ATTR_ALIGN(alignment)

#define CONFIG_MONITOR_RUNNING_CORE        HPM_CORE0

#include "board.h"

/**UART配置*/
#if defined(CONFIG_UART_CHANNEL) && CONFIG_UART_CHANNEL

#define MONITOR_UART_DMA_ENABLE
#ifndef CONFIG_USE_CONSOLE_UART
#define MONITOR_UART_BASE            HPM_UART2
#define MONITOR_UART_CLK_NAME        clock_uart2
#define MONITOR_UART_IRQ             IRQn_UART2
#define MONITOR_UART_BAUDRATE        (2000000UL)//(115200UL)

#ifdef MONITOR_UART_DMA_ENABLE
#define MONITOR_UART_TX_DMA_REQ        HPM_DMA_SRC_UART2_TX
#define MONITOR_UART_RX_DMA_REQ        HPM_DMA_SRC_UART2_RX
#endif

#else
#define MONITOR_UART_BASE            BOARD_CONSOLE_UART_BASE
#define MONITOR_UART_CLK_NAME        BOARD_CONSOLE_UART_CLK_NAME
#define MONITOR_UART_IRQ             BOARD_CONSOLE_UART_IRQ
#define MONITOR_UART_BAUDRATE        BOARD_CONSOLE_UART_BAUDRATE

#ifdef MONITOR_UART_DMA_ENABLE
#define MONITOR_UART_TX_DMA_REQ      BOARD_CONSOLE_UART_TX_DMA_REQ
#define MONITOR_UART_RX_DMA_REQ      BOARD_CONSOLE_UART_RX_DMA_REQ
#endif
#endif

#ifdef MONITOR_UART_DMA_ENABLE
#define MONITOR_UART_DMA_CONTROLLER    HPM_HDMA
#define MONITOR_UART_DMAMUX_CONTROLLER HPM_DMAMUX
#define MONITOR_UART_TX_DMA_CHN        (0U)
#define MONITOR_UART_RX_DMA_CHN        (1U)
#define MONITOR_UART_TX_DMAMUX_CHN     DMA_SOC_CHN_TO_DMAMUX_CHN(MONITOR_UART_DMA_CONTROLLER, MONITOR_UART_TX_DMA_CHN)
#define MONITOR_UART_RX_DMAMUX_CHN     DMA_SOC_CHN_TO_DMAMUX_CHN(MONITOR_UART_DMA_CONTROLLER, MONITOR_UART_RX_DMA_CHN)
#define MONITOR_UART_DMA_IRQ           IRQn_HDMA
#endif

#endif
/**USB Configuration*/
#if defined(CONFIG_USB_CHANNEL) && CONFIG_USB_CHANNEL

#define CONFIG_USB_POLLING_ENABLE

#include "usb_config.h"
#define MONITOR_USB_BASE             CONFIG_HPM_USBD_BASE
#define MONITOR_USB_BUSID            0
#define MONITOR_USB_IRQ              CONFIG_HPM_USBD_IRQn
#define MONITOR_USB_PRIORITY         2

#endif
/**ENET Configuration*/
#if defined(CONFIG_ENET_CHANNEL) && CONFIG_ENET_CHANNEL

#define MONITOR_TCP_LOCAL_PORT       5001

/* Static IP Address */
#define MONITOR_ENET_IP_ADDR0 192
#define MONITOR_ENET_IP_ADDR1 168
#define MONITOR_ENET_IP_ADDR2 100
#define MONITOR_ENET_IP_ADDR3 10

#define MONITOR_NETMASK_ADDR0 255
#define MONITOR_NETMASK_ADDR1 255
#define MONITOR_NETMASK_ADDR2 255
#define MONITOR_NETMASK_ADDR3 0
/* Gateway Address */
#define MONITOR_ENET_GW_ADDR0 192
#define MONITOR_ENET_GW_ADDR1 168
#define MONITOR_ENET_GW_ADDR2 100
#define MONITOR_ENET_GW_ADDR3 1

#define MONITOR_ENET_TIMER           (HPM_GPTMR2)
#define MONITOR_ENET_TIMER_CH        1
#define MONITOR_ENET_TIMER_IRQ       IRQn_GPTMR2
#define MONITOR_ENET_TIMER_CLK_NAME  (clock_gptmr2)

#endif

/**Sampling Data Limit Configuration*/
#define MONITOR_REPORT_MAXCOUNT              (16)
#define MONITOR_STREAM_BUFFER_MAXCOUNT       MONITOR_REPORT_MAXCOUNT
#define MONITOR_CHANNEL_MAXCOUNT             (256)
#define MONITOR_TRIGGER_MAXCOUNT             (16)
#define MONITOR_DATA_LIST_MAXCOUNT           (20)

/** Sampling GPTMR + DMA Configuration*/
/*--------monitor timer sample config--------*/
#define MONITOR_SAMPLE_GPTMR_1_BASE          HPM_GPTMR0
#define MONITOR_SAMPLE_GPTMR_1_IRQ           IRQn_GPTMR0
#define MONITOR_SAMPLE_GPTMR_1_CLOCK         clock_gptmr0
#if MONITOR_STREAM_BUFFER_MAXCOUNT > 12
#define MONITOR_SAMPLE_GPTMR_4_BASE          HPM_GPTMR3
#define MONITOR_SAMPLE_GPTMR_4_IRQ           IRQn_GPTMR3
#define MONITOR_SAMPLE_GPTMR_4_CLOCK         clock_gptmr3
#endif
#if MONITOR_STREAM_BUFFER_MAXCOUNT > 8
#define MONITOR_SAMPLE_GPTMR_3_BASE          HPM_GPTMR2
#define MONITOR_SAMPLE_GPTMR_3_IRQ           IRQn_GPTMR2
#define MONITOR_SAMPLE_GPTMR_3_CLOCK         clock_gptmr2
#endif
#if MONITOR_STREAM_BUFFER_MAXCOUNT > 4
#define MONITOR_SAMPLE_GPTMR_2_BASE          HPM_GPTMR1
#define MONITOR_SAMPLE_GPTMR_2_IRQ           IRQn_GPTMR1
#define MONITOR_SAMPLE_GPTMR_2_CLOCK         clock_gptmr1
#endif

#ifdef HPM_XDMA
#define MONITOR_SAMPLE_DMA_1_BASE            HPM_XDMA_BASE
#define MONITOR_SAMPLE_DMA_1                 HPM_XDMA
#else
#define MONITOR_SAMPLE_DMA_1_BASE            HPM_HDMA_BASE
#define MONITOR_SAMPLE_DMA_1                 HPM_HDMA
#endif

#if DMA_SOC_CHANNEL_NUM < MONITOR_STREAM_BUFFER_MAXCOUNT
#define MONITOR_SAMPLE_DMA_2_BASE            HPM_HDMA_BASE
#define MONITOR_SAMPLE_DMA_2                 HPM_HDMA
#endif

#define MONITOR_SAMPLE_DMAMUX_BASE           HPM_DMAMUX

#endif //__MONITOR_CONFIG_H

```

### 3.Service Invocation
The hpm_monitor service is enabled. Simply call init to initialize it in the upper-layer application and poll the handle in the main loop to complete the process.
Reference as follows:

``` C
#include "monitor.h"

int main(void)
{
    board_init();
    printf("hpm_monitor v2.0 demo!\r\n");
    
    // Initialize the hpm_monitor service
    monitor_init();
    
    while (1)
    {
        // Polling processing of monitor transactions
        monitor_handle();
        
        // User Business Code...
    }
    
    return 0;
}
```

## Custom Channel Data Reporting

### 1. Define global variables and register them to the monitoring channel.

Declare the variable first, then register it with `MONITOR_DEFINE_GLOBAL_VAR`:

``` c
// Parameter Description: name (actual C variable, declared before the macro,
//                        also used as host display name), channel (channel number),
//                        type (data type), frequency (sampling frequency),
//                        count (number of data points; 0 indicates a single variable,
//                        >0 indicates multiple data points in an array)
float my_variable = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(my_variable, 0, float, 1000, 0);
```

Host GET/SET is handled by the middleware automatically: GET reads the variable
memory directly; SET validates the type and writes the variable memory directly
(host read-write). No application callbacks needed. Channels with side effects
(e.g. monitor_bode / monitor_pulse) self-register handlers via
`monitor_channel_register_handler()`.

### 2. Add Single Data Upload

``` c
float current_value = 3.14f;
int result = monitor_channel_add_data(0, &current_value);
if (result != 0) {
    // Handling Errors
}
```

### 3. Add array data reporting

``` c
float sensor_data[10] = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f};
int result = monitor_channel_report_array(0, sensor_data, 10);
if (result != 0) {
    // Handling Errors
}
```

### 4. Example of Motor Current Loop

``` c
// Add current value reporting to the motor control cycle
void motor_current_control_loop(void)
{
    float i_d, i_q;
    
    // Obtain the current value
    get_motor_current(&i_d, &i_q);
    
    // Report D-axis current (Channel 0)
    monitor_channel_add_data(0, &i_d);
    
    // Report Q-axis current (Channel 1)
    monitor_channel_add_data(1, &i_q);
    
    // Continue with the motor control logic...
}
```

### 5. Bode open-loop L / closed-loop T

Bode sweep uses a two-step call so that the response `y[n]` and error `e[n]` are sampled on the same tick:

```c
float exc = monitor_bode_step(speed_hz, enabled);   /* excitation u[n] for this tick */
apply_excitation(exc);                               /* apply u[n] to the reference */
float error = reference - feedback;                  /* e = Ref - Fbk */
monitor_bode_accumulate(response, error);            /* accumulate on the same tick */
```

- `MONITOR_BODE_CH_GAIN_DB` / `MONITOR_BODE_CH_PHASE_DEG` (243/244) report open-loop `L = Y/E`;
- `MONITOR_BODE_CH_T_GAIN_DB` / `MONITOR_BODE_CH_T_PHASE_DEG` (252/253) report closed-loop `T = Y/U`;
- The legacy `monitor_bode_update(response, speed_hz, enabled)` has no error input, so it cannot separate L/T; it preserves the old T behaviour (243/244 and 252/253 are equal). New applications should use `step` + `accumulate`.

## Core Functionality

### Protocol Analysis

- Analyze data frames transmitted by the host computer
- Verify frame integrity

### Memory Access Engine
- Directly accesses memory using the supplied address, type and length; the application must ensure valid addresses and permissions
- Supports basic data types: int8/16/32, uint8/16/32, float, double

### Data Packetization
- Packages and uploads read memory data or status codes according to protocol formats
- Supports data encapsulation for multiple sampling modes

### Integration Method
- Provides *.c / *.h source files for simple porting
- Zero code intrusion: No need to add debug statements in business code

## Technical Advantages

### 1. Low CPU Utilization

- UART uses general-purpose DMA when `MONITOR_UART_DMA_ENABLE` is enabled; USB uses the USB stack and controller endpoints
- Stream and buffer sampling accomplished via GPTMR + DMA
- Minimizes CPU utilization

### 2. Independent Memory Pool

- Dedicated memory pool management
- Does not interfere with user memory usage

### 3. Flexible Sampling Modes

- Supports three sampling modes to adapt to diverse application scenarios
- Enables user-defined channels for maximum flexibility

### 4. Real-Time Performance Guarantee

- Supports polling mode to bypass interrupts and ensure user real-time requirements
- Multiple sampling modes accommodate varying real-time demands



## Version History

 - v1.0: Initial release supporting basic variable viewing and configuration, plus Notify mode
 - v2.0: New features:
    - Support for V2 protocol
    - Added Stream mode and Buffer mode
    - Support for user-defined channel reporting
    - Support for independent memory pools

 - v3.0: Incompatible protocol upgrade:
    - Added a 22-byte header and early total-frame length, with updated payload descriptors.
    - Added channel discovery and GET/SET without ELF while retaining address access.
    - Added device memory and concurrent-sampling capability reporting.
    - Component features include LOBS, pulse disturbance and Bode sweeps, subject to platform and application integration.

## Important Notes

1. When using Stream mode and Buffer mode, ensure GPTMR and DMA resources are available
2. When configuring custom channel reporting, pay attention to data frequency and length to avoid communication bottlenecks
3. Adjust the size of the dedicated memory pool based on actual requirements
4. In multi-task environments, be mindful of data synchronization issues

## API

:::{eval-rst}

About software API: `API doc <../../_static/middleware/hpm_monitor/html/index.html>`_ .
:::