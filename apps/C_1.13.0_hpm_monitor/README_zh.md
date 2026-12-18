# hpm_monitor服务使用例程

## 验证环境

- **SDK版本**：1.13.0
- **IDE**：SEGGER Embedded Studio 8.24

## 介绍

hpm_monitor 是一个高效的、易用的、可移植性高的服务，用于实时查看和设置设备中的全局变量，以及高速上报全局变量。常被用作监控数据示波器，对电机、电源等调试非常友好。

注意：hpm_monitor服务 需搭配PC上位机HPMicroMonitorStudio工具使用；

HPMicroMonitorStudio从先楫半导体官网获取下载。

为了方便用户使用、了解hpm_monitor服务，本文为hpm_monitor服务使用的demo。

本例程软件实现了4中波形：三角波、正弦波、方波、锯齿波；新增了通过用户自定义通道上报单个和数组数据；可通过hpm_monitor服务搭配上位机实时查看此波形，同时也可以设置下发修改波形数据。

## hpm_monitor服务启用

- cmakelist.txt使能hpm_monitor服务
set(CONFIG_A_HPMMONITOR 1) 使能hpm_monitor服务
set(CONFIG_MONITOR_INTERFACE "uart") 使用UART通道
set(CONFIG_MONITOR_INTERFACE "usb") 使用USB通道
set(CONFIG_MONITOR_INTERFACE "enet") 使用ENET通道

``` c
set(CONFIG_A_HPMMONITOR 1)
# set(CONFIG_MONITOR_INTERFACE "uart")
set(CONFIG_MONITOR_INTERFACE "usb")
# set(CONFIG_MONITOR_INTERFACE "enet")
```

## 工程构建

- 当前工程支持HPM 全系列MCU及board，用户根据需求选择对应的board即可。
- 如下windows构建工程。
![hpm_monitor_build1](doc/api/assets/hpm_monitor_build1.png)


## 上位机使用

注:HPMicro_Monitor_Studio详细操作文档请查看HPMicro_Monitor_Studio帮助文档。
![hpm_monitor_help](doc/api/assets/hpm_monitor_help.png)

## API

:::{eval-rst}

关于软件 API，请查看 `方案 API 文档 <../../_static/apps/C_1.13.0_hpm_monitor/html/index.html>`_ 。
:::
