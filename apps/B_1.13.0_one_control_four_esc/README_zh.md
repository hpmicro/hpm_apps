# 一拖四电调方案

## 验证环境

- **SDK版本**：1.13.0
- **IDE**：SEGGER Embedded Studio 8.28

## 概述

本方案是基于上海先楫半导体 HPM5100 系列高性能 32 位 RISC V MCU 打造的一拖四电调方案。本方案充分释放 HPM5100 系列在算力、模拟前端、DMA 架构、同步控制上的核心优势，以芯片级能力重新定义一拖四电调软硬件架构，只使用一颗MCU控制四路电机。四路电机控制相互独立，90KHz载波，采用反电势过零检测方法实现无感六步换相控制。系统框图如下所示。

![system block diagram](doc/api/assets/sys_diagram.png)

特点：
1. 支持每分钟30万转电角度
2. 支持4路无刷直流电机控制，各路相互独立
3. 支持4路DSHOT信号接收，纯硬件操作，无需CPU参与
4. 支持母线电流检测，过流保护

## 例程说明
### 硬件 
本方案硬件为[OneControlFourSSCRevC](hardware/OneControlFourSSCRevC.pdf)，如下图所示。
![hardware](doc/api/assets/hardware.png)

| 编号 | 器件 | 描述 |
| --- | ---      | --- |
| 1   | JSM6288Q | 预驱芯片 |
| 2   | SMCJ28A  | 防接反二极管 |
| 3   | JW5116FESOP#TRPBF  | DCDC芯片，24V转12V |
| 4   | DB2ER-5.08-2P      | 24V输入端子 |
| 5   | INA139NA/3K | 电流感应放大器 |
| 6   | HoLSX2512-6W-0.2mR-1% | 2mΩ电阻，母线电流采样 |
| 7   | HYG009N04LS1C2  | MOS管 |
| 8   | KF2EDGR-3.81-3P | CAN接口 |
| 9   | TJA1042T/3/1J | CAN收发器 |
| 10  | TMI3253S | DCDC芯片，12V转5V |
| 11  | ZX-SH1.0-8PLT | 与飞控连接的1.0mm间距接插件 |
| 12  | 4pin2.54插排 | cJTAG接口 |
| 13  | HPM5151IN81 | HPMicro MCU |
| 14  | 电阻采样 | 电机端电压采样，共12路 |
| 15  | TLV75733PDYDR | LDO芯片，5V转3.3V |
| 16  | USB_Type-C | USB接口 |
| 17  | SY8089A1AAC | DCDC芯片，5V转1.2V |
| 18  | REF3033AIDBZR | 3.3V基准芯片 |
| 19  | TPS7A2033PDBVR | LDO芯片，5V转3.3V,给模拟供电 |
| 20  | CH340E | 串口转USB接口 |
| 21  | USB_Type-C | USB转串口 |
| 22  | 轻触开关 | 复位 |
| 23  | 拨码开关 | 设置MCU模式 |


### 软件

#### 软件架构
1. 软件代码均在software目录下。
    - inc 为头文件目录，包含所有头文件。
    - src 为源文件目录，包含所有源代码。
2. 裸机运行，更快响应。
    - main.c 为主程序，包含初始化外设，解析DSHOT信息，启停电机控制，过流保护。
    - esc_adc.c 为ADC处理程序，电机控制环路。
    - esc_dshot.c 为dshot接收程序。
    - esc_speed.c 为速度控制程序，默认不使用速度控制，可自行调用。
    - esc_pwm.c 为PWM外设控制及触发ADC采样设置等。
    - over_zero.c 为过零检测算法。

#### 主要软件功能设计
1. 外设初始化及主循环功能，主要进行各个外设初始化、dshot数据解析及过流保护等。
![main block](doc/api/assets/main_block.png)
2. 电机控制，本方案各个电机控制相互独立，均在ADC中断内进行控制算法。PWM频率90KHz，且相位差1us的间隔。
3. DSHOT接收，本方案使用SPI接收DSHOT数据，支持DSHOT600，全程使用DMA操作，无需CPU参与。

软硬件设计具体细节参考[HPM5100系列一拖四电调方案参考设计V1.0](doc/HPM5100系列一拖四电调方案参考设计V1.0.pdf)

### 生成工程
#### 使用GUI生成工程
- 通过HPM SDK Project Generator生成segger工程
![generate_project](doc/api/assets/generate_project.png)
board选择hpm5100_one_control_four_esc, 应用选择one_control_four_esc。
#### JTAG连接
- 本方案使用cJTAG接口，只使用4根线即可，分别是3.3V TMS TCK GND，板子上有接口，按线序连接即可。
#### 烧录
使用cJTAG烧录，需要设置工程为JTAG,并在JTAG条目内选择cJTAG。
点击Project选择Options![Options](doc/api/assets/options.png)

Debugger内选择J-Link![J-Link](doc/api/assets/jlink.png)

J-Link内选择cJTAG![cJTAG](doc/api/assets/cjtag.png) 选择OK 按F5进行烧录

### 例程测试

- 实物测试图![test](doc/api/assets/test.png)
图中电机为2812 900KV电机，飞控使用speedbee F405 V5，可任意选择电机和飞控，在控制范围内即可。按图连接好电机，并给橘黄色电源接口供电24V，主控通过USB连接到PC机。

- 打开Betaflight[网页](https://app.betaflight.com/)
首次上电会出现![betaflight](doc/api/assets/betaflight.png)
选择显示所有串口设备，关闭该界面后，连接设备。

- 控制界面![control](doc/api/assets/control.png)
控制使用Betaflight[网页](https://app.betaflight.com/)界面，选中‘我已了解风险’，此时可通过调节电机油门可以控制任意电机动作。注意一定不能带桨。

## API

:::{eval-rst}

关于软件 API，请查看 `方案 API 文档 <../../_static/apps/B_1.13.0_one_control_four_esc/html/index.html>`_ 。
:::
