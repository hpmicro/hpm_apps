# Four-Axis EtherCAT BLDC FOC

This HPM6E00 dual-core solution controls four BLDC motors. Core0 handles EtherCAT CiA402, FoE updates and board protection; Core1 runs the real-time FOC and motor feedback processing.

RS485 and QEI encoders and ADC and SDM current feedback are supported. Consult the user guide for hardware combinations and requirements. The default configuration is RS485 with ADC.

Build Core1 first, followed by Core0 with the embedded secondary-core image. This API documentation covers interfaces in `software/common`, `software/core0` and `software/core1`.
