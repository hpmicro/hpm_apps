# HPM6E_BLDC_FOUR 四轴 EtherCAT BLDC FOC 方案

## 验证环境

- **SDK版本**：1.13.0（sdk_env v1.13.0 + HPM APPS 1.11.1）
- **IDE**：SEGGER Embedded Studio 8.24
- **主控芯片**：HPM6E00（HPM6E80IVM1），RISC-V 双核，片内集成 EtherCAT ESC
- **上位机**：装有 TwinCAT 的 PC（FoE 升级 / CiA402 轴控制）；HPM Monitor Studio 1.3.1（在线调参）

## 概述

HPM6E_BLDC_FOUR 方案采用一颗 HPM6E00 主控，基于先楫 SDK 的 FOC 电机控制算法库（MCL v2），通过 EtherCAT 总线同时驱动四路 BLDC 电机。一个主站可级联控制多个从站，每个从站独立驱动四轴。

软件采用双核分工：**Core0 为协议核**，运行 EtherCAT SSC 协议栈、CiA402 轴对象、FoE 升级、保护监控与可选的 HPM Monitor 代理；**Core1 为电机核**，运行四路 FOC 控制、编码器解算与 PWM/ADC/SDM 等实时驱动。两核通过共享内存（16 KiB 非缓存区，地址 0x012FC000）的三槽实时邮箱交换命令与反馈。

方案输入电压 24V~48V，保护阈值随电源档位切换；PWM 载波 16kHz，四路电机的电流环、速度环、位置环在同一个控制中断内分时执行，四电机 FOC 算法总耗时约 28μs。

## 特性

- **双核架构**：Core0 处理 EtherCAT/CiA402/保护/OTA，Core1 独占四路 FOC 与实时外设，硬实时与软实时负载物理隔离；
- **四轴独立控制**：CiA402 支持 CSP、CSV 模式，四轴可分别使能与运动；
- **FoE 在线升级**：双 Bank 应用镜像 + bootuser 择优跳转，镜像头含 SHA-256 校验；
- **双反馈通路**：位置反馈支持 QEI 增量编码器与 RS485 串口绝对值编码器（单圈 17 位），相电流前端支持片内 ADC 与隔离式 Sigma-Delta 调制器（SDM），均可通过编译宏切换；发布提供 RS485+ADC、RS485+SDM、QEI+ADC、QEI+SDM 四种配置，源码默认 RS485+ADC；
- **两级保护**：硬件过流（比较器 + PLB 与门判定 + 硬件滤波直接进 PWM FAULT 封波，μs 级）与软件监控（母线过压/欠压、板级过温，10ms 采样连续 100 样本确认）；故障按轴隔离，可配置单轴停机或四轴联停；
- **四路 PWM 硬件同步**：主 PWM（PWM0）CMP23 经 TRGO7 分发到从 PWM 重载输入，载波相位步进由单一编译期宏配置；
- **HPM Monitor 在线调参**：Core0 代理读写 Core1 电机参数，可在线查看与修改 PID 等变量。

## 硬件

四轴电机控制板以 HPM6E80IVM1 为主控，集成四路三相逆变桥、电流采样、编码器接口、EtherCAT 通信与保护电路。板卡主要接口如下：

![板卡接口](doc/api/assets/board_interfaces.png)

主要接口：24V/48V 电源输入、ECAT IN/OUT（RJ45 级联）、四路电机 U/V/W 端子、四路 RS485 编码器接口、QEI 单端/差分接口、SDM 接口、USB/UART、JTAG 与 DEBUG。上电前须接好四路电机与编码器（编码器 0~3 分别对应电机 1~4），初始化会执行电流中点标定与转子预定位。

详细原理图与生产资料见 `hardware/` 目录及 `doc/HPM6E80FourAxisMotor方案硬件参考设计V1.0.pdf`。

## 软件

### 工程结构

```text
bldc_foc_four_motor/
├── doc/           方案系统设计、使用说明与 Doxygen 配置
├── hardware/      原理图、工程文件与投产资料
├── software/
│   ├── bootuser/  二级 Boot：双 Bank 校验与选择跳转
│   ├── common/    双核共享内存 IPC 协议与公共功能配置
│   ├── core0/     协议核：EtherCAT/CiA402/FoE/保护/Monitor
│   └── core1/     电机核：四路 FOC 与实时驱动
└── tool/          OTA 打包、构建辅助与上位机工具
```

![工程结构](doc/api/assets/project_structure.png)

![software 目录结构](doc/api/assets/software_structure.png)

### 构建顺序

本方案使用仓库 `middleware/hpm_monitor` 中的公共组件及 `boards/hpm6e00evk_motor_four` 中的板级文件。命令行构建时通过 `HPM_SDK_BASE` 或 `--sdk-base` 指定 SDK 1.13.0。

先编译 **Core1**，生成 `sec_core_img.c` 并嵌入 Core0 工程，再编译 **Core0**。core0 的 `app.yaml` 通过 `linked_project` 声明 core1 工程并指定 `sec_core_img` 构建类型。

### 关键配置

| 功能 | 配置位置 | 说明 |
| --- | --- | --- |
| 电机/profile 参数 | `software/core1/motor/control/bldc_foc.h` | `BLDC_FOC_MOTOR_PROFILE` 选 WILDFIRE 或 SH60_RS485 |
| 电流反馈前端 | `software/common/config/motor_current_config.h` | `MOTOR_CURRENT_FEEDBACK_SELECTED` 选 ADC 或 SDM |
| SDM 控制节拍 | 同上 | `MOTOR_SDM_CONTROL_IRQ_ENABLE`：0=PWM 中断内处理（源码默认），1=SDM 数据就绪中断内处理（交付 `rs485_sdm.bin` 使用） |
| 功能开关 | `software/common/config/feature_config.h` | PWM 同步、HPM Monitor、板级健康采集等 |
| 保护参数 | `software/core0/protection/protection_config.h` | 过流参考电压、母线过压/欠压阈值、过温阈值 |

四路 FOC 在同一控制中断内分时执行；ADC 配置由 ADC3 单一中断统一处理四轴，SDM 配置由 `MOTOR_SDM_CONTROL_IRQ_ENABLE` 选择 PWM 中断或 SDM 就绪中断，PWM 中断继续负责超时兜底。活动轴缺样、重复样本或超周期进入该轴保护，局部故障轴被封锁后不阻塞正常轴。

## 使用方法

### 准备

1. 安装 SDK 1.13.0 / HPM APPS 1.11.1，准备 SEGGER Embedded Studio；
2. 24V 直流电源（建议 3A 以上），按图接好四路电机与编码器；
3. 将 ESI 文件 `tool/templates/TwinCAT/ESI/ECAT_FOE_CIA402_MOTOR_FOUR.xml` 放入 TwinCAT 配置目录（`<TwinCAT>\3.1\Config\Io\EtherCAT`）；
4. 准备 TwinCAT PC、网线、J-Link 调试器与 Type-C 线。

### 首次烧录与 FoE 升级

首次使用通过 J-Link/USB/UART 烧录 bootuser；应用固件先用 ES 生成 Core1、再生成 Core0 的 Flash/XIP 镜像，将 `demo.bin` 放入 `tool/ota_pack_tool/`，执行：

```powershell
cd tool\ota_pack_tool
python pack_ota.py 4 demo.bin update_sign.bin
```

在 TwinCAT 中扫描设备、更新 EEPROM，再经 FoE 下载 `update_sign.bin`（文件名必须为 `app`，密码 `87654321`）。打包细节见 `tool/ota_pack_tool/README.md`。

### CiA402 轴控制

扫描成功后识别四个 CiA402 轴（Axis 0~3），设置 CSV/CSP 工作模式、链接 NC Axis 与 Device、配置 DC 同步（Sync0 = 1ms，与 NC Task 周期一致），激活配置后即可使能并设置目标位置/速度。固件内部位置采用用户单位（10000 单位/转），速度单位为 r/s，TwinCAT 界面显示单位由 NC 轴参数换算。

![设置四轴运行模式](doc/api/assets/twincat_cia402_modes.png)

![使能电机控制](doc/api/assets/twincat_axis_enable.png)

### HPM Monitor 在线调参

HPM Monitor 默认开启（由 `FEATURE_HPM_MONITOR` 控制），默认经 USB0 CDC 通信；修改 `core0/CMakeLists.txt` 的 `CONFIG_MONITOR_INTERFACE` 可切换为 UART。打开 HPM Monitor Studio，添加全局变量（如电机 0 的 Q 轴电流环 KP：`monitor_currentq_pid_kp[0]`，下标 0~3 对应 motor0~motor3），输入新值回车即可生效。

![HPM Monitor 参数](doc/api/assets/hpm_monitor_parameters.png)

### 上位机工具

`tool/host_pc/` 提供 Python 上位机（CLI + GUI），支持多种后端：`soem`（PC 直连主站，需 pysoem + 管理员权限 + 关闭 TwinCAT）、`master`/`master-serial`/`master-udp`（经 MCU 主站）、`master-sim`（离线模拟），以及 legacy 的 `ads`/`amstcp`（对照 TwinCAT NC 环境）。默认不连接、只读，写操作需显式解锁。详见 `tool/host_pc/README.md`。

## 目录说明

| 目录 | 内容 |
| --- | --- |
| `doc/` | 系统设计 V1.1、使用说明 V1.1、XPI_PORT_SEL 配置说明、硬件参考设计 PDF、Doxygen 配置与图片资源 |
| `hardware/` | 原理图（00）、工程文件（01）、投产资料 BOM/坐标/工艺表（02）、封装库（03） |
| `software/` | bootuser、common、core0、core1 四个独立工程与共享源 |
| `tool/` | OTA 打包（ota_pack_tool）、构建辅助（build）、上位机（host_pc）、MCU 主站（ecat_master）、TwinCAT 模板与自测脚本 |

## 参考文档

- `doc/HPM6E_BLDC_FOUR方案系统设计V1.1.pdf`：整体方案、硬件设计、软件分层架构与双核通信实现
- `doc/HPM6E_BLDC_FOUR方案使用说明V1.1.pdf`：硬件接线、FoE/CiA402/HPM Monitor 逐步操作、参数配置
- `doc/HPM6E_BLDC_FOUR方案XPI_PORT_SEL配置说明.pdf`：OTP XPI_PORT_SEL 选择片外 Flash 接口的配置步骤
- `doc/HPM6E80FourAxisMotor方案硬件参考设计V1.0.pdf`：硬件参考设计

## API

:::{eval-rst}

关于软件 API，请查看 `方案 API 文档 <../../_static/apps/B_1.13.0_bldc_foc_four_motor/html/index.html>`_ 。
:::
