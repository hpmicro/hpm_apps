# HPM_MONITOR + ADC High-Performance Data Monitoring Solution

## Verified Environment

- **SDK version**: 1.13.0
- **IDE**: SEGGER Embedded Studio 8.24

## Introduction

- This solution demonstrates how to implement high-performance ADC sampling on HPMicro MCUs and transmit data in real time to the PC host through the hpm_monitor service for waveform display and analysis.

- The HPM6300 series supports three 16-bit ADC converters, which can convert analog signals from external pins and internal chip sources. With 16-bit resolution, the maximum sampling rate is 2 MSPS; with 12-bit resolution, the maximum sampling rate is 4 MSPS. The ADC supports read, cyclic, sequential, and preemption conversion modes.

- This solution uses the HPM6300EVK as an example to show how to implement high-speed ADC sampling and transmit the sampled data in real time to HPMicroMonitorStudio on the PC through the hpm_monitor service for waveform display. The solution uses preemption conversion mode, PWM triggering, and DMA automatic transfer to achieve efficient data acquisition and transmission.

## Solution Features

1. **High-Performance Data Acquisition:**
    - Supports 16-bit ADC sampling up to 2 MSPS
    - Uses PWM triggering for precise, controllable sampling timing
    - DMA automatic transfer with zero CPU intervention

2. **Real-Time Data Monitoring:**
    - Transmits ADC data in real time through the hpm_monitor service
    - Supports USB, UART, and ENET communication interfaces
    - Low-latency, high-bandwidth data transmission

3. **Flexible Data Processing:**
    - Supports multiple sampling modes (Notify/Stream/Buffer)
    - Customizable data reporting frequency and format
    - Supports multi-channel monitoring

4. **User-Friendly:**
    - Real-time waveform display through the PC graphical interface
    - Parameters adjustable in real time

## Block Diagram and Call Flow

![adc_lwipapi_main](doc/api/assets/ADC_LWIPAPI_main.png)

## Hardware Configuration

1. **Development Board Support**
   Supports the full range of HPM EVK boards.
   Currently validated on HPM6300EVK; other EVKs require manual program or pin adjustments.

2. **Communication Interface Selection**
    - ENET TCP: Suitable for direct network connection with the PC host tool
    - USB CDC: High bandwidth and convenient connectivity
    - UART: Optional, supports up to 10 Mbps baud rate

## Building the Project

- Windows project build:
![Windows build](doc/api/assets/windows_build.png)

- Linux project build and compilation:
```shell
    # Switch to the sample application directory
    cd hpm_apps/apps/C_1.13.0_monitor_adc/software/hpm_monitor
    # Create the build directory
    mkdir build
    # Switch to the "build" directory
    cd build
    # Generate build files with Ninja
    cmake -GNinja -DBOARD=hpm6300evk -DCMAKE_BUILD_TYPE=flash_xip ..
    # Build
    ninja
  ```

## Hardware Setup

- This solution uses the HPM6300EVK board.
- Other EVK boards can be used; modify the corresponding pins accordingly.
- Connect the HPM6300EVK to the PC via USB/UART.
- Connect the HPM6300EVK ADC pin to the HPM6200EVK DAC pin.
- Flash the DAC example on the HPM6200EVK and run it to output a triangle wave; the HPM6300EVK ADC captures the waveform.
  ![had_env](doc/api/assets/hal_env_1.png)

## Running the Project

- Run the project.
- Use a serial terminal to check for error logs.
- Run HPMicroMonitorStudio on the PC.
- Configure HPMicroMonitorStudio to sample the `adc_ch` data and monitor the ADC waveform on the oscilloscope.

## Host Tool Usage

Note: For detailed operation instructions, refer to the HPMicro_Monitor_Studio help documentation.
![hpm_monitor_help](doc/api/assets/hpm_monitor_help.png)

## API

:::{eval-rst}

For the software API, see the `API documentation <../../_static/apps/C_1.13.0_monitor_adc/html/index.html>`_ .
:::
