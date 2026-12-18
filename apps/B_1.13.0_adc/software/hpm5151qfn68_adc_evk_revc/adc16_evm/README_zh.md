# HPM5151 QFN68 ADC EVK RevC 采集例程

## 概述

本例程用于 HPM5151 QFN68 ADC EVK RevC 评估板，配合 HPM ADC Evaluation Studio 完成 ADC 参数配置、实际采样和原始数据上传。USB 设备栈采用 CherryUSB，通过 HID 接口传输控制命令，通过 Bulk 接口传输采样数据。频谱、直方图及 INL/DNL 分析由上位机完成。

## 配套上位机与使用指南

本例程需配合 **HPM ADC Evaluation Studio** 上位机软件使用。下载固件并连接板卡后，通过上位机完成设备选择、ADC 参数设置、采样控制、数据分析及结果导出。

板卡连接、跳线设置及具体操作步骤请参考：

- [HPM5151 QFN68 ADC EVK 用户指南 V1.1](../../../doc/HPM5151QFN68_ADC_EVK_UG_V1.1.pdf)
- [HPM 系列 MCU 高精度 ADC 之 ADC 评估套件使用指南](../../../doc/HPM系列MCU高精度ADC之ADC评估套件使用指南.pdf)

## 开发环境

- 板卡目标：`hpm5151qfn68_adc_evk_revc`。
- 使用 HPM SDK 配套工具链、CMake 和 SEGGER Embedded Studio。
- 工程依赖外层 hpm_apps 仓库及板级配置，不建议将本目录单独移出仓库构建。

## 主要功能

- 查询板卡、ADC 实例及通道描述符，包括通道与 IO 的映射。
- 读取、校验和应用 ADC 配置，配置选中通道的模拟 IO。
- 支持单端与差分采样；差分配对为 ADC0/ADC1、ADC2/ADC3。
- 支持满幅度、正差值和正负差值三种差分结果模式。
- 配置分辨率、ADC 时钟分频、采样保持周期、采样率及过采样参数；实际可用组合由固件校验。
- 启动、停止采集并查询传输状态，通过帧序号和 CRC 检查数据传输完整性。
- 通过调试串口打印启动信息、配置参数和错误状态。

## 默认配置

| 参数 | 默认值 |
| --- | --- |
| 采样模式 | 单端 |
| ADC 与通道 | ADC0.CH2，PC05 |
| 分辨率 | 16 位 |
| 采样率 | 2 MSPS |
| ADC 时钟分频 | 3 |
| 采样保持时间 | 9 cycles |
| 过采样 | 硬件模式，1×（不累加平均） |
| 参考电压参数 | 3.3 V |
| USB VID / PID | `0x34B7` / `0xADCE` |

参考电压参数用于描述采集配置，不会改变板卡物理参考电压。默认配置先保存为协议状态；ADC 硬件初始化及校准在首次上位机配置时执行。上电后不会自动开始采样，需由上位机发送启动命令。

## 目录与文件

| 路径 | 作用 |
| --- | --- |
| `CMakeLists.txt` | SDK 集成、CherryUSB 配置、源文件列表及 SES 工程生成 |
| `src/adc16_evm.c` | 主入口、板级初始化与 USB 任务循环 |
| `src/adc_board_descriptor.c/.h` | 板卡能力、ADC/通道与 IO 映射、模拟 IO 配置 |
| `src/adc_control.c/.h` | ADC 参数校验、初始化、校准与差分配置 |
| `src/adc_capture.c/.h` | 实际 ADC 数据采集与缓冲管理 |
| `src/adc_bulk_stream.c/.h` | 采集数据组帧及 Bulk 传输管理 |
| `src/adc_bulk_protocol.h` | Bulk 数据协议定义 |
| `src/adc_hid_device.c/.h` | HID 控制命令处理及任务调度 |
| `src/adc_hid_protocol.h` | USB 标识、HID 命令编号和配置结构 |
| `src/usb_descriptors.c`、`src/adc_usb_device.h` | USB 描述符及设备接口 |
| `hpm5151qfn68_adc_evk_revc_flash_xip_debug/` | 本地生成的构建目录，不属于可移植源码 |

## 构建与运行

1. 在 SDK 开发环境中将 `HPM_SDK_BASE` 指向 SDK 的 `hpm_sdk` 目录。
2. 按所在 hpm_apps 仓库的构建流程选择本例程、板卡 `hpm5151qfn68_adc_evk_revc` 和 Flash XIP 配置，生成工程。
3. 使用配套工具链或生成的 SEGGER Embedded Studio 工程编译，再通过板卡支持的调试器下载。
4. 使用支持数据传输的 USB 线连接板卡和电脑，打开 HPM ADC Evaluation Studio。
5. 选择 ADC 板卡、ADC 实例、通道、采样点数和采样参数，应用配置后启动采集。
6. 采集完成后检查完整性状态，在上位机进行时域、频谱、直方图或线性度分析，并按需导出数据。

已有构建缓存可能包含原电脑的 SDK 绝对路径，换电脑或 SDK 路径后应重新生成，不要直接依赖旧缓存。

## 通信流程

上位机读取设备与板卡描述符 → `GET_ADC_CONFIG` → `VALIDATE_ADC_CONFIG` → `SET_ADC_CONFIG` → `START_BULK_STREAM` → 接收 Bulk 数据并查询状态 → 完成或 `STOP_BULK_STREAM`。

HID 命令及配置格式以 `src/adc_hid_protocol.h` 为准，Bulk 帧格式以 `src/adc_bulk_protocol.h` 为准。上位机收到命令成功响应不代表采集已完成；需要同时检查完成状态、采样点数及完整性信息。

## 注意事项

- 根据板卡原理图确认输入通道和跳线，保证输入引脚电压处于允许范围内。差分模式同样需要满足每个引脚的输入范围。
- 采样率受到分辨率、采样保持时间、ADC 时钟及过采样配置共同限制，不能将协议上限视为所有配置都能达到的采样率。
- 如果能枚举 HID 但无法采集，检查 Bulk 接口的 Windows 驱动绑定、USB 线和接口，并确认设备未被其他程序占用。
- 帧序号、CRC、溢出或样本数量异常时，应先排查采集和传输完整性，再使用数据评估 ADC 性能。
- 现有描述符上报的固件版本为 `1.0.0`；CMake 中保留的 `APP_VERSION_STRING` 为 `1.10.0`，不能将其当作实际 SDK 版本。
