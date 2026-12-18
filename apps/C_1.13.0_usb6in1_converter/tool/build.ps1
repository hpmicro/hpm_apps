<#
.SYNOPSIS
    构建 C_1.13.0_usb6in1_converter 的上位机 exe 和 / 或两套固件。

.DESCRIPTION
    -Target host      : npm run tauri build（默认 --no-bundle，只出单文件 exe）
    -Target firmware  : 生成 CMake 工程并编译 usb6in1_converter(HPM5300EVK) + usb6in1_slave(HPM6E00EVK)
    -Target all       : 两者都做（默认）

.PARAMETER Bundle
    上位机同时打 NSIS/MSI 安装包（需要联网下载 NSIS/WiX，首次较慢）。

.PARAMETER SdkEnv
    HPM SDK 环境目录（含 start_cmd.cmd），默认 D:\ProjectFile\sdk_env。

.PARAMETER DryRun
    只打印将要执行的命令，不真正执行。

.EXAMPLE
    .\build.ps1                      # 编译固件 + 上位机 exe
    .\build.ps1 -Target host         # 只出上位机 exe
    .\build.ps1 -Target firmware     # 只编两套固件
    .\build.ps1 -Target host -Bundle # 上位机 exe + 安装包
    .\build.ps1 -DryRun              # 先看会执行什么
#>
param(
    [ValidateSet('host', 'firmware', 'all')]
    [string]$Target = 'all',
    [switch]$Bundle,
    [string]$SdkEnv = 'D:\ProjectFile\sdk_env',
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot

function Section([string]$t) { Write-Host ''; Write-Host ('=' * 60); Write-Host "  $t"; Write-Host ('=' * 60) }
function Run([string]$what, [string]$exe, [string[]]$argv, [string]$workdir) {
    Write-Host ("  > {0}" -f $what) -ForegroundColor Cyan
    if ($DryRun) { Write-Host '    (DryRun: 未执行)'; return }
    Push-Location $workdir
    try {
        & $exe @argv
        if ($LASTEXITCODE -ne 0) { throw "$what 失败（exit=$LASTEXITCODE）" }
    } finally { Pop-Location }
}

$failed = @()

# ------------------------------------------------------------ 上位机 exe
if ($Target -in @('host', 'all')) {
    Section "上位机（tool/usb6in1_host）"
    $hostDir = Join-Path $Root 'tool\usb6in1_host'
    if (-not (Test-Path (Join-Path $hostDir 'node_modules\.bin\tauri.cmd'))) {
        Run 'npm install --include=dev' 'npm' @('install', '--include=dev') $hostDir
    }
    $env:PATH = "$env:USERPROFILE\.cargo\bin;$env:PATH"
    $args = @('run', 'tauri', 'build')
    if (-not $Bundle) { $args += @('--', '--no-bundle') } else { $args += @('--', '--bundles', 'nsis,msi') }
    try {
        Run ("npm " + ($args -join ' ')) 'npm' $args $hostDir
        $exe = Join-Path $hostDir 'src-tauri\target\release\usb6in1_host.exe'
        if (-not $DryRun) {
            if (Test-Path $exe) {
                Write-Host ("  exe: {0}  ({1:N2} MB)" -f $exe, ((Get-Item $exe).Length / 1MB)) -ForegroundColor Green
            } else { Write-Warning "  未找到产物: $exe" }
        }
    } catch { $failed += "上位机: $($_.Exception.Message)" }
}

# ------------------------------------------------------------ 固件
if ($Target -in @('firmware', 'all')) {
    Section "固件（software/usb6in1_converter + software/usb6in1_slave）"
    if (-not (Test-Path (Join-Path $SdkEnv 'start_cmd.cmd'))) {
        $failed += "固件: 找不到 $SdkEnv\start_cmd.cmd（用 -SdkEnv 指定）"
    } else {
        $jobs = @(
            @{ Dir = 'software\usb6in1_converter';    Board = 'hpm5300evk'; Build = 'build/hpm5300evk_flash_xip_debug' },
            @{ Dir = 'software\usb6in1_slave';  Board = 'hpm6e00evk'; Build = 'build/hpm6e00evk_flash_xip_debug' }
        )
        foreach ($j in $jobs) {
            $workDir = Join-Path $Root $j.Dir
            $buildDir = Join-Path $workDir $j.Build
            $cmd = 'call "{0}\start_cmd.cmd" true && set PATH=C:\mingw64\bin;%PATH% && cd /d "{1}"' -f $SdkEnv, $workDir
            if (-not (Test-Path (Join-Path $buildDir 'build.ninja'))) {
                $cmd += ' && cmake -G Ninja -S . -B {0} -DBOARD={1} -DHPM_BUILD_TYPE=flash_xip_debug' -f $j.Build, $j.Board
            }
            $cmd += ' && ninja -C {0}' -f $j.Build
            try {
                Write-Host ("  > [{0}] {1}" -f $j.Board, $j.Build) -ForegroundColor Cyan
                if ($DryRun) { Write-Host "    (DryRun) cmd /c $cmd" }
                else {
                    cmd /c $cmd
                    if ($LASTEXITCODE -ne 0) { throw "编译失败（exit=$LASTEXITCODE）" }
                    $elf = Join-Path $buildDir 'output\demo.elf'
                    if (Test-Path $elf) { Write-Host ("  elf: {0}" -f $elf) -ForegroundColor Green }
                }
            } catch { $failed += "$($j.Board): $($_.Exception.Message)" }
        }
    }
}

# ------------------------------------------------------------ 汇总
Section "结果"
if ($failed.Count -eq 0) {
    Write-Host '  全部成功。' -ForegroundColor Green
    if ($Target -in @('host', 'all')) { Write-Host "  上位机: tool\usb6in1_host\src-tauri\target\release\usb6in1_host.exe" }
    if ($Target -in @('firmware', 'all')) {
        Write-Host "  固件:   software\usb6in1_converter\build\hpm5300evk_flash_xip_debug\output\demo.elf"
        Write-Host "          software\usb6in1_slave\build\hpm6e00evk_flash_xip_debug\output\demo.elf"
    }
} else {
    Write-Host '  失败项:' -ForegroundColor Red
    $failed | ForEach-Object { Write-Host "    - $_" -ForegroundColor Red }
    exit 1
}
