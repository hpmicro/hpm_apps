# 四轴 EtherCAT BLDC FOC

本方案使用 HPM6E00 双核控制四轴 BLDC 电机。Core0 负责 EtherCAT CiA402、FoE 升级和板级保护；Core1 负责实时 FOC 和电机反馈处理。

方案支持 RS485、QEI 编码器及 ADC、SDM 电流采样，具体组合和硬件条件请参阅方案使用说明。默认配置为 RS485 编码器和 ADC 电流采样。

编译时先构建 Core1，再构建包含从核镜像的 Core0。本 API 文档涵盖 `software/common`、`software/core0` 和 `software/core1` 中的接口。
