<#
.SYNOPSIS
    清理 C_1.13.0_usb6in1_converter 的构建产物，回收磁盘空间。

.DESCRIPTION
    默认清理两块：
      - 上位机：src-tauri\target（几 GB）、dist；可选用 -DropNodeModules 再删 node_modules
      - 固件：usb6in1_converter / usb6in1_slave 的 *_flash_xip_debug 构建目录

    默认会先把 release 的 exe 备份到 tool\usb6in1_host\out\，避免被一起删掉
    （--no-bundle 打出来的单文件程序，前端已内嵌，可直接运行）。

.PARAMETER Target
    host / firmware / all（默认 all）

.PARAMETER NoKeepExe
    不备份 release exe（直接一起删）

.PARAMETER DropNodeModules
    连 node_modules 一起删（下次开发需先 npm install）

.EXAMPLE
    .\clean.ps1                    # 清理全部构建产物（先备份 exe）
    .\clean.ps1 -Target host       # 只清上位机
    .\clean.ps1 -NoKeepExe        # 连 exe 一起删
    .\clean.ps1 -DropNodeModules   # 连开发依赖一起删（工程只剩源码）
#>
param(
    [ValidateSet('host', 'firmware', 'all')]
    [string]$Target = 'all',
    [switch]$NoKeepExe,
    [switch]$DropNodeModules
)

$ErrorActionPreference = 'Continue'
$Root = Split-Path -Parent $PSScriptRoot

function Section([string]$t) { Write-Host ''; Write-Host ('=' * 60); Write-Host "  $t"; Write-Host ('=' * 60) }
function SizeMB([string]$p) {
    if (-not (Test-Path $p)) { return 0 }
    $s = (Get-ChildItem $p -Recurse -File -Force -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum
    return [math]::Round($s / 1MB, 1)
}
function Remove-Target([string]$p) {
    $p = [System.IO.Path]::GetFullPath($p)
    if (-not $p.StartsWith($Root + [System.IO.Path]::DirectorySeparatorChar, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "清理路径超出工程目录: $p"
    }
    if (-not (Test-Path -LiteralPath $p)) { Write-Host ("  跳过（不存在）: {0}" -f $p.Replace($Root, '<proj>')); return 0 }
    $mb = SizeMB $p
    try {
        Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction Stop
        Write-Host ("  已删除: {0}  ({1} MB)" -f $p.Replace($Root, '<proj>'), $mb) -ForegroundColor Green
        return $mb
    } catch {
        Write-Host ("  删除失败: {0} -> {1}" -f $p.Replace($Root, '<proj>'), $_.Exception.Message) -ForegroundColor Red
        return 0
    }
}

$before = SizeMB $Root
$freed  = 0

if ($Target -in @('host', 'firmware', 'all')) {
    Section "清理构建产物"
}

# ------------------------------------------------------------ 上位机
if ($Target -in @('host', 'all')) {
    $hostDir = Join-Path $Root 'tool\usb6in1_host'
    $relExe  = Join-Path $hostDir 'src-tauri\target\release\usb6in1_host.exe'

    if (-not $NoKeepExe -and (Test-Path $relExe)) {
        $out = Join-Path $hostDir 'out'
        New-Item -ItemType Directory -Path $out -Force | Out-Null
        Copy-Item $relExe $out -Force
        Write-Host ("  已备份 release exe -> {0}  ({1:N2} MB)" -f $relExe.Replace($Root, '<proj>'), ((Get-Item $relExe).Length / 1MB)) -ForegroundColor Cyan
    }

    $env:PATH = "$env:USERPROFILE\.cargo\bin;$env:PATH"
    $manifest = Join-Path $hostDir 'src-tauri\Cargo.toml'
    if (Test-Path $manifest) {
        $targetDir = Join-Path $hostDir 'src-tauri\target'
        $mb = SizeMB $targetDir
        Push-Location (Join-Path $hostDir 'src-tauri')
        try {
            cargo clean 2>&1 | Out-Null
            if ($LASTEXITCODE -eq 0) { Write-Host ("  已清理 Rust 产物: {0} MB 回收" -f $mb) -ForegroundColor Green; $freed += $mb }
            else { Write-Host '  cargo clean 失败' -ForegroundColor Red }
        } finally { Pop-Location }
    }
    $freed += Remove-Target (Join-Path $hostDir 'dist')
    $freed += Remove-Target (Join-Path $hostDir 'logs')
    $freed += Remove-Target (Join-Path $hostDir 'src-tauri\logs')
    $freed += Remove-Target (Join-Path $hostDir 'src-tauri\gen')
    Get-ChildItem (Join-Path $hostDir 'scripts') -Filter '*.log' -ErrorAction SilentlyContinue |
        ForEach-Object { $freed += Remove-Target $_.FullName }

    if ($DropNodeModules) { $freed += Remove-Target (Join-Path $hostDir 'node_modules') }
}

# ------------------------------------------------------------ 固件
if ($Target -in @('firmware', 'all')) {
    if ($Target -eq 'firmware') { Section "清理构建产物" }
    foreach ($p in @(
            (Join-Path $Root 'software\usb6in1_converter\build'),
            (Join-Path $Root 'software\usb6in1_slave\build'),
            (Join-Path $Root 'software\usb6in1_converter\hpm5300evk_flash_xip_debug'),
            (Join-Path $Root 'software\usb6in1_slave\hpm5300evk_flash_xip_debug'),
            (Join-Path $Root 'software\usb6in1_slave\hpm6e00evk_flash_xip_debug'))) {
        $freed += Remove-Target $p
    }
}

# ------------------------------------------------------------ 汇总
Section "结果"
$after = SizeMB $Root
Write-Host ("  清理前: {0} MB" -f $before)
Write-Host ("  清理后: {0} MB" -f $after) -ForegroundColor Green
Write-Host ("  回收:   {0} MB" -f [math]::Round($before - $after, 1))
Write-Host '  提示: 从方案根目录执行 .\tool\build.ps1 重新构建'
