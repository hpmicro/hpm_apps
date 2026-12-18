# EtherCAT 主站

## 验证环境

- **SDK版本**：1.13.0
- **IDE**：SEGGER Embedded Studio 8.24

## 概述

本节主要基于开源 ethercat 主站 [CherryECAT](https://github.com/cherry-embedded/CherryECAT)，演示在先楫 MCU 上运行 ethercat 主站功能。上游 API 文档见 [CherryECAT API](https://cherryecat.readthedocs.io/zh-cn/latest/api.html)。

## 特性

- ~ 4K ram，~40K flash（24K + 16K shell cmd, including log）
- 异步队列式传输（一次传输可以携带多个 datagram）
- 零拷贝技术：直接使用 enet tx/rx buffer 填充和解析 ethercat 数据
- 支持热插拔
	- 自动扫描总线
	- 拓扑结构发生变化时自动更新 Slave 信息
- 支持自动监控 Slave 状态
- 支持分布式时钟
- 支持 CANopen over EtherCAT (COE)
- 支持 File over EtherCAT(FOE)
- 支持 Ethernet over EtherCAT(EOE)
- 支持 Slave SII 读写
- 支持 Slave 寄存器读写
- 支持多主站
- **最小 PDO cyclic time < 40 us (实际数值受主站硬件和从站硬件影响)**
- **DC 抖动 < 3us (实际数值受主站硬件和从站硬件影响)**
- 支持 ethercat 命令行交互，参考 IgH

下图展示 dc 抖动 < 3us （hpm6800evk + flash_xip）:
![ethercat](doc/api/assets/ethercat_dc.png)

## 运行现象

默认 demo 使用命令行来操作 ethercat 从站的功能。

![ethercat](doc/api/assets/ethercat.png)
![ethercat](doc/api/assets/ethercat1.png)
![ethercat](doc/api/assets/ethercat2.png)
![ethercat](doc/api/assets/ethercat3.png)
![ethercat](doc/api/assets/ethercat4.png)
![ethercat](doc/api/assets/ethercat5.png)
![ethercat](doc/api/assets/ethercat6.png)
![ethercat](doc/api/assets/ethercat7.png)

### HPMicro IO 示例

示例支持 HPM IO 从站（VID ``0x0048504D``，PID ``0x00000001`` / ``0x00000002`` / ``0x00000005``）。命令如下：

```
    ethercat start 1000
    ethercat pdo_read -p 0
    ethercat stop
```

HPMicro demo 的 ``ec_pdo_callback`` 在 IO 从站处于 OP 时，将 32 位输入值复制到输出，

核心处理如下：

```
    uint32_t value = EC_READ_U32(input);
    EC_WRITE_U32(output, value);
```

如果需要测试固定输出，可将 IO 分支的上述处理替换为：

```
    EC_WRITE_U32(output, 0x00000001U);
```

重新编译运行后，通过 ``ethercat pdo_read -p 0`` 查看输出区，固定值 1 的字节序列为
``01 00 00 00``。``output`` 为主站发送给从站的数据，``input`` 为从站返回给主站的数据。

### HPMicro CIA402 电机示例

示例支持 HPM CIA402 从站（VID ``0x0048504D``，PID ``0x00000003`` / ``0x00000004``），支持 CSV / CSP。

- ``motor_control -p <idx> <0|1>``：关闭或使能电机。命令仅更新 enable 变量。回调在 disable 时直接发送 Disable voltage；enable 时才按状态字依次发送 Shutdown、Switch on、Enable operation，遇到 Fault 时发送一次 Fault reset。关闭时保留速度和位置指令。
- ``speed_control -p <idx> <value>``：设置 CSV 目标速度（0x60FF），支持有符号 32 位整数。
- ``position_control -p <idx> <value>``：设置 CSP 绝对目标位置（0x607A），支持有符号 32 位整数。

HPMicro demo 的 ``ec_pdo_callback`` 里面负责 CIA402 的运行和停止，以及速度，位置更新。

在使用 CSV / CSP 时，需要在 preop 模式下设置 ``0x6060`` 工作模式，8 表示 CSV，9 表示 CSP。使用 ``coe_write`` 写入。完成命令如下：

CSV 示例（``0x6060 = 9``，``ethercat start`` 的模式参数为 2）：

```
    ethercat coe_write -p 0 6060 00 09
    ethercat start 1000 2
    ethercat coe_read -p 0 6061 00
    motor_control -p 0 1
    speed_control -p 0 100
    ethercat pdo_read -p 0
    speed_control -p 0 0
    motor_control -p 0 0
    ethercat stop
```

读取的 ``0x6061`` 应为 ``09``。``speed_control`` 设置目标速度，不能代替 ``0x6060`` 的模式设置。

CSP 示例（``0x6060 = 8``，``ethercat start`` 的模式参数为 1）：

```
    ethercat coe_write -p 0 6060 00 08
    ethercat start 1000 1
    ethercat coe_read -p 0 6061 00
    motor_control -p 0 1
    position_control -p 0 1000
    ethercat pdo_read -p 0
    motor_control -p 0 0
    ethercat stop
```

读取的 ``0x6061`` 应为 ``08``。切换模式前先关闭电机并执行 ``ethercat stop``，
回到 PREOP 后重新写入 ``0x6060``，再使用对应的模式参数启动通信。

## API

:::{eval-rst}

关于软件 API，请查看 `方案 API 文档 <../../_static/apps/C_1.13.0_ethercat_master/html/index.html>`_ 。
:::
