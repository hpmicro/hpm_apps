# HPM6EBASET1

## 验证环境

- **SDK 版本**: HPM SDK 1.13.0。
- **IDE**: SEGGER Embedded Studio 8.16.

## 概述

HPM 系列 MCU 是来自上海先楫半导体科技有限公司的高性能实时 RISC-V 微控制器，为工业自动化及边缘计算应用提供了极大的算力、高效的控制能力。

HPM6E00 系列微控制器内置一个 EtherCAT 从站控制器 (ESC)，每个 ESC 存在三个端口 P0，P1，P2 用于 EtherCAT 通信，其中 P0 口为 EtherCAT 输入口。

HPM6EBASET1 板载 6 个 PHY 芯片，对应 6 个网口（左 3 右 3）。左侧 3 个为标准 100Base-TX PHY（JL1111）。右侧3个为T1 PHY（2x JL3105AR + 1x YT8010a）。每个 ESC 端口可通过编译宏 `BOARD_PORTx_USE_T1` 独立选择 TX 或 T1 模式：

| ESC端口 | TX PHY（左侧） | T1 PHY（右侧） |
| ------- | -------------- | -------------- |
| P0      | JL1111         | JL3105AR       |
| P1      | JL1111         | JL3105AR       |
| P2      | JL1111         | YT8010A        |

## 文件结构

```
C_1.13.0_base_t1 ----------------------->主目录
  ├─README_zh.md ----------------------->中文说明文档
  ├─README_en.md ----------------------->英文说明文档
  └─software ---------------------------->软件
      ├─apps ---------------------------->应用例程
      |  └─ecat_io ---------------------->ESC IO控制例程
      └─drivers ------------------------->驱动
          ├─inc ------------------------->驱动头文件
          └─src ------------------------->源码文件
```

### 硬件结构

HPM6EBASET1板具备以下硬件资源：

- 6 路 PHY 对应 3 个 EtherCAT 端口，每路可通过编译宏切换 TX 或 T1 模式
  - 左侧 3 个 JL1111 100Base-TX PHY，对应 ESC P0/P1/P2 TX 模式
  - 右侧 3 个 T1 PHY（P0/P1: JL3105AR, P2: YT8010a），对应 ESC P0/P1/P2 T1 模式
- UART 调试串口
- 板载 LED 指示灯
- USB 接口

HPM6EBASET1硬件原理图: [HPM6EBASET1](hardware/HPM6EBASET1.pdf)

HPM6EBASET1硬件介绍：  [HPM6EBASET1用户指南](doc/HPM6E00BASET1_UG.md)

### 软件结构

software 内包括 apps 及 drivers，drivers 内包括 inc 驱动头文件及 src 驱动源文件。apps 内为 ECAT IO 控制例程。

## 测试用例

### 基于 ESC 的 IO 控制 (ecat_io)

#### 概述

在该示例中，通过配置 ESC 功能，EtherCAT 的三个端口 P0,P1,P2 实现 'YYY' 型通信，控制 IO。

#### 设备连接

- 连接 PC USB 到 DEBUG Type-C 接口 (J3)
- 连接调试器到 JTAG 接口 (J1)
- 连接网线，T1 PHY 在连接时应注意更改主从模式拨码开关 (SW9, SW10, SW11)，一般将上游端口设置为主，下游设置为从。
  ![connection diagram](doc/api/assets/ecat_io_yyy.jpg)

#### 端口设置

- 串口波特率设置为 ``115200bps``，``1个停止位``，``无奇偶校验位``

#### 创建工程

- windows 下工程构建
  请参考：[HPM EVK 软件开发套件](https://kb.hpmicro.com/2026/06/01/evk_userguidehpm-evk-%e8%bd%af%e4%bb%b6%e5%bc%80%e5%8f%91%e5%a5%97%e4%bb%b6/)。

  将自定义板卡路径设为 `hpm_apps/boards`，选择 `hpm6e00baset1`。

  Applications 为 `C_1.13.0_base_t1/software/apps/ecat_io`。
- ecat_io demo 中 SSC 代码生成及相关设置与 [SDK ecat_io demo](https://hpm-sdk.readthedocs.io/zh-cn/latest/samples/ethercat/ecat_io/README_zh.html) 相同。

  * 本例程为六选三的三口 ESC IO 控制，所有配置文件需要使用本例程中的相关文件，如 xml 文件及 xlsx 文件。
  * TwinCAT\3.1\Config\Io\EtherCAT 中的 xml 文件使用本例程 SSC/ESI/ECAT_IO.xml 文件。
- 通过编译宏 `BOARD_PORTx_USE_T1` 选择各 ESC 端口的 PHY。设为 `0` 选择 TX，设为 `1` 选择 T1。根据各板的接线选择配置并编译烧录固件。

  以上图右侧板卡为例，P0 通过 RJ45 连接电脑，设为 `BOARD_PORT0_USE_T1=0`。P1 通过 T1 连接下一块板卡，设为 `BOARD_PORT1_USE_T1=1`。其余端口和板卡按各自接线配置。

#### 运行现象

当工程正确运行后，串口终端会输出如下信息（以下为右侧板子输出）：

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

使用 TwinCAT 控制板载 EtherCAT，可以看到
![ping diagram](doc/api/assets/ecat_io.png)
Box1，Box2，Box3 分别代表连接 P0 P1 P2 口的设备，可以看到处于 OP 状态，同时，每个设备的 InputCounter 及 OutputCounter 均可在线修改。InputCounter 为输入，即 KEY A 和 KEY B 状态可以实时显示在 InputCounter。OutputCounter 为输出，通过 TwinCAT 实时修改该参数，数值可反应在 LED22-23 上。

## API

:::{eval-rst}

软件接口请参阅 `6EBase-T1 API 文档 <../../_static/apps/C_1.13.0_base_t1/html/index.html>`_。
:::
