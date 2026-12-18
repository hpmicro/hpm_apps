# 1 HPM6E00BASET1 简介

## 1.1 概述

HPM6E00BASET1 开发板的顶层器件位置如图 1.1 所示，底层器件位置如图 1.2 所示。表 1.1 给出了器件位置对应器件的名称。

<div align="center" style = "column-count:2;column-gap:10px">
<div>

![image](api/assets/BOARD_T.jpg)
图 1.1: 顶层器件位置图

</div>
<div>




![image](api/assets/BOARD_B.jpg)
图 1.2: 底层器件位置图

</div>
</div>
<br>






表 1.1: 主要器件位号与功能对应表

| 序号 | 名称                | 序号 | 名称               |
| ---- | ------------------- | ---- | ------------------ |
| 1    | 100BASE TX PHY      | 2    | 100BASE T1 PHY     |
| 3    | JTAG                | 4    | BOOT Pin           |
| 5    | WAKEUP/RESET Switch | 6    | HPM6E00 Series MCU |
| 7    | USB OTG             | 8    | USB-UART           |
| 9    | USER Switch         | 10   | USER LED           |

## 1.2 系统框图

![image](api/assets/sch.drawio.png)

# 2 组件说明

## 2.1 电源

HPM6E00BASET1 的电源由 UART Type-C 接口或 USB OTG 接口提供，输入电压不得超过 5.5V，以免过压损坏板载器件。所有 I/O 接口均为 3.3V 电平，如需外接其他设备，请确保电平匹配，否则可能导致设备工作异常或损坏。

## 2.2 UART 接口

J3 为 HPM6E00BASET1 板上的 USB 转 UART 接口，连接器类型为 Type-C，通过 U9 CH340E 芯片连接至 MCU 的 UART0 接口。使用该接口前，请安装 CH340 驱动程序。驱动安装完成后，在 PC 的设备管理器中可查看到对应的串口号。

## 2.3 USB OTG 接口

J2 为 HPM6E00BASET1 板上的 USB0 接口，连接器类型为 Type-C，支持 USB 2.0 OTG 功能。同时支持 USB 串行启动和 ISP，即可通过 USB 线缆为芯片烧录 bin 文件，烧录工具请从先楫官网获取。

## 2.4 JTAG 接口

HPM6E00BASET1 提供一个 20Pin 标准 JTAG 接口（J1），用于连接调试器。引脚定义如表 2.1 所示。

表 2.1: JTAG 接口引脚定义

<table><tr><td>功能</td><td colspan="2">物理管脚</td><td>功能</td></tr><tr><td>VREF</td><td>1</td><td>2</td><td>VREF</td></tr><tr><td>TRST</td><td>3</td><td>4</td><td>GND</td></tr><tr><td>TDI</td><td>5</td><td>6</td><td>GND</td></tr><tr><td>TMS</td><td>7</td><td>8</td><td>GND</td></tr><tr><td>TCK</td><td>9</td><td>10</td><td>GND</td></tr><tr><td>NC</td><td>11</td><td>12</td><td>GND</td></tr><tr><td>TDO</td><td>13</td><td>14</td><td>NC</td></tr><tr><td>NC</td><td>15</td><td>16</td><td>NC</td></tr><tr><td>NC</td><td>17</td><td>18</td><td>NC</td></tr><tr><td>NC</td><td>19</td><td>20</td><td>NC</td></tr></table>

## 2.5 按键

HPM6E00BASET1 板载 4 个按键和 1 个两位拨码开关，功能说明如下：

- **SW2（RESET）**：芯片硬件复位按键，低电平有效
- **SW3（WAKEUP）**：芯片唤醒按键，连接至芯片的 wakeup 引脚，默认下拉，高电平有效。当芯片通过程序进入休眠后，按住该按键并保持高电平一段时间（24MHz 下 8 个时钟周期）即可唤醒，更多唤醒功能的使用请参见 HPM6E00 用户手册
- **SW4、SW5（USER）**：用户自定义按键
- **SW6（BOOT）**：启动模式选择拨码开关

## 2.6 LED

HPM6E00BASET1 板载 7 个用户 LED，均可由 ESC 直接驱动。

## 2.7 EtherCAT 端口

HPM6E00BASET1 提供三个 EtherCAT 端口，板载 6 个 PHY 芯片对应 6 个网口（左侧 3 个，右侧 3 个）。每个 ESC 端口可通过编译宏选择 TX 或 T1 模式。

- **左侧 3 个（TX）**：JL1111 100Base-TX PHY
- **右侧 3 个（T1）**：P0/P1 使用 JL3105AR，P2 使用 YT8010a，均为 100Base-T1 PHY

ESC 端口与 PHY 对应关系如下：

| ESC端口      | 类型    | PHY               | 网口位置 |
| ------------ | ------- | ----------------- | -------- |
| P0（输入口） | TX / T1 | JL1111 / JL3105AR | 左 / 右  |
| P1           | TX / T1 | JL1111 / JL3105AR | 左 / 右  |
| P2           | TX / T1 | JL1111 / YT8010a  | 左 / 右  |

PHY 类型选择通过预编译宏 `BOARD_PORTx_USE_T1` 控制。SES 工程支持 8 种预置配置（ALL_T1、ALL_TX 及 6 种混合模式），编译时自动选择对应的 PHY 驱动。

每颗 T1 PHY 旁边对应一个拨码开关用于切换 PHY 的主从模式，模式切换后需要复位 PHY 芯片或开发板重新上电。

此外，EtherCAT 部分搭载一颗 I2C 接口 EEPROM，用于存储 ESC 配置信息。

## 2.8 BOOT 拨码开关设置

芯片通过拨码开关设置 BOOT_MODE[1:0] = [PA03:PA02] 引脚电平，以选择启动模式，配置如表 2.2 所示。

表 2.2：启动模式配置表

<table><tr><td colspan="2">拨码开关 [1:0]</td><td>启动模式</td><td>说明</td></tr><tr><td>OFF</td><td>OFF</td><td>XPI NOR FLASH 启动</td><td>从 XPI0 接口连接的串行 NOR FLASH 启动（芯片内部 Flash）</td></tr><tr><td>OFF</td><td>ON</td><td>ISP/串行启动</td><td>从 UART0/USB0 烧录固件或启动</td></tr><tr><td>ON</td><td>OFF</td><td>ISP/串行启动</td><td>从 UART0/USB0 烧录固件或启动</td></tr><tr><td>ON</td><td>ON</td><td>保留模式</td><td>保留</td></tr></table>

## 3 版本信息

表 3.1：版本信息

| 日期       | 版本   | 描述     |
| ---------- | ------ | -------- |
| 2024/08/05 | Rev1.0 | 初版发布 |

# 4 免责声明

上海先楫半导体科技有限公司（以下简称“先楫”）保留随时更改、更正、增强或修改先楫半导体产品和本文档的权利，恕不另行通知。用户可访问先楫官方网站 https://www.hpmicro.com 获取最新信息。

本文档中的信息取代并替换先前版本中的内容。
