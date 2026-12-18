# HPM_MONITOR + ADC 高性能数据监控解决方案

## 验证环境

- **SDK版本**：1.13.0
- **IDE**：SEGGER Embedded Studio 8.24

## 介绍

-本方案展示了如何在先楫半导体MCU微控制器上实现高性能 ADC 采样，并通过 hpm_monitor 服务实时传输数据到 PC 上位机，用于波形显示和分析。

-HPM6300 系列支持 3 个 16 位的 ADC 转换器，可以转换来自外部引脚以及芯片内部的模拟信号。ADC 的转换精度设置为 16 位时，最大采样率 2MSPS；ADC 的转换精度设置为 12 位时，最大采样率 4MSPS。ADC 支持读取转换模式、周期转换模式、序列转换模式和抢占转换模式。

-本方案以 HPM6300 开发板为例，介绍如何实现高速 ADC 采样，并通过 hpm_monitor 服务将采样数据实时传输到 PC 端的 HPMicroMonitorStudio 工具进行波形显示。方案采用抢占转换模式、PWM 触发方式，通过 DMA 自动搬运数据，实现高效的数据采集和传输。

## 方案特点

1. **高性能数据采集：**
    - 支持高达 2MSPS 的 16 位 ADC 采样
    - 采用 PWM 触发，采样时间精确可控
    - DMA 自动搬运，零 CPU 干预

2. **实时数据监控：**
    - 通过 hpm_monitor 服务实时传输 ADC 数据
    - 支持 USB/UART/ENET 三种通信接口
    - 低延迟、高带宽数据传输

3. **灵活的数据处理：**
    - 支持多种采样模式（Notify/Stream/Buffer）
    - 可自定义数据上报频率和格式
    - 支持多通道监控

4. **用户友好：**
    - PC 端图形化界面实时显示波形
    - 参数实时可调

## 框图及调用流程

![adc_lwipapi_main](doc/api/assets/ADC_LWIPAPI_main.png)

## 硬件配置

1. **开发板支持**
   支持全系列HPM EVK开发板。
   当前以HPM6300EVK验证，其余EVK需手动微调程序或引脚。

2. **通信接口选择**
    - ENET TCP：适合与 PC 上位机通过网络直连调试
    - USB CDC：带宽高，连接方便
    - UART：可选，最高支持 10Mbps 波特率

## 工程构建
- windows下工程构建\n
![WIN构建](doc/api/assets/windows_build.png)

- linux工程构建编译
```shell
    //切换到示例应用目录
    cd hpm_apps\apps\C_1.13.0_monitor_adc\software\hpm_monitor
    //创建build目录
    mkdir build
    //切换目录到"build"
    cd build
    //Ninja-build产生构建文件
    cmake -GNinja  -DBOARD=hpm6300evk -DCMAKE_BUILD_TYPE=flash_xip ..
    //编译
    ninja
  ```

## 硬件设置
- 本方案使用的hpm6300evk板。
- 用户可以使用其他evk板，注意修改对应的pin脚。
- hpm6300evk usb/uart连接PC
- hpm6300evk adc pin 和 hpm6200evk(DAC数模转换) dac pin连接。
- hpm6200evk 烧录DAC 例程，直接运行三角波发波，hpm6300evk adc 采集；
  ![had_env](doc/api/assets/hal_env_1.png)

## 工程运行

- 运行工程
- 使用串口助手观察是否有报错的日志。
- PC运行HPMicroMonitorStudio工具。
- 设置HPMicroMonitorStudio采样adc_ch数据，示波器监控adc波形。

## 上位机使用

注:HPMicro_Monitor_Studio详细操作文档请查看HPMicro_Monitor_Studio帮助文档。
![hpm_monitor_help](doc/api/assets/hpm_monitor_help.png)

## API

:::{eval-rst}

关于软件 API，请查看 `方案 API 文档 <../../_static/apps/C_1.13.0_monitor_adc/html/index.html>`_ 。
:::
