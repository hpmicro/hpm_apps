# USB 6-in-1 Protocol Converter

## Verified Environment

- **SDK version**: 1.13.0
- **IDE**: SEGGER Embedded Studio 8.24

## Introduction

This solution uses HPM5361, FreeRTOS and CherryUSB to provide UART, SPI, I2C, CAN/CAN FD, PWM and GPIO through one USB connection. The Tauri desktop application uses React and Rust for device connection, configuration, data transfer and diagnostics.

The master firmware runs on HPM5300EVK. HPM6E00EVK runs the test slave, providing UART command replies, previous-frame SPI echo, CAN echo and periodic broadcast, and an emulated I2C EEPROM for end-to-end verification.

## Features

- One CDC-ACM interface and five WinUSB Bulk interfaces, using Windows system drivers.
- DMA-based UART receive ring and transmit buffers. The desktop baud-rate list supports up to 2000000.
- Full-duplex SPI with configurable clock, CPOL, CPHA and bit order.
- Classic CAN and CAN FD, standard and extended frames, runtime configuration and error-state notifications.
- Two PWM channels with independent frequency, duty cycle, inversion and enable settings.
- Three GPIO channels with direction control, output levels and input reads.
- SPI modes and CAN parameters can follow the desktop settings through the open UART bridge.

## Project Structure

```text
C_1.13.0_usb6in1_converter/
├── README_zh.md
├── README_en.md
├── software/
│   ├── usb6in1_converter/       Master firmware
│   │   ├── CMakeLists.txt
│   │   ├── config/
│   │   └── src/
│   └── usb6in1_slave/           Test slave firmware
│       ├── CMakeLists.txt
│       └── src/
├── tool/
│   ├── usb6in1_host/            Desktop application
│   ├── build.ps1               Build helper
│   └── clean.ps1               Generated-output cleanup
└── doc/
    ├── api/assets/             Wiring and operation images
    └── doxygen/
        ├── Doxyfile_zh
        └── Doxyfile_en
```

## Hardware Connections

Connect the master's USB peripheral port to the PC and connect the grounds of both boards. The master DEBUG port provides its own debug logs. Slave application logs travel through slave UART1, master UART2 and USB CDC to the desktop application.

![Hardware connections](doc/api/assets/hardware_connect.jpg)

### Master-to-Slave Wiring

| Signal | HPM5300EVK master | HPM6E00EVK slave |
|---|---|---|
| UART commands | UART2 TX, PB08, P1[8] | UART1 RX, PY06, P5[3] |
| UART log return | UART2 RX, PB09, P1[10] | UART1 TX, PY07, P5[5] |
| SPI CS | SPI2 CS, PB10, P1[38] | SPI7 CS, PF27, J4[6] |
| SPI SCLK | SPI2 SCLK, PB11, P1[40] | SPI7 SCLK, PF26, P5[23] |
| SPI MOSI | SPI2 MOSI, PB13, P1[35] | SPI7 MOSI, PF29, P5[19] |
| SPI MISO | SPI2 MISO, PB12, P1[37] | SPI7 MISO, PF28, P5[21] |
| I2C SCL | I2C0 SCL, PB02, P1[28] | I2C0 SCL, PY02, P5[28] |
| I2C SDA | I2C0 SDA, PB03, P1[27] | I2C0 SDA, PY03, P5[27] |
| CANH | J9[3] | J7[0] |
| CANL | J9[1] | J7[2] |
| GND | GND | GND |

Use 120-ohm termination at each end of the CAN bus and 3.3 V pull-ups for I2C. UART, SPI and GPIO use 3.3 V logic.

### PWM and GPIO Measurement Points

| Function | Master pin | Header |
|---|---|---|
| PWM P2 | PA26 | J7[11] |
| PWM P3 | PA27 | J7[12] |
| GPIO channel 0 | PA12 | P1[11] |
| GPIO channel 1 | PA10 | P1[12] |
| GPIO channel 2 | PA31 | P1[13] |

Use an oscilloscope for PWM. Measure GPIO outputs with a meter or oscilloscope and apply a defined high or low level when testing inputs.

## Building the Projects

### Windows SDK ENV

1. Open SDK ENV and select HPM SDK 1.13.0.
2. Enable the user application path and select this solution directory.
3. Select `software/usb6in1_converter` with board `hpm5300evk` for the master.
4. Select `software/usb6in1_slave` with board `hpm6e00evk` for the slave.
5. Select build type `flash_xip_debug`, generate the SEGGER projects, then build and flash each board.

Regenerate IDE projects after moving the solution. Existing build directories may contain absolute paths from their original location.

![Master project generation](doc/api/assets/create_project_master.png)
![Slave project generation](doc/api/assets/create_project_slave.png)

### Install Dependencies, Build the EXE and Clean Generated Files

Run the following commands from the desktop application directory, `C_1.13.0_usb6in1_converter\tool\usb6in1_host`.

```powershell
# Install frontend dependencies and the Tauri CLI before the first build or after cleaning dependencies
npm install --include=dev

# Start development mode with hot reload
npm run tauri dev

# Build the frontend and Rust backend to produce only the desktop EXE
npm run tauri build -- --no-bundle

# Clean generated master/slave projects, desktop build caches, logs and node_modules
powershell.exe -NoProfile -ExecutionPolicy Bypass -File ..\clean.ps1 -DropNodeModules
```

The supplied executable is [tool/usb6in1_host/out/usb6in1_host.exe](tool/usb6in1_host/out/usb6in1_host.exe) and can be run directly. Windows requires the WebView2 Runtime.

To build from source, install Node.js/npm, the Rust MSVC toolchain and Visual Studio C++ build tools. The newly built EXE is generated at `tool/usb6in1_host/src-tauri/target/release/usb6in1_host.exe`.

Close the desktop application and development processes before cleaning. The execution policy argument applies only to this PowerShell process. The cleanup script first backs up the EXE at the path above to `tool/usb6in1_host/out`, then removes generated files. Run the dependency installation and EXE build commands again for the next build.

## Desktop Operation and Expected Results

### Device Connection and UART

1. Open the desktop application and connect the device.
2. On the UART page, select the solution's USB CDC COM port and open it using `115200 / 8N1`.
3. Reset the slave. Application logs beginning with `[slave-emu]`, `[can-slave]` and similar prefixes should appear.
4. Send `PING` in text mode with newline appending enabled. Expect `[cfg] PONG`.
5. Keep UART open for SPI mode and CAN parameter synchronization.

Early SDK messages inside the slave's `board_init()` use the board's default console. Subsequent application logs use UART1. Changing the desktop UART baud rate reconfigures master UART2. Slave UART1 currently remains at 115200, so use matching parameters for the two-board tests.

![UART page](doc/api/assets/UART.png)

### SPI

1. Set SCLK to `500000`, CPOL and CPHA to `0`, and bit order to `MSB`. Click Apply.
2. Wait for slave synchronization, enter `11 22 33`, and send it three times.
3. The slave returns the previous frame. The initial response may contain initialization data. Subsequent identical frames should show `OK`.
4. Send `11 22 33`, `AA BB CC`, then `55 66 77`. Each response should match the preceding frame.
5. Test CPOL/CPHA settings `0/0`, `0/1`, `1/0` and `1/1`. Apply and wait for synchronization before each test.
6. Use Continuous Send and Stop to exercise sustained transfers at a verified configuration.

The current `OK/FAIL` comparison uses the current TX and RX data. For changing payloads, check against the previous frame. SCLK accepts 1000 to 32000000 Hz; usable speeds depend on the peer and wiring. The test slave uses MSB-first, 8-bit transfers.

![SPI configuration and transfers](doc/api/assets/SPI.png)

### CAN and CAN FD

1. Select Normal mode, 500k baud rate, disable CAN FD and click Apply Configuration.
2. Wait for slave synchronization and resume. Periodic `STD 0x321` frames should arrive with incrementing data.
3. Enter ID `123`, disable Extended Frame and send `11 22 33 44 55 66 77 88`. Expect an echo with the same ID and data.
4. Enable Extended Frame, enter ID `1ABCDE` and send again. Expect an `EXT` echo with that ID.
5. Test `500k → 1M → 250k → 125k → 500k`. Apply each setting and wait for synchronization before checking the echo.
6. Enable CAN FD, select 500k arbitration and 2M data rate, then apply. Send the following 16 bytes and expect a complete `FD/BRS` echo.

```text
00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F
```

Classic CAN carries up to 8 bytes. CAN FD supports 0 to 8, 12, 16, 20, 24, 32, 48 and 64 bytes. The current application does not automatically pad other FD payload lengths; use the supported lengths for testing.

With UART open, Apply Configuration pauses slave communication, stages master parameters in listen-only mode, verifies the slave's complete new success reply, then restores the target mode and communication. Failure triggers an attempt to restore the previous master settings and synchronize the slave. Recovery failure is reported. With UART closed, only the master is configured; set the peer or external bus accordingly.

Changing the Mode dropdown applies immediately. Baud rate, FD enable and data rate use Apply Configuration. Listen-only testing requires another normal node to acknowledge transmissions. A two-board test with only the slave transmitting may cause retries or bus-off. Receive timestamps are sampled during interrupt handling, include interrupt latency and wrap after approximately 71 minutes.

![CAN and CAN FD transfers](doc/api/assets/CAN.png)

### I2C

1. Scan the bus and find address `0x50`.
2. Select that device, enter register address `01` and write `11 22 33`.
3. Read three bytes from the same register and expect `11 22 33`.

The I2C master runs at 400 kHz. The slave emulates a 256-byte EEPROM in RAM and reinitializes its contents after reset.

![I2C scan and transfers](doc/api/assets/I2C.png)

### PWM

Set and apply each channel's frequency and duty cycle, then check the output with an oscilloscope. Use different settings on the two channels and verify inversion, disable, and 0%/100% duty. The protocol duty step is 1%; high-frequency output resolution also depends on the PWM period count.

![PWM controls](doc/api/assets/PWM.png)

### GPIO

Configure each channel as an output, set high and low levels and measure the corresponding pin. Configure it as an input, apply a defined 3.3 V or GND level, then read or refresh and check the displayed level. Repeat for all three channels.

![GPIO controls](doc/api/assets/GPIO.png)

### Diagnostics and Recovery

The diagnostics page shows UART forwarding and backlog, SPI/I2C error counters, and CAN transfer and drop statistics. Exercise multiple channels and check for continuously increasing errors, timeouts or drops. Test recovery after USB reconnect, device reconnect and master/slave reset.

## Limitations

- Wiring and the test slave target HPM5300EVK RevD and HPM6E00EVK. Other boards require pin and peripheral adaptation.
- UART transmit buffering has a fixed capacity. Sustained input faster than UART output may cause data loss.
- SPI slave echo is delayed by one frame. Long frames and high clock rates require wiring-specific verification.
- I2C bus recovery is currently unavailable. Restore the external bus if a slave holds SDA low.
- GPIO uses USB commands and suits static or low-rate control.

## API

:::{eval-rst}

For the software API, see the `API documentation <../../_static/apps/C_1.13.0_usb6in1_converter/html/index.html>`_ .
:::
