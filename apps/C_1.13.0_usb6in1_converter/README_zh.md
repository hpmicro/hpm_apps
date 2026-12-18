# USB 六合一协议转换器

## 验证环境

- **SDK版本**：1.13.0
- **IDE**：SEGGER Embedded Studio 8.24

## 方案介绍

本方案基于 HPM5361、FreeRTOS 和 CherryUSB，通过一个 USB 接口提供 UART、SPI、I2C、CAN/CAN FD、PWM、GPIO 六类功能。PC 上位机采用 Tauri、React 和 Rust，实现设备连接、参数设置、数据收发与诊断显示。

主机固件运行在 HPM5300EVK。HPM6E00EVK 作为测试从机，提供 UART 命令应答、SPI 上一帧回显、CAN 回显及周期广播、I2C EEPROM 仿真，便于验证完整链路。

## 方案特点

- USB 复合设备包含一路 CDC-ACM 和五路 WinUSB Bulk 接口，Windows 可使用系统驱动。
- UART 使用 DMA 接收环形缓冲和发送缓冲，上位机波特率选项最高为 2000000。
- SPI 支持全双工传输、时钟频率设置、CPOL/CPHA 设置及位序设置。
- CAN 支持经典 CAN、CAN FD、标准帧、扩展帧、运行时配置和错误状态事件。
- 两路 PWM 可分别设置频率、占空比、反相和使能状态。
- 三路 GPIO 支持方向设置、电平输出和输入读取。
- UART 打开后，SPI 模式和 CAN 参数可同步到测试从机。

## 工程结构

```text
C_1.13.0_usb6in1_converter/
├── README_zh.md
├── README_en.md
├── software/
│   ├── usb6in1_converter/       主机固件
│   │   ├── CMakeLists.txt
│   │   ├── config/
│   │   └── src/
│   └── usb6in1_slave/           测试从机固件
│       ├── CMakeLists.txt
│       └── src/
├── tool/
│   ├── usb6in1_host/            PC 上位机
│   ├── build.ps1               构建脚本
│   └── clean.ps1               构建产物清理脚本
└── doc/
    ├── api/assets/             接线与操作图片
    └── doxygen/
        ├── Doxyfile_zh
        └── Doxyfile_en
```

## 硬件连接

主机 USB 功能口连接 PC，两板共地。主机 DEBUG 口可用于观察主机自身调试日志，从机应用日志通过 UART1 传给主机，再由 USB CDC 转发到上位机。

![connect](doc/api/assets/hardware_connect.jpg)

### 主从机通信接线

| 功能 | HPM5300EVK 主机 | HPM6E00EVK 从机 |
|---|---|---|
| UART 下发 | UART2 TX，PB08，P1[8] | UART1 RX，PY06，P5[3] |
| UART 日志回传 | UART2 RX，PB09，P1[10] | UART1 TX，PY07，P5[5] |
| SPI CS | SPI2 CS，PB10，P1[38] | SPI7 CS，PF27，J4[6] |
| SPI SCLK | SPI2 SCLK，PB11，P1[40] | SPI7 SCLK，PF26，P5[23] |
| SPI MOSI | SPI2 MOSI，PB13，P1[35] | SPI7 MOSI，PF29，P5[19] |
| SPI MISO | SPI2 MISO，PB12，P1[37] | SPI7 MISO，PF28，P5[21] |
| I2C SCL | I2C0 SCL，PB02，P1[28] | I2C0 SCL，PY02，P5[28] |
| I2C SDA | I2C0 SDA，PB03，P1[27] | I2C0 SDA，PY03，P5[27] |
| CANH | J9[3] | J7[0] |
| CANL | J9[1] | J7[2] |
| GND | GND | GND |

CAN 总线两端各配置 120Ω 终端电阻。I2C 使用 3.3V 上拉。UART、SPI 和 GPIO 使用 3.3V 电平。

### PWM 与 GPIO 测量点

| 功能 | 主机引脚 | 排针 |
|---|---|---|
| PWM 通道 P2 | PA26 | J7[11] |
| PWM 通道 P3 | PA27 | J7[12] |
| GPIO 通道 0 | PA12 | P1[11] |
| GPIO 通道 1 | PA10 | P1[12] |
| GPIO 通道 2 | PA31 | P1[13] |

PWM 使用示波器测量。GPIO 输出使用万用表或示波器测量，输入测试时外接确定的高、低电平。

## 工程构建

### Windows SDK ENV

1. 打开 SDK ENV，选择 HPM SDK 1.13.0。
2. 启用用户应用路径，选择本方案目录。
3. 主机选择 `software/usb6in1_converter`，开发板选择 `hpm5300evk`。
4. 从机选择 `software/usb6in1_slave`，开发板选择 `hpm6e00evk`。
5. 构建类型选择 `flash_xip_debug`，生成 SEGGER 工程并分别编译、烧录。

目录迁移后，请按新路径重新生成 IDE 工程。旧构建目录中可能保存了生成时的绝对路径。

![build](doc/api/assets/create_project_master.png)
![build](doc/api/assets/create_project_slave.png)

### 上位机依赖安装、EXE 生成与清理

以下命令均在上位机目录 `C_1.13.0_usb6in1_converter\tool\usb6in1_host` 中执行。

```powershell
# 安装上位机前端依赖及 Tauri 命令行工具，首次构建或清理依赖后执行
npm install --include=dev

# 启动支持热更新的开发模式
npm run tauri dev

# 构建前端和 Rust 后端，仅生成上位机 EXE
npm run tauri build -- --no-bundle

# 清理主从机生成工程、上位机构建缓存、日志和 node_modules 依赖
powershell.exe -NoProfile -ExecutionPolicy Bypass -File ..\clean.ps1 -DropNodeModules
```

方案提供的可执行文件位于 [tool/usb6in1_host/out/usb6in1_host.exe](tool/usb6in1_host/out/usb6in1_host.exe)，可直接运行；Windows 需具备 WebView2 运行时。

自行构建前需安装 Node.js/npm、Rust MSVC 工具链和 Visual Studio C++ 构建工具。新构建的 EXE 输出到 `tool/usb6in1_host/src-tauri/target/release/usb6in1_host.exe`。

执行清理前，先关闭上位机和开发进程。命令中的执行策略参数仅对本次 PowerShell 进程生效。清理脚本会先将上述 EXE 备份到 `tool/usb6in1_host/out`，再清理生成物。下次构建时重新执行依赖安装和 EXE 生成命令。

## 上位机操作与运行现象

### 设备连接与 UART

1. 打开上位机，点击连接设备。
2. 进入 UART 页，选择本方案 USB CDC 对应的 COM 口，参数设为 `115200 / 8N1`，打开串口。
3. 复位从机，应显示以 `[slave-emu]`、`[can-slave]` 等开头的应用日志。
4. 使用文本模式输入 `PING`，勾选追加换行后发送，应收到 `[cfg] PONG`。
5. 保持 UART 打开，再进行 SPI 模式同步和 CAN 参数同步。

SDK 在从机 `board_init()` 内输出的早期启动信息使用板级默认控制台，随后应用日志使用 UART1。上位机修改 UART 波特率会设置主机 UART2，从机 UART1 当前固定为 115200，联调时两端使用相同参数。

![UART](doc/api/assets/UART.png)

### SPI

1. SCLK 设为 `500000`，CPOL、CPHA 均为 `0`，位序选择 `MSB`，点击“应用”。
2. 等待“从机已同步”，输入 `11 22 33`，连续发送三次。
3. 从机回传上一帧数据，首次响应可能为初始数据，后续相同数据应显示 `OK`。
4. 交替发送 `11 22 33`、`AA BB CC`、`55 66 77`，接收数据应依次对应上一帧。
5. 分别设置 CPOL/CPHA 为 `0/0`、`0/1`、`1/0`、`1/1`，每次点击“应用”并等待同步后复测。
6. 在已验证的配置下，可使用“连续发送”和“停止”观察持续收发。

上位机的 `OK/FAIL` 当前比较本次发送与接收数据，交替发送不同内容时需按上一帧判断。SCLK 可配置范围为 1000～32000000Hz，具体可用速率取决于从机和接线。当前测试从机固定为 MSB、8位。

![SPI](doc/api/assets/SPI.png)

### CAN 与 CAN FD

1. 模式选择“正常”，波特率设为 `500k`，关闭 CAN FD，点击“应用配置”。
2. 等待“从机已同步并恢复”，观察周期帧 `STD 0x321`，其数据随时间递增。
3. ID 输入 `123`，关闭扩展帧，发送 `11 22 33 44 55 66 77 88`，应收到同 ID、同数据的回显。
4. 勾选扩展帧，ID 输入 `1ABCDE`，再次发送，应收到对应的 `EXT` 帧。
5. 按 `500k → 1M → 250k → 125k → 500k` 切换速率，每档点击“应用配置”并等待同步后验证回显。
6. 开启 CAN FD，仲裁段设为 `500k`、数据段设为 `2M`，点击“应用配置”。发送下列16字节，应收到完整的 `FD/BRS` 回显。

```text
00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F
```

经典 CAN 每帧最多8字节，CAN FD 支持0～8、12、16、20、24、32、48、64字节。当前上位机未对非整档的 FD 长度自动补齐，测试时使用这些长度。

UART 打开时，应用配置会暂停从机通信，在主机只听模式下修改参数，确认从机配置成功后恢复目标模式和通信。失败时会尝试回退，恢复失败会显示提示。UART 未打开时仅设置主机，从机或外部总线需要匹配设置。

“模式”下拉框切换后立即生效，波特率、FD 开关和数据段速率通过“应用配置”生效。“只听”模式需要其他正常节点提供 ACK，双板环境下仅由从机发送可能导致从机重传或 bus-off。接收时间戳在中断处理时采样，包含中断延迟，约71分钟回绕。

![CAN](doc/api/assets/CAN.png)

### I2C

1. 点击扫描设备，应发现地址 `0x50`。
2. 选择该地址，寄存器地址输入 `01`，写入 `11 22 33`。
3. 从同一寄存器读取3字节，应读回 `11 22 33`。

I2C 主机工作在 400kHz，从机使用 RAM 仿真256字节 EEPROM，复位后数据重新初始化。

![I2C](doc/api/assets/I2C.png)

### PWM

分别为两路 PWM 设置频率和占空比，并应用配置，使用示波器确认输出。两路可设置不同参数，继续验证反相、禁用及0%、100%占空比。协议占空比步进为1%，实际高频分辨率还受 PWM 计数周期影响。

![PWM](doc/api/assets/PWM.png)

### GPIO

将通道设置为输出，分别设置高、低电平，测量对应引脚。将通道改为输入，接入确定的3.3V或GND电平，刷新或读取后核对界面显示。三路通道分别验证。

![GPIO](doc/api/assets/GPIO.png)


### 诊断与恢复

诊断页显示 UART 转发与积压、SPI/I2C 错误计数、CAN 收发和丢弃等信息。正常连接下进行多路操作，观察是否出现持续增长的错误、超时或丢弃。分别测试 USB 插拔、设备重新连接、主机和从机复位后的恢复。

## 使用限制

- 当前接线和测试从机按 HPM5300EVK RevD 与 HPM6E00EVK 配置，其他开发板需要适配引脚和外设。
- UART 发送缓冲有固定容量，持续输入超过 UART 排出速度时可能丢数据。
- SPI 从机回显有一帧延迟，长帧和高时钟需结合实际接线验证。
- I2C 当前未提供总线恢复，从机持续拉低 SDA 时需先恢复外部总线状态。
- GPIO 通过 USB 命令控制，适用于静态和低速控制。

## API

:::{eval-rst}

关于软件 API，请查看 `方案 API 文档 <../../_static/apps/C_1.13.0_usb6in1_converter/html/index.html>`_ 。
:::
