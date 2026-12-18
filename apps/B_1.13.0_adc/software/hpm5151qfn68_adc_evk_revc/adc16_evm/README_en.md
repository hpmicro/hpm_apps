# HPM5151 QFN68 ADC EVK RevC Acquisition Example

## Overview

This example runs on the HPM5151 QFN68 ADC EVK RevC board and works with HPM ADC Evaluation Studio for ADC configuration, real sampling, and raw data upload. It uses CherryUSB with an HID control interface and a Bulk data interface. Spectral, histogram, and INL/DNL analysis runs on the host application.

## Host Software and User Guides

Use this example with the **HPM ADC Evaluation Studio** host application. After programming the firmware and connecting the board, use the application for device selection, ADC configuration, acquisition control, data analysis, and result export.

For board connections, jumper settings, and detailed operating instructions, refer to:

- [HPM5151 QFN68 ADC EVK User Guide V1.1](../../../doc/HPM5151QFN68_ADC_EVK_UG_V1.1.pdf)
- [HPM MCU High-Precision ADC Evaluation Kit User Guide (Chinese)](../../../doc/HPM系列MCU高精度ADC之ADC评估套件使用指南.pdf)

## Development Environment

- Board target: `hpm5151qfn68_adc_evk_revc`.
- HPM SDK toolchain, CMake, and SEGGER Embedded Studio.
- The example depends on the enclosing hpm_apps repository and board configuration. Do not build this directory as an isolated project outside that repository.

## Features

- Query board, ADC instance, and channel descriptors, including channel-to-IO mappings.
- Read, validate, and apply ADC configuration; configure selected analog pins.
- Single-ended and differential sampling, with ADC0/ADC1 and ADC2/ADC3 differential pairs.
- Full-amplitude, positive-difference, and signed-difference result modes.
- Configure resolution, ADC clock divider, sample-and-hold cycles, sample rate, and oversampling. Firmware validates supported combinations.
- Start/stop acquisition and query status; frame sequence numbers and CRC support transfer-integrity checks.
- Print startup messages, configuration parameters, and errors through the debug UART.

## Default Configuration

| Parameter | Default |
| --- | --- |
| Sampling mode | Single-ended |
| ADC/channel | ADC0.CH2, PC05 |
| Resolution | 16 bits |
| Sample rate | 2 MSPS |
| ADC clock divider | 3 |
| Sample-and-hold time | 9 cycles |
| Oversampling | Hardware mode, 1× (no averaging) |
| Reference-voltage parameter | 3.3 V |
| USB VID / PID | `0x34B7` / `0xADCE` |

The reference-voltage parameter describes the acquisition configuration; it does not change the physical board reference. Defaults are initially stored as protocol state. ADC hardware initialization and calibration are deferred until the first host configuration. Acquisition does not start automatically at power-up; a host start command is required.

## Directory and Files

| Path | Purpose |
| --- | --- |
| `CMakeLists.txt` | SDK integration, CherryUSB configuration, source list, and SES project generation |
| `src/adc16_evm.c` | Entry point, board initialization, and USB task loop |
| `src/adc_board_descriptor.c/.h` | Board capabilities, ADC/channel-to-IO mappings, and analog-pin configuration |
| `src/adc_control.c/.h` | Configuration validation, ADC initialization, calibration, and differential setup |
| `src/adc_capture.c/.h` | Real ADC acquisition and buffer management |
| `src/adc_bulk_stream.c/.h` | Sample framing and Bulk transfer management |
| `src/adc_bulk_protocol.h` | Bulk protocol definitions |
| `src/adc_hid_device.c/.h` | HID command handling and task processing |
| `src/adc_hid_protocol.h` | USB identifiers, HID commands, and configuration structures |
| `src/usb_descriptors.c`, `src/adc_usb_device.h` | USB descriptors and device interface |
| `hpm5151qfn68_adc_evk_revc_flash_xip_debug/` | Locally generated build directory, not portable source |

## Build and Run

1. In the SDK development environment, set `HPM_SDK_BASE` to the SDK `hpm_sdk` directory.
2. Follow the enclosing hpm_apps build workflow to select this example, board `hpm5151qfn68_adc_evk_revc`, and a Flash XIP configuration, then generate the project.
3. Build with the supported toolchain or generated SEGGER Embedded Studio project and program the board using a supported debugger.
4. Connect the board to the PC with a data-capable USB cable and open HPM ADC Evaluation Studio.
5. Select the ADC board, ADC instance, channel, sample count, and sampling parameters. Apply the configuration and start acquisition.
6. Check acquisition integrity before analyzing the data. Use the host for time-domain, spectral, histogram, or linearity analysis and export as needed.

Existing build caches may contain absolute SDK paths from another computer. Regenerate the build when moving the project or changing the SDK path.

## Communication Flow

Read device and board descriptors → `GET_ADC_CONFIG` → `VALIDATE_ADC_CONFIG` → `SET_ADC_CONFIG` → `START_BULK_STREAM` → receive Bulk data and query status → completion or `STOP_BULK_STREAM`.

See `src/adc_hid_protocol.h` for HID commands and configuration layout, and `src/adc_bulk_protocol.h` for data framing. A successful command response does not mean acquisition has completed. Check completion status, sample count, and integrity information separately.

## Notes

- Confirm input routing and jumpers against the board schematic. Keep each input pin within its allowed voltage range, including in differential mode.
- Maximum sample rate depends on resolution, sample-and-hold time, ADC clock, and oversampling. The protocol ceiling is not achievable with every configuration.
- If HID enumeration works but sampling fails, check the Windows driver binding for the Bulk interface, USB cable/port, and whether another application has claimed the device.
- Resolve frame-sequence, CRC, overflow, or sample-count errors before using captured data for ADC performance evaluation.
- The current descriptor reports firmware version `1.0.0`. The retained CMake `APP_VERSION_STRING` is `1.10.0`; it does not identify the supported SDK version.
