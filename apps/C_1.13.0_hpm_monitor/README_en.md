# hpm_monitor Service Usage Example

## Verified Environment

- **SDK version**: 1.13.0
- **IDE**: SEGGER Embedded Studio 8.24

## Introduction

hpm_monitor is a highly efficient, easy-to-use, and portable service for viewing and setting global variables in a device in real time, as well as high-speed reporting of global variables. It is commonly used as a monitoring data oscilloscope and is very well suited for debugging motors, power supplies, and similar applications.

Note: The hpm_monitor service must be used with the PC host tool HPMicroMonitorStudio;

HPMicroMonitorStudio can be downloaded from the official HPMicro website.

To help users use and understand the hpm_monitor service, this document provides a demo for the hpm_monitor service.

This example implements four waveforms: triangle wave, sine wave, square wave, and sawtooth wave. It also adds support for reporting single values and arrays through user-defined channels. With the hpm_monitor service and the host tool, users can view these waveforms in real time and send settings to modify the waveform data.

## Enabling the hpm_monitor Service

- Enable the hpm_monitor service in CMakeLists.txt:
set(CONFIG_A_HPMMONITOR 1)  # Enable the hpm_monitor service
set(CONFIG_MONITOR_INTERFACE "uart")  # Use the UART channel
set(CONFIG_MONITOR_INTERFACE "usb")  # Use the USB channel
set(CONFIG_MONITOR_INTERFACE "enet")  # Use the ENET channel

``` c
set(CONFIG_A_HPMMONITOR 1)
# set(CONFIG_MONITOR_INTERFACE "uart")
set(CONFIG_MONITOR_INTERFACE "usb")
# set(CONFIG_MONITOR_INTERFACE "enet")
```

## Building the Project

- The project supports the full range of HPM MCUs and boards; select the board that matches your requirements.
- The Windows project build is shown below.
![hpm_monitor_build1](doc/api/assets/hpm_monitor_build1.png)


## Host Tool Usage

Note: For detailed operation instructions, refer to the HPMicro_Monitor_Studio help documentation.
![hpm_monitor_help](doc/api/assets/hpm_monitor_help.png)

## API

:::{eval-rst}

For the software API, see the `API documentation <../../_static/apps/C_1.13.0_hpm_monitor/html/index.html>`_ .
:::
