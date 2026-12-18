# One-Control-Four ESC Solution

## Verified Environment

- **SDK version**: 1.13.0
- **IDE**: SEGGER Embedded Studio 8.28

## Overview

This solution is a one-control-four ESC (Electronic Speed Controller) solution built on the Shanghai HPMicro HPM5100 series high-performance 32-bit RISC-V MCU. It fully leverages the core advantages of the HPM5100 series in computing power, analog front-end, DMA architecture, and synchronous control, redefining the hardware/software architecture of a one-control-four ESC at the chip level. A single MCU is used to control four motors. The four motor control channels are mutually independent, use a 90 kHz carrier, and implement sensorless six-step commutation control via back-EMF zero-crossing detection. The system block diagram is shown below.

![system block diagram](doc/api/assets/sys_diagram.png)

Features:
1. Supports 300,000 electrical revolutions per minute
2. Supports 4-channel brushless DC motor control, with each channel mutually independent
3. Supports 4-channel DSHOT signal reception, fully hardware-operated with no CPU involvement
4. Supports bus current sensing and over-current protection

## Example Description
### Hardware
The hardware for this solution is [OneControlFourSSCRevC](hardware/OneControlFourSSCRevC.pdf), as shown below.
![hardware](doc/api/assets/hardware.png)

| No. | Part | Description |
| --- | ---      | --- |
| 1   | JSM6288Q | Pre-driver chip |
| 2   | SMCJ28A  | Reverse-connection protection diode |
| 3   | JW5116FESOP#TRPBF  | DCDC chip, 24 V to 12 V |
| 4   | DB2ER-5.08-2P      | 24 V input terminal |
| 5   | INA139NA/3K | Current-sense amplifier |
| 6   | HoLSX2512-6W-0.2mR-1% | 2 mΩ resistor, bus current sampling |
| 7   | HYG009N04LS1C2  | MOSFET |
| 8   | KF2EDGR-3.81-3P | CAN interface |
| 9   | TJA1042T/3/1J | CAN transceiver |
| 10  | TMI3253S | DCDC chip, 12 V to 5 V |
| 11  | ZX-SH1.0-8PLT | 1.0 mm-pitch connector to the flight controller |
| 12  | 4-pin 2.54 header | cJTAG interface |
| 13  | HPM5151IN81 | HPMicro MCU |
| 14  | Resistor sampling | Motor terminal voltage sampling, 12 channels in total |
| 15  | TLV75733PDYDR | LDO chip, 5 V to 3.3 V |
| 16  | USB_Type-C | USB interface |
| 17  | SY8089A1AAC | DCDC chip, 5 V to 1.2 V |
| 18  | REF3033AIDBZR | 3.3 V reference chip |
| 19  | TPS7A2033PDBVR | LDO chip, 5 V to 3.3 V, for analog power supply |
| 20  | CH340E | UART-to-USB interface |
| 21  | USB_Type-C | USB-to-serial |
| 22  | Tactile switch | Reset |
| 23  | DIP switch | MCU mode setting |


### Software

#### Software Architecture
1. All software code is under the `software` directory.
    - `inc` is the header file directory, containing all header files.
    - `src` is the source file directory, containing all source code.
2. Bare-metal operation for faster response.
    - `main.c` is the main program, containing peripheral initialization, DSHOT message parsing, motor start/stop control, and over-current protection.
    - `esc_adc.c` is the ADC handler, the motor control loop.
    - `esc_dshot.c` is the DSHOT reception program.
    - `esc_speed.c` is the speed control program. Speed control is disabled by default and can be called as needed.
    - `esc_pwm.c` handles PWM peripheral control and ADC sampling trigger settings, etc.
    - `over_zero.c` is the zero-crossing detection algorithm.

#### Main Software Functional Design
1. Peripheral initialization and main loop functionality, mainly performing peripheral initialization, DSHOT data parsing, and over-current protection, etc.
![main block](doc/api/assets/main_block.png)
2. Motor control. In this solution, the control of each motor is mutually independent, and the control algorithm runs inside the ADC interrupt. The PWM frequency is 90 kHz with a 1 µs phase interval.
3. DSHOT reception. This solution uses SPI to receive DSHOT data, supports DSHOT600, and uses DMA throughout the entire process with no CPU involvement.

For detailed hardware/software design details, refer to [HPM5100 Series One-Control-Four ESC Solution Reference Design V1.0](doc/HPM5100系列一拖四电调方案参考设计V1.0.pdf).

### Generating the Project
#### Generating the Project via GUI
- Generate a Segger project via the HPM SDK Project Generator.
![generate_project](doc/api/assets/generate_project.png)
Select board `hpm5100_one_control_four_esc`, and select application `one_control_four_esc`.

#### JTAG Connection
- This solution uses the cJTAG interface, which requires only 4 wires: 3.3V, TMS, TCK, and GND. The board has a connector; connect the wires in the correct order.

#### Flashing
To flash using cJTAG, set the project to JTAG and select cJTAG within the JTAG item.
Click Project and select Options. ![Options](doc/api/assets/options.png)

Select J-Link in the Debugger section. ![J-Link](doc/api/assets/jlink.png)

Select cJTAG in the J-Link section. ![cJTAG](doc/api/assets/cjtag.png) Click OK and press F5 to flash.

### Example Testing

- Physical test image ![test](doc/api/assets/test.png)
The motors in the image are 2812 900KV motors, and the flight controller is a SpeedBee F405 V5. Any motors and flight controller can be chosen as long as they are within the control range. Connect the motors as shown in the image, supply 24 V to the orange power connector, and connect the main controller to the PC via USB.

- Open the Betaflight [web page](https://app.betaflight.com/)
On first power-up, the following screen appears. ![betaflight](doc/api/assets/betaflight.png)
Select to display all serial devices, close this interface, and then connect the device.

- Control interface ![control](doc/api/assets/control.png)
Control is done through the Betaflight [web page](https://app.betaflight.com/) interface. Select "I have understood the risks". At this point, you can drive any motor by adjusting the motor throttle. Note: Never attach propellers.

## API

:::{eval-rst}

For the software API, see the `API documentation <../../_static/apps/B_1.13.0_one_control_four_esc/html/index.html>`_ .
:::
