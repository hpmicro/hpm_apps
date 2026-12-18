# usb6in1_host

USB 六合一协议转换器的桌面上位机，使用 Tauri v2、React、TypeScript 和 Rust。

接线、固件构建、六路操作与运行现象见 [中文说明](../../README_zh.md) 和 [English](../../README_en.md)。

## 安装依赖、生成 EXE 与清理

在当前目录执行以下命令。

```powershell
# 安装前端依赖及 Tauri 命令行工具
npm install --include=dev

# 构建前端和 Rust 后端，生成上位机 EXE
npm run tauri build -- --no-bundle

# 清理上位机构建缓存、日志和 node_modules，备份 release EXE 到 out
powershell.exe -NoProfile -ExecutionPolicy Bypass -File ..\clean.ps1 -Target host -DropNodeModules
```

产物位于 `src-tauri/target/release/usb6in1_host.exe`。清理前关闭上位机和开发进程，下次构建前重新安装依赖。

## 源码目录

| 目录 | 内容 |
|---|---|
| src/components | UART、SPI、CAN、I2C、PWM、GPIO 和诊断页面 |
| src/api | Tauri 调用与从机配置同步 |
| src/store | 设备、串口和 PWM 状态 |
| src/hooks | 全局串口事件订阅 |
| src-tauri/src | USB、串口与协议处理后端 |
| scripts | 开发启动诊断脚本 |

`node_modules`、`dist` 和 `src-tauri/target` 为依赖或构建产物。目录迁移后，使用新目录启动开发命令。
