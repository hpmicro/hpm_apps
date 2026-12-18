.. _hpm5100evk:

HPM5100EVK
==========

Overview
--------

The HPM5100EVK provides a series of interfaces for the characteristic peripherals of the HPM5100 series microcontrollers, including a standard motor control interface, an operational amplifier interface, and an RS485/422 interface. HPM5100EVK also integrates IO expansion interfaces, which connect most of the IOs of the HPM5100 MCU for users to freely evaluate. HPM5100EVK expands NOR Flash storage for MCU and integrates an on-board debugger.

.. TODO: add board image
.. .. image:: doc/hpm5100evk.png
..    :alt: hpm5100evk

DIP Switch
----------

.. list-table::
   :header-rows: 1

   * - bit[2:1]
     - Description
   * - OFF, OFF
     - Boot from Quad SPI NOR flash
   * - OFF, ON
     - Serial boot
   * - ON, OFF
     - ISP

.. _hpm5100evk_buttons:

Button
------

.. list-table::
   :header-rows: 1

   * - Name
     - FUNCTIONS
   * - PY07 (WKUP)
     - WAKE UP Button
   * - PA15 (USER KEY)
     - USER KEY
   * - RESET
     - Reset Button

.. _hpm5100evk_pins:

Pin Description
---------------

- UART0 Pin:

  The UART0 is used for core0 debug console:

.. list-table::
   :header-rows: 1

   * - Function
     - Pin
   * - UART0.TX
     - PA00
   * - UART0.RX
     - PA01

- UART2 Pin:

  The UART2 is used for some functional testing using UART:

.. list-table::
   :header-rows: 1

   * - Function
     - Pin
     - Position
   * - UART2.TX
     - PY07
     - P1[8]
   * - UART2.RX
     - PY06
     - P1[10]

- SPI Pin:

.. list-table::
   :header-rows: 1

   * - Function
     - Pin
     - Position
   * - SPI3.CSN
     - PC06
     - P1[24]
   * - SPI3.SCLK
     - PC10
     - P1[23]
   * - SPI3.MISO
     - PC15
     - P1[21]
   * - SPI3.MOSI
     - PC13
     - P1[19]

- I2C Pin:

.. list-table::
   :header-rows: 1

   * - Function
     - Pin
     - Position
   * - I2C0.SCL
     - PY01
     - P1[28]
   * - I2C0.SDA
     - PY00
     - P1[27]
   * - I2C1.SCL
     - PY03
     - P1[5]
   * - I2C1.SDA
     - PY02
     - P1[3]

- CAN Pin:

.. list-table::
   :header-rows: 1

   * - Function
     - Position
   * - CAN_H
     - J9[1]
   * - CAN_L
     - J9[3]

- ACMP Pin:

.. list-table::
   :header-rows: 1

   * - Function
     - Pin
     - Position
   * - ACMP0.CH0.INN1
     - PC00
     - P1[32]

- GPTMR Pin:

.. list-table::
   :header-rows: 1

   * - Function
     - Pin
     - Position
     - Remark
   * - GPTMR0.CAPT_0
     - PC10
     - P1[23]
     -
   * - GPTMR0.COMP_0
     - PC15
     - P1[21]
     -
   * - GPTMR0.COMP_1
     - PC13
     - P1[19]
     -
   * - GPTMR0.COMP_3
     - PC11
     - P1[7]
     -

- ADC Pin:

.. list-table::
   :header-rows: 1

   * - Function
     - Pin
     - Position
   * - ADC16 Input
     - PC05
     - P1[18]

- I2S Pin:

.. list-table::
   :header-rows: 1

   * - Function
     - Pin
   * - I2S0.BCLK
     - PB09
   * - I2S0.FCLK
     - PB10
   * - I2S0.MCLK
     - PB04
   * - I2S0.RXD_3
     - PB08
   * - I2S0.TXD_0
     - PB00

- PWM Pin:

.. list-table::
   :header-rows: 1

   * - Function
     - Position
   * - PWM3.P0
     - J7[7]
   * - PWM3.P1
     - J7[6]

- OPAMP Pin (J11):

.. list-table::
   :header-rows: 1

   * - Function
     - Position
   * - OPA3.INP1 (PB03)
     - J11[1]
   * - OPA3.OUT0 (PC09)
     - J11[2]
   * - OPA3/OPA2/OPA1.INP (PB07)
     - J11[3]
   * - OPA3/OPA2/OPA1.OUT (PC00)
     - J11[4]

.. _motor_pin:

- Motor Pin:

  The motor control interface uses the J7 connector (Conn_02x10). Pin assignments are as follows:

.. list-table::
   :header-rows: 1

   * - Function
     - J7 Pin
     - MCU Pin
   * - PWM_UH
     - J7[7]
     - PA16 (PWM3.P0)
   * - PWM_UL
     - J7[6]
     - PA17 (PWM3.P1)
   * - PWM_VH
     - J7[9]
     - PA30 (PWM3.P6)
   * - PWM_VL
     - J7[8]
     - PA31 (PWM3.P7)
   * - PWM_WH
     - J7[11]
     - PA28 (PWM3.P4)
   * - PWM_WL
     - J7[10]
     - PA29 (PWM3.P5)
   * - ADC_IU
     - J7[12]
     - PB11 (ADC3.IN11)
   * - ADC_IV
     - J7[14]
     - PB12 (ADC2.IN09)
   * - ADC_IW
     - J7[13]
     - PA24 (ADC1.IN12)
   * - GND
     - J7[15]
     -
   * - +5V
     - J7[19]
     -
