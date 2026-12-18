# HPM 高精度 ADC 评估方案

[English](README_en.md)

## 验证环境

- **SDK版本**：HPM SDK 1.13.0（`sdk_env_v1.13.0`）
- **IDE**：SEGGER Embedded Studio 8.24
- **板卡**：HPM5151 QFN68 ADC EVK RevC（`hpm5151qfn68_adc_evk_revc`）

## 概述

本目录提供 HPM 高精度 ADC 评估相关的硬件资料、参考文档及采集固件。当前软件例程面向 **HPM5151 QFN68 ADC EVK RevC**，适配 **HPM SDK 1.13.0**（`sdk_env_v1.13.0`）。

配合 PSG 高精度信号源和 HPM ADC Evaluation Studio 上位机，可完成测试信号输入、ADC 参数配置、原始数据采集及性能分析。固件通过 CherryUSB 提供 HID 控制接口和 Bulk 数据接口；时域、频谱、直方图及 INL/DNL 分析在上位机完成。

## 目录说明

| 目录 | 内容 |
| --- | --- |
| `software/` | ADC 采集固件 |
| `software/hpm5151qfn68_adc_evk_revc/adc16_evm/` | HPM5151 QFN68 RevC USB 采集例程 |
| `hardware/` | HPM5151 QFN68 ADC EVK 原理图和硬件工程文件 |
| `doc/` | ADC 硬件设计、性能测试、误差分析指南及其他系列 EVK 参考资料 |
| `doc/api/`、`doc/doxygen/` | 文档相关资源及 API 文档材料 |

上位机和 PSG 固件不在本目录中；请另外获取对应软件与硬件。

## 软件功能

- 查询板卡能力、ADC 实例、通道及 IO 映射。
- 读取、校验和应用采样配置，配置对应模拟 IO。
- 支持单端和差分采样，以及满幅度、正差值和正负差值三种差分结果模式。
- 设置分辨率、采样率、ADC 时钟分频、采样保持周期和过采样参数。
- 通过 USB Bulk 上传采样数据，提供帧序号、CRC 和状态信息以检查数据完整性。

默认配置为 ADC0.CH2（PC05）、单端、16 位、2 MSPS、时钟分频 3、采样保持时间 9 cycles、1× 硬件过采样及 3.3 V 参考电压参数。具体参数限制由固件校验。

详细说明见 [采集例程 README](software/hpm5151qfn68_adc_evk_revc/adc16_evm/README_zh.md)。

## 硬件与参考资料

- [HPM5151 QFN68 ADC EVK RevC 原理图](hardware/HPM5151QFN68ADCEVK_RevC.pdf)
- [HPM5151 QFN68 ADC EVK 硬件工程](hardware/HPM5151QFN68ADCEVK-工程文件/)
- [高精度 ADC 硬件设计指南](doc/HPM系列微控制器高精度ADC之硬件设计指南_.pdf)
- [高精度 ADC 性能评估与测试指南](doc/HPM系列MCU高精度ADC性能评估与测试指南.pdf)
- [高精度 ADC 误差分析和设计指南](doc/HPM系列MCU高精度ADC之误差分析和设计指南.pdf)

`doc/` 中还保留 HPM5300、HPM62/6300、HPM6750、HPM6E00 和 HPM6P00 的 EVK 用户指南，供参考；这些文档不代表本目录已提供对应系列的采集固件。

## 开发环境与 SDK 路径

使用 SDK 1.13.0 配套工具链及 SEGGER Embedded Studio。保留完整 hpm_apps 仓库结构，并确认仓库中的板卡配置 `boards/hpm5151qfn68_adc_evk_revc` 可用。

`HPM_SDK_BASE` 是告诉构建工具“SDK 在哪里”的环境变量，应指向 SDK 内的 **`hpm_sdk` 文件夹**，而不是例程目录或 SDK 安装包的外层目录。

例如 SDK 位于 `D:\HPM\sdk_env_v1.13.0\hpm_sdk`，可在 PowerShell 中执行：

```powershell
$env:HPM_SDK_BASE = "D:\HPM\sdk_env_v1.13.0\hpm_sdk"
Test-Path "$env:HPM_SDK_BASE\cmake"
```

将示例路径替换为实际 SDK 路径。检查结果应为 `True`；该设置仅对当前终端及其启动的进程有效，后续工程生成命令应在同一终端中执行。如果 SDK 开发终端已经设置该变量，无需重复配置。

## 构建与运行

1. 在 SDK 开发环境中确认 SDK 路径、编译工具链和板卡配置。
2. 按 hpm_apps 仓库的工程生成流程选择 `software/hpm5151qfn68_adc_evk_revc/adc16_evm`，板卡选择 `hpm5151qfn68_adc_evk_revc`，使用 Flash XIP 配置。
3. 生成并编译工程，通过板卡支持的调试器下载固件。换电脑或 SDK 路径后应重新生成构建目录。
4. 根据原理图确认供电、参考源、跳线和信号输入通道，将信号源与评估板正确连接。
5. 使用数据 USB 线连接评估板的采集 USB 接口，打开 HPM ADC Evaluation Studio，选择板卡并应用采样配置。
6. 启动采集，确认采样完成、点数正确且无完整性错误，再进行分析或导出。

设备的 USB VID/PID 为 `0x34B7/0xADCE`。程序上电后等待上位机命令，不自动启动采样；调试串口用于日志输出，不承担原始采样数据上传。

## 注意事项

- 输入幅值和共模电压必须满足目标 ADC 引脚的允许范围，差分模式也不能忽略各引脚的电压限制。
- 参考电压参数应与实际参考源一致；修改软件参数不会改变板卡物理参考电压。
- 实际最高采样率取决于分辨率、采样保持时间、ADC 时钟和过采样配置。
- 如果 HID 能枚举而 Bulk 不能采集，检查 USB 驱动绑定、数据线、接口和设备占用情况。
- ADC 评估结果需结合信号源、模拟前端、参考源、供电、接地和采样配置综合分析。
