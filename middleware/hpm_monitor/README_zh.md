# hpm_monitor

[English](./README_en.md)

## 简介

hpm_monitor 是一个高效的、易用的、可移植性高的服务，用于实时查看和设置设备中的全局变量，以及高速上报全局变量。常被用作监控数据示波器，对电机、电源等调试非常友好。

hpm_monitor服务需要搭配PC上位机HPMicroMonitorStudio工具使用。HPMicroMonitorStudio工具详细使用方法请参考工具帮助文档。

## 特点

- **高可移植性**：只需适配相关通信端口
- **简单调用**：仅需两个接口（init和handle轮询），对原始工程逻辑无任何修改
- **轻量级协议**：通信协议轻量且易于扩展
- **多种操作支持**：支持主动获取(GET)和设置(SET)全局变量
- **高速上报**：支持多种模式高速上报全局变量
- **多种采样模式**：支持Notify模式、Stream模式和Buffer模式
- **自定义上报**：支持用户自定义通道手动上报数据
- **独立内存池**：与用户内存完全独立，互不影响
- **采样与传输分离**：Notify 使用 CPU 轮询或应用推送；Stream/Buffer 地址采样使用 GPTMR+DMA；UART 可选 DMA 收发，USB 使用 CDC 端点传输

## 协议版本

当前中间件使用 **V3 协议**，协议版本定义位于 `core/monitor_profile.h`：

```c
#define MONITOR_PROFILE_VERSION (3)
```

V3 是线格式不兼容升级，设备端没有通过改一个版本宏切换到 V2 的实现。上位机与固件必须使用匹配的协议编码和解析逻辑。完整字段说明见 [V3 协议文档](hpm_monitor_profile_v3.md)；[V2 协议文档](hpm_monitor_profile_v2.md) 仅供旧版本迁移参考。

### V3 升级内容

| 项目 | V3 行为 |
| --- | --- |
| 帧格式 | 固定帧头 22 字节，最小完整帧 24 字节；移除旧扩展字段，用 `FRM_LEN` 表示整帧长度 |
| 长度前置 | `FRM_LEN` 位于偏移 6，占 2 字节，包含帧头、载荷和帧尾 |
| 显式寻址 | 8 字节描述体通过 `mode` 区分地址访问和通道访问，不再依靠地址高位判断线协议寻址模式 |
| 无 ELF 操作 | 新增 `CMD_CHANNEL_LIST`，上位机可发现通道名称、编号、类型、点数和频率，再按编号读写 |
| 通道读写 | 普通已注册变量自动 GET/SET；需要校验或副作用时使用单通道 handler |
| 能力查询 | GETINFO 提供帧长、内存池、单帧点数字段上限、注册通道数和 STREAM/BUFFER 并发通道限制 |
| 应用接入 | 基本调用仍是 `monitor_init()` 与轮询 `monitor_handle()`；注册和主动上报按需要添加 |

### V3 帧与数据描述体

所有多字节数值按当前实现使用小端序，不能直接复用 V2 的偏移或原生指针结构体布局。

| 字段 | 字节偏移 | 字节数 | 内容 |
| --- | --- | --- | --- |
| `START` | 0 | 2 | `0x4850` |
| `MAGIC` | 2 | 2 | `0x4D44` |
| `VER` | 4 | 2 | `0x0003` |
| `FRM_LEN` | 6 | 2 | 整帧长度 |
| `CRC32` | 8 | 4 | 从偏移 12 到帧尾 END，含两端 |
| `INDEX` | 12 | 2 | 帧序号 |
| `CMD` | 14 | 2 | 命令；主机请求设置最高位 `0x8000` |
| `RESULT` | 16 | 2 | 结果；ACK 设置最高位 `0x8000` |
| `TIMING` | 18 | 4 | 上报时间戳，单位微秒 |
| `PAYLOAD` | 22 | 可变 | 长度为 `FRM_LEN - 24` |
| `END` | `FRM_LEN - 2` | 2 | `0xA55A` |

CRC 使用多项式 `0xBEAF5AA5`、初值 `0xFFFFFFFF`，按字节异或后右移处理，返回累计值，不做最终异或。计算前应先填好帧尾；接收时先检查长度，再计算 CRC。

GET/SET 和采样载荷使用 10 字节公共头 `pkt_count / flag / dat_count / freq / rsvd`，以及 8 字节描述体 `type / mode / data_len / addr_or_ch`：

- `mode=0`（`DESC_MODE_ADDR`）：按 32 位地址访问，上位机通常从匹配的 ELF 获取地址。
- `mode=1`（`DESC_MODE_CHANNEL`）：`addr_or_ch` 保存 16 位通道号，不需要 ELF；普通变量由中间件按注册表绑定的地址读写。
- `data_len` 是单个元素的字节数，必须与 `type` 匹配；不是整块采样数据长度。
- `flag=0` 为逐项布局，SET 请求与 GET 响应的数据紧随各自描述体；`flag=1` 为采样块布局，全部描述体在前、数据块在后。各命令的具体格式见协议文档。

### 无 ELF 的变量注册与读写

先声明实际 C 变量，再注册通道。例如：

```c
#include <stdbool.h>
#include <stdint.h>
#include "monitor_profile.h"

volatile int32_t control_value = 0;
volatile bool control_enable = false;

MONITOR_DEFINE_GLOBAL_VAR(control_value, 8, int32_t, 1000, 0);
MONITOR_DEFINE_GLOBAL_VAR(control_enable, 9, bool, 1000, 0);
```

上位机连接后查询 GETINFO，再使用 `CMD_CHANNEL_LIST`（基础命令 `0x0003`，主机请求 `0x8003`）刷新通道列表，按名称选择变量。对通道 8 写入数值并读回确认，即可完成控件演示。应用不要在运行中覆盖用于保持控件写入值的变量。

`MONITOR_DEFINE_GLOBAL_VAR` 注册已有变量，并不声明变量。`count=0` 用于单变量；`frequency` 是通道采样/上报元数据，不会自动启动应用采样任务。仅 GET/SET 不需要手动调用上报接口；用户主动上报时，再按业务采样节拍调用 `monitor_channel_add_data()` 或 `monitor_channel_report_array()`。

通道 GET/SET 分发顺序为：单通道 handler → 注册表自动读写 → 全局回调（仅在前级未匹配时）。自动读写会校验类型，但不做业务范围限制，也不提供并发访问同步；需要这些行为时使用 `monitor_channel_register_handler()`。同一通道号应保持唯一，避开已启用组件的通道编号。

### 容量与上位机迁移

- 通道号的线格式范围为 0～65535，实际注册数量由 `MONITOR_CHANNEL_MAXCOUNT` 决定。例程配置使用 256，不表示允许 256 路同时 DMA 采样。
- GETINFO 载荷为 28 字节：`vid / pid / monitor_version / maxsize / memsize / maxcount / threshold / ch_count / rsvd`。其中 `monitor_version` 是编译时间 `YYYYMMDDHHMMSS`，不是帧内的协议版本；`rsvd` 当前承载 STREAM/BUFFER 并发通道上限。
- `maxcount=0xFFFF` 是协议字段上限，实际采样点数还受内存池、数据类型、通道数和单帧容量约束。应按设备返回的能力规划采集，不能只看注册通道数。
- 通道列表当前一次返回；名称最多发送 63 字节，列表超出载荷容量返回 `RESULT_PROFILE_OVERFLOW`，未实现自动分页。增加注册通道时也需检查列表能否放入配置的帧容量。
- 升级上位机时同时更新帧偏移、CRC 范围、载荷描述体、GETINFO 结构和通道列表解析。版本不匹配返回 `RESULT_VER_ERR`；不要仅把 V2 请求的版本值改成 3。
- 当前上位机与固件均使用 V3，不提供 V2/V3 自动适配或切换；V2 固件需升级后使用。协议不匹配时检查上位机与固件版本，不发送 V2 回退请求。
- 地址模式仍依赖正确地址和有效生命周期；固件更新后重新加载匹配的 ELF。通道模式在地址变化时仍可按编号访问，但编号、名称、类型变化后应刷新列表并重新检查绑定。

V3 另提供设备认证命令 `CMD_AUTH_CHALLENGE` / `CMD_AUTH_RESPONSE`（基础命令 `0x0004` / `0x0005`），实现入口见 `core/monitor_auth.c`。对接认证时沿用当前上位机和认证库约定，不在应用文档中存放密钥。LOBS、脉冲和扫频是组件能力，是否可用还取决于组件接入、目标硬件和上位机支持，不应与 V3 基础帧格式混为一谈。

### 采样方式、传输方式与变量数量

Notify 的地址变量在 `monitor_handle()` 调用链中由 CPU 按时间间隔轮询读取；通道变量由应用调用 `monitor_channel_add_data()` 或 `monitor_channel_report_array()` 推送。Notify 不使用 GPTMR+DMA 自动采样变量。采样完成后的协议帧仍由选定的通信端口发送。

| 层次 | 当前实现 |
| --- | --- |
| Notify 变量采样 | CPU 轮询读地址，或应用按自身节拍推送通道数据 |
| Stream/Buffer 地址采样 | GPTMR 触发 DMA 搬运变量数据 |
| UART 字节传输 | 启用 `MONITOR_UART_DMA_ENABLE` 时 DMA 收发，接收进度仍由前台轮询；未启用时使用普通 UART 收发 |
| USB 字节传输 | CDC 端点读写，调用 `usbd_ep_start_read/write()`；启用 `CONFIG_USB_POLLING_ENABLE` 时在 `monitor_handle()` 中轮询处理 USB 事件。USB 控制器内部传输机制不等于 Notify 变量 DMA 采样 |

`MONITOR_REPORT_MAXCOUNT` 是当前固件单次活动采集配置的描述体存储容量，默认 16，由实际工程的 `monitor_config.h` 决定，不是 V3 线协议规定的变量数，也不是控件、变量树或 GET/SET 的总数量上限。地址 Notify 和应用推送通道共享这个容量；注册表容量由另一个宏 `MONITOR_CHANNEL_MAXCOUNT` 控制。

**当前实现注意**：`monitor_channel_add()`、`monitor_notify_add()` 在超限时返回错误，但 `monitor_notify_set()` 未检查这些返回值，可能跳过超出容量的条目而仍继续启动。上位机允许添加超过 16 个变量，不代表设备全部采到了。应核对实际返回描述体、数据更新和固件日志；此处记录的是实现缺口，不宣称当前已具备完整的超限拒绝机制。GETINFO 当前没有单独报告 Notify 的这一容量。

UART 波特率由工程 `MONITOR_UART_BAUDRATE`（或使用控制台时的对应配置）设置，上位机需匹配。它属于物理链路配置，不是 V3 帧字段或协议协商项；协议不限定 2 Mbps 或 921600，也不按某芯片系列规定固定值。

## 采样模式

hpm_monitor V3 保留以下三种采样模式，采样方式与通信方式分别配置：

### 1. Notify模式

 - **采样方式**：由CPU完成数据采样
 - **特点**：支持多包机制一次性上报，采样抖动及精度受CPU负载影响
 - **适用场景**：CPU负载较低，需要实时采样上报的场景

### 2. Stream模式

 - **采样方式**：由GPTMR+DMA完成数据采样
 - **特点**：采样频率高、抖动小，不占用CPU资源，采样频率受通信通道带宽限制
 - **资源占用**：会占用DMA和GPTMR资源
 - **适用场景**：需要高频率、低抖动实时采样的场景
 - **注意**：由于采样由DMA完成，注意数据cache一致性问题。

### 3. Buffer模式

 - **采样方式**：由GPTMR+DMA完成数据采样
 - **特点**：采样频率极高、抖动小，不占用CPU资源，单次采样大buffer
 - **优势**：采样频率不受通信通道带宽限制
 - **资源占用**：会占用DMA和GPTMR资源
 - **适用场景**：需要极高频率采样，不依赖实时通信的场景
 - **注意**：由于采样由DMA完成，注意数据cache一致性问题。

### 4. 用户自定义通道

 - **采样方式**：用户手动采样上报
 - **特点**：支持单个数据或整包数组上报
 - **适用场景**：避免CPU或DMA采样丢失的情况，如电机电流环中添加电流值

## 使用方法

hpm_monitor 服务调用简单，只需要在初始化时调用monitor_init()，并在主循环中轮询monitor_handle()即可完成当前工具的启用。

### 1. APPS CMakeLists.txt配置

``` cmake

cmake_minimum_required(VERSION 3.13)
set(APP_VERSION_STRING "\"1.10.0\"")

# 启动HPMMONITOR
set(CONFIG_A_HPMMONITOR 1)
# 选择通信接口：uart 或 usb 或enet
set(CONFIG_MONITOR_INTERFACE "uart")
# set(CONFIG_MONITOR_INTERFACE "usb")
# set(CONFIG_MONITOR_INTERFACE "enet")

if("${CONFIG_MONITOR_INTERFACE}" STREQUAL "uart")

elseif("${CONFIG_MONITOR_INTERFACE}" STREQUAL "usb")
    # USB配置（需要启用以下选项）
    set(CONFIG_CHERRYUSB 1)
    set(CONFIG_USB_DEVICE 1)
    set(CONFIG_USB_DEVICE_CDC 1)
elseif("${CONFIG_MONITOR_INTERFACE}" STREQUAL "enet")
    # ENET配置（需要启用以下选项）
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

# 定义启用的端口宏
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

### 2. monitor_config.h 配置
monitor_config.h 是hpm_monitor服务的配置头文件，默认可参考core/monitor_kconfig.h。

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

/*Monitor内存池大小*/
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
/**USB配置*/
#if defined(CONFIG_USB_CHANNEL) && CONFIG_USB_CHANNEL

#define CONFIG_USB_POLLING_ENABLE

#include "usb_config.h"
#define MONITOR_USB_BASE             CONFIG_HPM_USBD_BASE
#define MONITOR_USB_BUSID            0
#define MONITOR_USB_IRQ              CONFIG_HPM_USBD_IRQn
#define MONITOR_USB_PRIORITY         2

#endif
/**ENET配置*/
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

/**采样数据限制配置*/
#define MONITOR_REPORT_MAXCOUNT              (16)
#define MONITOR_STREAM_BUFFER_MAXCOUNT       MONITOR_REPORT_MAXCOUNT
#define MONITOR_CHANNEL_MAXCOUNT             (256)
#define MONITOR_TRIGGER_MAXCOUNT             (16)
#define MONITOR_DATA_LIST_MAXCOUNT           (20)

/**采样GPTMR+DMA配置*/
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

### 3.服务调用
hpm_monitor服务启用，只需在上层应用中调用init初始化，并在主循环中轮询handle即可完成。
参考如下:

``` C
#include "monitor.h"

int main(void)
{
    board_init();
    printf("hpm_monitor v2.0 demo!\r\n");
    
    // 初始化hpm_monitor服务
    monitor_init();
    
    while (1)
    {
        // 轮询处理monitor事务
        monitor_handle();
        
        // 用户业务代码...
    }
    
    return 0;
}
```

## 自定义通道数据上报

### 1. 定义全局变量并注册到监控通道

先声明全局变量，再使用 `MONITOR_DEFINE_GLOBAL_VAR` 注册通道：

``` c
// 参数说明：name(变量名，需先声明的实际 C 变量，同时作为上位机显示名),
//          channel(通道号), type(数据类型), frequency(采样频率),
//          count(数据个数, 0表示单个数据，>0 表示数组多个数据)
float my_variable = 0.0f;
MONITOR_DEFINE_GLOBAL_VAR(my_variable, 0, float, 1000, 0);
```

上位机 GET/SET 由中间件自动完成：GET 直接读变量内存；SET 校验类型后直接写变量内存（上位机可读写），无需应用层回调。需要副作用读写（如 monitor_bode/monitor_pulse）的通道由组件通过 `monitor_channel_register_handler()` 自注册 handler。

### 2. 添加单个数据上报

``` c
float current_value = 3.14f;
int result = monitor_channel_add_data(0, &current_value);
if (result != 0) {
    // 处理错误
}
```

### 3. 添加数组数据上报

``` c
float sensor_data[10] = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f};
int result = monitor_channel_report_array(0, sensor_data, 10);
if (result != 0) {
    // 处理错误
}
```

## 核心功能

### 协议解析

 - 解析上位机下发的数据帧
 - 验证帧完整性

### 内存访问引擎
 - 根据命令中的地址、类型和长度直接读写内存；应用需保证地址有效和访问权限
 - 支持基本数据类型：int8/16/32, uint8/16/32, float, double，bool

### 数据封包
 - 将读取到的内存数据或状态码按照协议格式打包上传
 - 支持多种采样模式的数据封装

### 集成方式
 - 提供 *.c / *.h 源文件，移植简单
 - 零代码侵入：无需在业务代码中添加调试语句

## 技术优势

### 1. 低CPU占用率

 - UART 启用 `MONITOR_UART_DMA_ENABLE` 时用 DMA 收发；USB 使用 CDC 端点传输，两者均与 Notify 变量采样方式分开
 - Stream和Buffer采样通过GPTMR+DMA完成
 - 最大限度降低CPU使用率

### 2. 独立内存池

 - 独立的内存池管理
 - 不干扰用户内存使用

### 3. 灵活的采样模式

 - 支持三种采样模式，适应不同场景需求
 - 支持用户自定义通道，提供最大灵活性

### 4. 实时性保证

 - 支持轮询模式，避免中断影响用户实时性要求
 - 多种采样模式满足不同实时性需求

## 版本历史

 - v1.0：初始版本，支持基本变量查看和设置，以及Notify模式
 - v2.0：新增功能：
    - 支持V2协议
    - 新增Stream模式和Buffer模式
    - 支持用户自定义通道上报
    - 支持独立内存池
 - v3.0：新增功能：
    - 支持V3协议
    - 支持不依赖ELF，通道变量下发
    - 新增寄存器读写功能
    - 新增LOBS功能
    - 新增脉冲扰动和波特图扫频功能


## 注意事项

1. 使用Stream模式和Buffer模式时，需要确保GPTMR和DMA资源可用
2. 自定义通道上报时，注意数据频率和长度，避免通信堵塞
3. 配置独立内存池大小时，根据实际需求调整
4. 在多任务环境中使用时，注意数据同步问题

## API

:::{eval-rst}

关于软件API 请查看 `方案API 文档 <../../_static/middleware/hpm_monitor/html/index.html>`_ 。
:::