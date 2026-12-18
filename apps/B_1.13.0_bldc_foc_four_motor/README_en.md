# HPM6E_BLDC_FOUR Four-Axis EtherCAT BLDC FOC Solution

## Validation Environment

- **SDK version**: 1.13.0 (sdk_env v1.13.0 + HPM APPS 1.11.1)
- **IDE**: SEGGER Embedded Studio 8.24
- **MCU**: HPM6E00 (HPM6E80IVM1), RISC-V dual-core with integrated EtherCAT ESC
- **Host PC**: PC with TwinCAT (FoE update / CiA402 axis control); HPM Monitor Studio 1.3.1 (online tuning)

## Overview

The HPM6E_BLDC_FOUR solution uses a single HPM6E00 MCU and the FOC motor control library (MCL v2) from the HPM SDK to drive four BLDC motors over EtherCAT. One master can control multiple cascaded slaves, each driving four axes independently.

The software uses a dual-core split: **Core0 is the protocol core**, running the EtherCAT SSC stack, CiA402 axis objects, FoE update, protection monitoring and the optional HPM Monitor agent; **Core1 is the motor core**, running four-axis FOC, encoder calculation and real-time PWM/ADC/SDM drivers. The cores exchange commands and feedback through a three-slot real-time mailbox in 16 KiB of non-cacheable shared memory at 0x012FC000.

The input voltage range is 24V–48V with switching protection thresholds. The PWM carrier is 16 kHz, and the current, velocity and position loops of all four motors run time-division multiplexed in one control interrupt, with a total four-motor FOC execution time of about 28 us.

## Features

- **Dual-core architecture**: Core0 handles EtherCAT/CiA402/protection/OTA, Core1 owns four-axis FOC and real-time peripherals, physically isolating hard-real-time and soft-real-time workloads;
- **Four independent axes**: CiA402 supports CSP and CSV modes with per-axis enable and motion;
- **FoE firmware update**: dual-bank application images with bootuser selection and SHA-256 image-header verification;
- **Dual feedback paths**: position feedback from QEI incremental or RS485 absolute encoders (17-bit single turn), current feedback from on-chip ADC or isolated Sigma-Delta modulator (SDM), both selectable by compile-time macros. Four configurations are released: RS485+ADC, RS485+SDM, QEI+ADC, QEI+SDM; source default is RS485+ADC;
- **Two-level protection**: hardware overcurrent (comparator + PLB AND gate + hardware filter directly into PWM FAULT, us-level) and software monitoring (DC-bus over/under voltage, board overtemperature, 10 ms sampling confirmed over 100 consecutive samples). Faults are isolated per axis, with single-axis or four-axis shutdown configurable;
- **Four-PWM hardware synchronization**: master PWM (PWM0) CMP23 is distributed via TRGO7 to the reload inputs of the slave PWMs; carrier phase step is set by a single compile-time macro;
- **HPM Monitor online tuning**: Core0 agent reads/writes Core1 motor parameters for online viewing and modification of PID and other variables.

## Hardware

The four-axis control board is built around the HPM6E80IVM1 and integrates four three-phase inverter bridges, current sensing, encoder interfaces, EtherCAT communication and protection circuitry. Main board interfaces:

![Board interfaces](doc/api/assets/board_interfaces.png)

Main interfaces: 24V/48V power input, ECAT IN/OUT (RJ45 cascade), four motor U/V/W terminals, four RS485 encoder ports, QEI single-ended/differential ports, SDM ports, USB/UART, JTAG and DEBUG. Connect all four motors and encoders before power-on (encoders 0–3 map to motors 1–4); initialization performs current midpoint calibration and rotor alignment.

See `hardware/` and `doc/HPM6E80FourAxisMotor方案硬件参考设计V1.0.pdf` for schematics and production files.

## Software

### Project Structure

```text
bldc_foc_four_motor/
├── doc/           System design, user guide and Doxygen configuration
├── hardware/      Schematics, project files and production data
├── software/
│   ├── bootuser/  Secondary bootloader: dual-bank check and selection
│   ├── common/    Dual-core shared-memory IPC and common feature config
│   ├── core0/     Protocol core: EtherCAT/CiA402/FoE/protection/Monitor
│   └── core1/     Motor core: four-axis FOC and real-time drivers
└── tool/          OTA packaging, build helpers and host tools
```

![Project structure](doc/api/assets/project_structure.png)

![software directory structure](doc/api/assets/software_structure.png)

### Build Order

The application uses the shared repository component in `middleware/hpm_monitor` and the board files in `boards/hpm6e00evk_motor_four`. For command-line builds, select SDK 1.13.0 using `HPM_SDK_BASE` or `--sdk-base`.

Build **Core1** first to generate `sec_core_img.c` for embedding into the Core0 project, then build **Core0**. The Core0 `app.yaml` declares the Core1 project via `linked_project` with build type `sec_core_img`.

### Key Configuration

| Feature | Location | Description |
| --- | --- | --- |
| Motor / profile parameters | `software/core1/motor/control/bldc_foc.h` | `BLDC_FOC_MOTOR_PROFILE` selects WILDFIRE or SH60_RS485 |
| Current feedback frontend | `software/common/config/motor_current_config.h` | `MOTOR_CURRENT_FEEDBACK_SELECTED` selects ADC or SDM |
| SDM control tick | same file | `MOTOR_SDM_CONTROL_IRQ_ENABLE`: 0 = in PWM ISR (source default), 1 = in SDM-ready ISR (used by delivered `rs485_sdm.bin`) |
| Feature switches | `software/common/config/feature_config.h` | PWM sync, HPM Monitor, board health acquisition, etc. |
| Protection parameters | `software/core0/protection/protection_config.h` | Overcurrent reference, DC-bus over/under-voltage and overtemperature thresholds |

All four FOC loops run time-division multiplexed in one control interrupt. The ADC configuration uses a single ADC3 interrupt for all four axes; the SDM configuration selects the PWM interrupt or the SDM-ready interrupt through `MOTOR_SDM_CONTROL_IRQ_ENABLE`, with the PWM interrupt still providing the deadline fallback. Missing, duplicate or overdue samples on an active axis enter that axis's protection; a blocked faulty axis does not stall the healthy axes.

## Getting Started

### Preparation

1. Install SDK 1.13.0 / HPM APPS 1.11.1 and SEGGER Embedded Studio;
2. Use a 24V DC supply (3A or more recommended) and connect all four motors and encoders as shown in the board diagram;
3. Copy the ESI file `tool/templates/TwinCAT/ESI/ECAT_FOE_CIA402_MOTOR_FOUR.xml` into the TwinCAT configuration folder (`<TwinCAT>\3.1\Config\Io\EtherCAT`);
4. Prepare a TwinCAT PC, Ethernet cable, J-Link debugger and Type-C cable.

### Initial Programming and FoE Update

Program the bootuser through J-Link/USB/UART on first use. Build Core1 and then the Core0 Flash/XIP image in ES, copy the generated `demo.bin` into `tool/ota_pack_tool/`, and run:

```powershell
cd tool\ota_pack_tool
python pack_ota.py 4 demo.bin update_sign.bin
```

In TwinCAT, scan the device, update the EEPROM, then download `update_sign.bin` via FoE (file name must be `app`, password `87654321`). See `tool/ota_pack_tool/README.md` for packaging details.

### CiA402 Axis Control

After scanning, four CiA402 axes (Axis 0–3) are detected. Set the CSV/CSP operating mode, link NC axes to devices, configure DC synchronization (Sync0 = 1 ms, matching the NC Task cycle), activate the configuration, then enable the axes and set position/velocity targets. Firmware-internal position uses user units (10000 units per motor revolution) and velocity is in r/s; the units shown in TwinCAT are scaled by the NC axis parameters.

![Set four-axis operating mode](doc/api/assets/twincat_cia402_modes.png)

![Enable motor control](doc/api/assets/twincat_axis_enable.png)

### HPM Monitor Online Tuning

HPM Monitor is enabled by default (`FEATURE_HPM_MONITOR`) and communicates over USB0 CDC; change `CONFIG_MONITOR_INTERFACE` in `core0/CMakeLists.txt` to `uart` for serial communication. Open HPM Monitor Studio, add a global variable (for example the Q-axis current-loop KP of motor 0: `monitor_currentq_pid_kp[0]`, indices 0–3 for motor0–motor3), enter a new value and press Enter to apply.

![HPM Monitor parameters](doc/api/assets/hpm_monitor_parameters.png)

### Host Tools

`tool/host_pc/` provides a Python host application (CLI + GUI) with multiple backends: `soem` (PC as master via pysoem, requires administrator rights and TwinCAT stopped), `master`/`master-serial`/`master-udp` (via an MCU master), `master-sim` (offline simulation), and legacy `ads`/`amstcp` (for comparison with the TwinCAT NC environment). Sessions start disconnected and read-only; write operations require explicit arming. See `tool/host_pc/README.md`.

## Directory Layout

| Directory | Contents |
| --- | --- |
| `doc/` | System design V1.1, user guide V1.1, XPI_PORT_SEL configuration, hardware reference PDF, Doxygen configuration and image assets |
| `hardware/` | Schematics (00), project files (01), production BOM/pick-and-place/process files (02), libraries (03) |
| `software/` | Four projects: bootuser, common, core0, core1, plus shared sources |
| `tool/` | OTA packaging (ota_pack_tool), build helpers (build), host PC (host_pc), MCU master (ecat_master), TwinCAT templates and self-test scripts |

## Reference Documents

- `doc/HPM6E_BLDC_FOUR方案系统设计V1.1.pdf`: overall architecture, hardware design, software layering and dual-core IPC
- `doc/HPM6E_BLDC_FOUR方案使用说明V1.1.pdf`: wiring, step-by-step FoE/CiA402/HPM Monitor procedures and parameter configuration
- `doc/HPM6E_BLDC_FOUR方案XPI_PORT_SEL配置说明.pdf`: OTP XPI_PORT_SEL configuration for external Flash interface selection
- `doc/HPM6E80FourAxisMotor方案硬件参考设计V1.0.pdf`: hardware reference design

## API

:::{eval-rst}

For the software API, see the `solution API documentation <../../_static/apps/B_1.13.0_bldc_foc_four_motor/html/index.html>`_ .
:::
