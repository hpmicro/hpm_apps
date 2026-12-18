# HPM High-Precision ADC Evaluation

[中文](README_zh.md)

## Verified Environment

- **SDK version**: HPM SDK 1.13.0 (`sdk_env_v1.13.0`)
- **IDE**: SEGGER Embedded Studio 8.24
- **Board**: HPM5151 QFN68 ADC EVK RevC (`hpm5151qfn68_adc_evk_revc`)

## Overview

This directory contains hardware resources, reference documents, and acquisition firmware for HPM high-precision ADC evaluation. The current software example targets **HPM5151 QFN68 ADC EVK RevC** and supports **HPM SDK 1.13.0** (`sdk_env_v1.13.0`).

Together with a PSG precision signal generator and HPM ADC Evaluation Studio, it supports signal injection, ADC configuration, raw data acquisition, and performance analysis. The firmware uses CherryUSB HID for control and Bulk for data transfer. Time-domain, spectral, histogram, and INL/DNL analysis runs on the host.

## Directory Structure

| Directory | Contents |
| --- | --- |
| `software/` | ADC acquisition firmware |
| `software/hpm5151qfn68_adc_evk_revc/adc16_evm/` | HPM5151 QFN68 RevC USB acquisition example |
| `hardware/` | HPM5151 QFN68 ADC EVK schematic and hardware project files |
| `doc/` | ADC hardware design, performance testing, error analysis, and other-series EVK reference documents |
| `doc/api/`, `doc/doxygen/` | Documentation resources and API documentation materials |

The host application and PSG firmware are not included in this directory. Obtain the corresponding software and hardware separately.

## Software Features

- Query board capabilities, ADC instances, channels, and IO mappings.
- Read, validate, and apply acquisition settings and configure analog pins.
- Single-ended and differential sampling, with full-amplitude, positive-difference, and signed-difference result modes.
- Configure resolution, sample rate, ADC clock divider, sample-and-hold cycles, and oversampling.
- Upload samples over USB Bulk with frame sequence numbers, CRC, and acquisition status for integrity checks.

Defaults: ADC0.CH2 (PC05), single-ended, 16-bit, 2 MSPS, clock divider 3, 9 sample-and-hold cycles, 1× hardware oversampling, and a 3.3 V reference-voltage parameter. Firmware validates configuration limits.

See the [acquisition example README](software/hpm5151qfn68_adc_evk_revc/adc16_evm/README_en.md) for details.

## Hardware and Reference Documents

- [HPM5151 QFN68 ADC EVK RevC schematic](hardware/HPM5151QFN68ADCEVK_RevC.pdf)
- [HPM5151 QFN68 ADC EVK hardware project](hardware/HPM5151QFN68ADCEVK-工程文件/)
- [High-precision ADC hardware design guide (Chinese)](doc/HPM系列微控制器高精度ADC之硬件设计指南_.pdf)
- [High-precision ADC performance evaluation and testing guide (Chinese)](doc/HPM系列MCU高精度ADC性能评估与测试指南.pdf)
- [High-precision ADC error analysis and design guide (Chinese)](doc/HPM系列MCU高精度ADC之误差分析和设计指南.pdf)

The `doc/` directory also retains EVK user guides for HPM5300, HPM62/6300, HPM6750, HPM6E00, and HPM6P00 as references. Their presence does not mean this directory provides acquisition firmware for those devices.

## Development Environment and SDK Path

Use the SDK 1.13.0 toolchain and SEGGER Embedded Studio. Keep the complete hpm_apps repository structure and ensure that board configuration `boards/hpm5151qfn68_adc_evk_revc` is available.

`HPM_SDK_BASE` is an environment variable that tells the build tools where the SDK is located. It must point to the SDK's **`hpm_sdk` folder**, not the example directory or the SDK package's parent folder.

For example, if the SDK is installed at `D:\HPM\sdk_env_v1.13.0\hpm_sdk`, run the following in PowerShell:

```powershell
$env:HPM_SDK_BASE = "D:\HPM\sdk_env_v1.13.0\hpm_sdk"
Test-Path "$env:HPM_SDK_BASE\cmake"
```

Replace the example path with your actual SDK location. The check should return `True`. This setting applies only to the current terminal and its child processes; run subsequent project-generation commands in the same terminal. Skip this step if your SDK development terminal already sets the variable.

## Build and Run

1. Confirm the SDK path, toolchain, and board configuration in the SDK development environment.
2. Follow the hpm_apps project-generation workflow. Select `software/hpm5151qfn68_adc_evk_revc/adc16_evm`, board `hpm5151qfn68_adc_evk_revc`, and a Flash XIP configuration.
3. Generate and build the project, then program the board using a supported debugger. Regenerate build files when moving to another computer or changing the SDK path.
4. Check power, reference source, jumpers, and input routing against the schematic before connecting the signal generator.
5. Connect the board's acquisition USB port with a data-capable cable. Open HPM ADC Evaluation Studio, select the board, and apply acquisition settings.
6. Start acquisition. Confirm completion, expected sample count, and data integrity before analysis or export.

The USB VID/PID is `0x34B7/0xADCE`. The firmware waits for host commands after startup and does not sample automatically. The debug UART carries logs rather than raw acquisition data.

## Notes

- Input amplitude and common-mode voltage must remain within the allowed ADC pin limits, including for each pin in differential mode.
- Match the reference-voltage parameter to the physical reference source. Changing this parameter does not change the actual board reference voltage.
- Maximum sample rate depends on resolution, sample-and-hold time, ADC clock, and oversampling.
- If HID enumeration succeeds but Bulk capture fails, check driver binding, USB cable/port, and device ownership by other applications.
- Evaluate results together with signal-source performance, analog front end, reference source, power, grounding, and acquisition settings.
