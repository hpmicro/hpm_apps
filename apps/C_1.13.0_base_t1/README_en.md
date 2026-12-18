# HPM6EBASET1

## Verified Environment

- **SDK version**: HPM SDK 1.13.0.
- **IDE**: SEGGER Embedded Studio 8.16.

## Overview

The HPM series MCU is a high-performance real-time RISC-V microcontroller from Shanghai HPM Semiconductor Technology Co., Ltd., delivering exceptional computing power and efficient control for industrial automation and edge computing applications.

The HPM6E00 series microcontrollers feature a built-in EtherCAT Slave Controller (ESC) with three ports P0, P1, P2 for EtherCAT communication, where P0 serves as the EtherCAT input port.

The HPM6EBASET1 board integrates 6 PHY chips with 6 corresponding Ethernet ports (3 on the left, 3 on the right). The 3 left ports are standard 100Base-TX PHY (JL1111). The 3 right ports are T1 PHY (2x JL3105AR + 1x YT8010a). Each ESC port can independently select TX or T1 mode via the compile-time macro `BOARD_PORTx_USE_T1`:

| ESC Port | TX PHY (Left) | T1 PHY (Right) |
| -------- | ------------- | -------------- |
| P0       | JL1111        | JL3105AR       |
| P1       | JL1111        | JL3105AR       |
| P2       | JL1111        | YT8010A        |

## File Structure

```
C_1.13.0_base_t1 ----------------------->main directory
  ├─README_zh.md ----------------------->Chinese documentation
  ├─README_en.md ----------------------->English documentation
  └─software ---------------------------->software
      ├─apps ---------------------------->application examples
      |  └─ecat_io ---------------------->ESC IO control example
      └─drivers ------------------------->drivers
          ├─inc ------------------------->driver header files
          └─src ------------------------->driver source files
```

### Hardware Structure

The HPM6EBASET1 board provides the following hardware resources:

- 6 PHYs for 3 EtherCAT ports, each selectable between TX or T1 mode via compile-time macro
  - 3x JL1111 100Base-TX PHY (left), connected to ESC P0/P1/P2 in TX mode
  - 3x T1 PHY (right): P0/P1: JL3105AR, P2: YT8010a, connected to ESC P0/P1/P2 in T1 mode
- UART debug serial port
- On-board LED indicators
- USB interface

HPM6EBASET1 Hardware Schematic: [HPM6EBASET1](hardware/HPM6EBASET1.pdf)

HPM6EBASET1 Hardware Introduction: [HPM6EBASET1 User Guide](doc/HPM6E00BASET1_UG.md)

### Software Structure

The software directory contains apps and drivers. The drivers directory includes header files (inc) and source files (src). The apps directory contains ECAT IO control examples.

## Test Example

### ESC-based IO Control (ecat_io)

#### Overview

In this example, the three EtherCAT ports P0, P1, P2 are configured for 'YYY'-type communication to control IO through the ESC functionality.

#### Device Connection

- Connect PC USB to the DEBUG Type-C interface (J3)
- Connect the debugger to the JTAG interface (J1)
- Connect the Ethernet cables. Use the master/slave DIP switches (SW9, SW10, SW11) to configure the T1 PHYs. Typically, set the upstream port to master and the downstream ports to slave.
  ![connection diagram](doc/api/assets/ecat_io_yyy.jpg)

#### Port Settings

- Serial port baud rate: ``115200bps``, ``1 stop bit``, ``no parity``

#### Creating the Project

- For Windows project setup, see the [HPM EVK Software Development Kit guide](https://kb.hpmicro.com/2026/06/01/evk_userguidehpm-evk-%e8%bd%af%e4%bb%b6%e5%bc%80%e5%8f%91%e5%a5%97%e4%bb%b6/).

  Set the custom board path to `hpm_apps/boards` and select `hpm6e00baset1`. In **Applications**, select `C_1.13.0_base_t1/software/apps/ecat_io`.
- Follow the SSC code generation and configuration steps in the [HPM SDK `ecat_io` example](https://hpm-sdk.readthedocs.io/en/latest/samples/ethercat/ecat_io/README_en.html).

  - This example selects three PHYs out of six for three-port ESC I/O. Use the configuration files supplied with this example, including the XML and XLSX files.
  - Install this example's `SSC/ESI/ECAT_IO.xml` in `TwinCAT\3.1\Config\Io\EtherCAT`.
- Select the PHY for each ESC port using `BOARD_PORTx_USE_T1`. Set it to `0` for TX or `1` for T1. Build and flash the firmware that matches each board's wiring.

  On the rightmost board in the diagram, connect P0 to the PC through its RJ45 port and set `BOARD_PORT0_USE_T1=0`. Connect P1 to the next board through T1 and set `BOARD_PORT1_USE_T1=1`. Apply the same settings according to the wiring of the other ports and boards.

#### Expected Output

When the project runs correctly, the serial terminal will display the following information (example output from the right-side board):

```
==============================
 hpm6e00_base_t1 clock summary
==============================
cpu0:            500000000Hz
cpu1:            600000000Hz
...


----------------------------------------------------------------------
$$\   $$\ $$$$$$$\  $$\      $$\ $$\
$$ |  $$ |$$  __$$\ $$$\    $$$ |\__|
$$ |  $$ |$$ |  $$ |$$$$\  $$$$ |$$\  $$$$$$$\  $$$$$$\   $$$$$$\
$$$$$$$$ |$$$$$$$  |$$\$$\$$ $$ |$$ |$$  _____|$$  __$$\ $$  __$$\
$$  __$$ |$$  ____/ $$ \$$$  $$ |$$ |$$ /      $$ |  \__|$$ /  $$ |
$$ |  $$ |$$ |      $$ |\$  /$$ |$$ |$$ |      $$ |      $$ |  $$ |
$$ |  $$ |$$ |      $$ | \_/ $$ |$$ |\$$$$$$$\ $$ |      \$$$$$$  |
\__|  \__|\__|      \__|     \__|\__| \_______|\__|       \______/
----------------------------------------------------------------------
ecat_io
port0 -> TX
port1 -> T1
port2 -> T1

EEPROM loading successful, no checksum error.
```

Using TwinCAT to control the onboard EtherCAT, the following can be observed:
![ping diagram](doc/api/assets/ecat_io.png)
Box1, Box2, and Box3 represent the devices connected to P0, P1, and P2, respectively. All three devices are in the OP state. Each device's InputCounter shows the state of KEY A and KEY B in real time. Change OutputCounter in TwinCAT to update LEDs 22 and 23.

## API

:::{eval-rst}

See the `6EBase-T1 API documentation <../../_static/apps/C_1.13.0_base_t1/html/index.html>`_ for the software interfaces.
:::
