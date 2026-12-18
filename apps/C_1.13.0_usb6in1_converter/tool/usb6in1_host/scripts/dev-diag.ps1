<#
.SYNOPSIS
    usb6in1_host 的 tauri dev 启动诊断脚本。

.DESCRIPTION
    针对 "failed to create webview: WebView2 error: HRESULT(0x800700AA) 请求的资源在使用中"
    这一现象，收集所有与路径/环境有关的持久性因素，并可选择清理后启动。

    与"换盘/换目录就好"这一现象相关的可疑项，脚本都会打印：
      - exe 与目录的 NTFS 属性（压缩 / 加密 / 稀疏）
      - 文件是否带"来自网络"的安全标记（Zone.Identifier）
      - 目录 ACL 所有者 / 是否在 OneDrive 等同步目录下
      - WebView2 user data folder（UDF）的位置、大小、最后写入时间、是否可写
      - 残留进程（usb6in1_host / msedgewebview2 / node / cargo）
      - Vite 端口 5173 是否被占用
      - WEBVIEW2_* 等环境变量

.PARAMETER Run
    诊断后执行 `npm run tauri dev`（默认只诊断，不启动）。

.PARAMETER Clean
    启动前杀掉残留进程，并把被占用的 EBWebView 改名（保留为 EBWebView.stale-<时间>）。

.EXAMPLE
    .\scripts\dev-diag.ps1
        只做诊断，输出到屏幕和 scripts\dev-diag.log

.EXAMPLE
    .\scripts\dev-diag.ps1 -Clean -Run
        清理残留进程 + 改名 UDF，然后启动 dev
#>
param(
    [switch]$Run,
    [switch]$Clean,
    [switch]$Probe,
    [switch]$DisableGpu
)

$ErrorActionPreference = 'Continue'
$HostRoot = Split-Path -Parent $PSScriptRoot          # ...\tool\usb6in1_host
$LogPath  = Join-Path $PSScriptRoot 'dev-diag.log'
$script:lines = New-Object System.Collections.Generic.List[string]

function Say([string]$text = '') {
    Write-Host $text
    $script:lines.Add($text)
}

function Section([string]$title) {
    Say ''
    Say ('=' * 72)
    Say "  $title"
    Say ('=' * 72)
}

function Try-Info([string]$label, [scriptblock]$probe) {
    try { Say ("  {0,-26} {1}" -f $label, (& $probe)) }
    catch { Say ("  {0,-26} <失败: {1}>" -f $label, $_.Exception.Message) }
}

# ---------------------------------------------------------------- 基本信息
Section "基本信息"
Say ("  时间:            {0}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
Say ("  主机:            {0}" -f $env:COMPUTERNAME)
Say ("  用户名:          {0}" -f $env:USERNAME)
Say ("  工程目录:        {0}" -f $HostRoot)
Say ("  脚本目录:        {0}" -f $PSScriptRoot)

$confPath = Join-Path $HostRoot 'src-tauri\tauri.conf.json'
$identifier = '<未找到>'
if (Test-Path $confPath) {
    try {
        $conf = Get-Content $confPath -Raw | ConvertFrom-Json
        $identifier = $conf.identifier
    } catch { $identifier = "<解析失败: $($_.Exception.Message)>" }
}
Say ("  identifier:      {0}" -f $identifier)

# ---------------------------------------------------------------- WebView2 运行时
Section "WebView2 运行时版本（崩溃常发生在这里）"
$wvKey = 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}'
$wvVer = '<未安装>'
if (Test-Path $wvKey) { $wvVer = (Get-ItemProperty $wvKey).pv }
Say ("  WebView2 Runtime: {0}" -f $wvVer)
$edgeVer = '<未安装>'
foreach ($d in @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application", "$env:ProgramFiles\Microsoft\Edge\Application")) {
    if (-not (Test-Path $d)) { continue }
    $v = Get-ChildItem $d -Directory | Where-Object { $_.Name -match '^\d+\.\d+\.\d+\.\d+$' } |
         Sort-Object Name -Descending | Select-Object -First 1
    if ($v) { $edgeVer = $v.Name; break }
}
Say ("  Edge 浏览器:      {0}" -f $edgeVer)
Say '  提示: 运行时版本落后于浏览器、或装的是 Canary/Dev 版运行时，是 msedge.dll 崩溃的常见原因。'

# ---------------------------------------------------------------- exe 与目录属性
Section "可执行文件 / 目录属性（换目录就好，重点看这里）"

$exe = Join-Path $HostRoot 'src-tauri\target\debug\usb6in1_host.exe'
Say ("  exe 路径:        {0}" -f $exe)
Say ("  exe 是否存在:    {0}" -f (Test-Path $exe))
if (Test-Path $exe) {
    $fi = Get-Item $exe -Force
    Say ("  exe 大小/时间:   {0:N0} B / {1}" -f $fi.Length, $fi.LastWriteTime)
    Say ("  exe 属性:        {0}" -f $fi.Attributes)
    Try-Info 'Zone.Identifier(网络来源标记)' {
        $z = Get-Content -Path $exe -Stream Zone.Identifier -ErrorAction Stop
        ($z -join ' | ')
    }
}

$target = Join-Path $HostRoot 'src-tauri\target'
foreach ($p in @($HostRoot, $target, (Split-Path $exe -Parent))) {
    if (-not (Test-Path $p)) { continue }
    Try-Info ("属性 " + (Split-Path $p -Leaf)) {
        $i = Get-Item $p -Force
        $a = $i.Attributes
        $flags = @()
        if ($a -band [IO.FileAttributes]::Compressed) { $flags += '压缩' }
        if ($a -band [IO.FileAttributes]::Encrypted)  { $flags += '加密' }
        if ($a -band [IO.FileAttributes]::SparseFile) { $flags += '稀疏' }
        if ($a -band [IO.FileAttributes]::Offline)    { $flags += '离线(云占位)' }
        if ($a -band [IO.FileAttributes]::ReparsePoint){ $flags += '重解析点(符号链接/挂载)' }
        if ($flags.Count -eq 0) { $flags += '正常' }
        "$($a.ToString())  => $($flags -join ',')"
    }
}

Try-Info '所在卷' {
    $d = (Get-Item $HostRoot).PSDrive
    "$($d.Name):  $($d.FileSystem)  根=$($d.Root)"
}
Try-Info 'ACL 所有者' {
    (Get-Acl $HostRoot).Owner
}
Try-Info '是否 OneDrive/同步目录' {
    if ($HostRoot -match 'OneDrive|Dropbox|坚果云|Nutstore') { '是（同步目录可能加锁）' } else { '否' }
}

# ---------------------------------------------------------------- WebView2 UDF
Section "WebView2 user data folder（UDF）"
Say "  说明: UDF 由 identifier 决定，固定在 %LOCALAPPDATA%，与工程放在哪个盘无关。"

$udfCandidates = @(
    (Join-Path $env:LOCALAPPDATA "$identifier\EBWebView"),
    (Join-Path $env:LOCALAPPDATA 'EBWebView')
)
foreach ($udf in $udfCandidates) {
    Say ("  --- {0}" -f $udf)
    if (-not (Test-Path $udf)) { Say "      不存在"; continue }
    $i = Get-Item $udf -Force
    Say ("      最后写入: {0}" -f $i.LastWriteTime)
    Try-Info '      大小(MB)' { [math]::Round((Get-ChildItem $udf -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum / 1MB, 1) }
    Try-Info '      可写测试' {
        $probe = Join-Path $udf ('.write-probe-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
        [IO.File]::WriteAllText($probe, 'x')
        Remove-Item $probe -Force
        '可写（目录未被锁）'
    }
    Try-Info '      改名测试(判断是否被占用)' {
        $tmp = "$udf.rename-probe"
        Rename-Item $udf $tmp -ErrorAction Stop
        Rename-Item $tmp $udf -ErrorAction Stop
        '可改名（未检测到占用）'
    }
}

Say ''
Say ("  WEBVIEW2_USER_DATA_FOLDER = {0}" -f $(if ($env:WEBVIEW2_USER_DATA_FOLDER) { $env:WEBVIEW2_USER_DATA_FOLDER } else { '<未设置>' }))
Say ("  WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = {0}" -f $(if ($env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS) { $env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS } else { '<未设置>' }))

# ---------------------------------------------------------------- 进程
Section "残留进程"
$names = @('usb6in1_host', 'msedgewebview2', 'node', 'cargo', 'rustc')
$procs = Get-Process -Name $names -ErrorAction SilentlyContinue
if (-not $procs) {
    Say '  无（已排除"残留进程占着 UDF"这一可能）'
} else {
    $procs | Sort-Object ProcessName | ForEach-Object {
        Say ("  {0,-18} PID={1,-7} 启动={2}" -f $_.ProcessName, $_.Id, $_.StartTime)
    }
}

# ---------------------------------------------------------------- 端口
Section "Vite 端口 5173"
Try-Info '监听状态' {
    $c = Get-NetTCPConnection -LocalPort 5173 -State Listen -ErrorAction SilentlyContinue
    if (-not $c) { '未被占用' } else { ($c | ForEach-Object { "PID=$($_.OwningProcess)" }) -join ',' }
}

# ---------------------------------------------------------------- 兼容性垫片（path 绑定、重启不掉）
Section "兼容性垫片 AppCompatFlags（按 exe 路径生效，重启不会消失）"
$layers = @(
    'HKCU:\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers',
    'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers'
)
$found = $false
foreach ($k in $layers) {
    if (-not (Test-Path $k)) { continue }
    try {
        $props = Get-ItemProperty $k
        foreach ($p in $props.PSObject.Properties) {
            if ($p.Name -match 'usb6in1|hpm_debug|tauri') {
                Say ("  {0}`n      => {1}" -f $p.Name, $p.Value)
                $found = $true
            }
        }
    } catch { }
}
if (-not $found) { Say '  无相关条目（已排除"Windows 给该 exe 打了兼容性垫片"这一可能）' }

# ---------------------------------------------------------------- 探针：用全新 UDF 直接启动 exe
if ($Probe) {
    Section "探针：用全新 UDF 直接启动 exe（不经过 npm / cargo）"
    if (-not (Test-Path $exe)) {
        Say '  exe 不存在，先构建（npm run tauri build 或 cargo build），已跳过'
    } else {
        $probeUdf = Join-Path $env:TEMP ("wv2-probe-" + (Get-Date -Format 'HHmmss'))
        New-Item -ItemType Directory -Path $probeUdf -Force | Out-Null
        Say ("  使用隔离的 UDF: {0}" -f $probeUdf)
        $env:WEBVIEW2_USER_DATA_FOLDER = $probeUdf
        Say '  观察 8 秒：存活 = 窗口正常；提前退出 = 崩溃（下面会打印退出码与耗时）'
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $proc = Start-Process -FilePath $exe -PassThru -ErrorAction SilentlyContinue
        if ($proc -and $proc.WaitForExit(8000)) {
            Say ("  结论: 进程在 {0:N1} 秒后退出，退出码 = {1}（0xC0000005=-1073741819 为访问越界崩溃）" -f `
                 $sw.Elapsed.TotalSeconds, $proc.ExitCode)
            Say '        => UDF 不是主因，问题在 exe / 依赖 DLL / 安全策略；请看下面的崩溃记录'
        } else {
            Say '  结论: 进程 8 秒后仍存活（窗口正常）=> 换 UDF 即可，问题出在旧 UDF（建议 -Clean）'
            $proc | Stop-Process -Force -ErrorAction SilentlyContinue
        }
        Remove-Item Env:\WEBVIEW2_USER_DATA_FOLDER -ErrorAction SilentlyContinue
        Remove-Item $probeUdf -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# ---------------------------------------------------------------- Windows 崩溃记录
Section "Windows 事件日志中的崩溃记录（最近 2 天，应用/WebView2 相关）"
Try-Info 'Application Error / WER' {
    $since = (Get-Date).AddDays(-2)
    $evts = Get-WinEvent -FilterHashtable @{
        LogName   = 'Application'
        StartTime = $since
        ProviderName = @('Application Error', 'Windows Error Reporting', '.NET Runtime', 'Application Hang')
    } -ErrorAction SilentlyContinue |
        Where-Object { $_.Message -match 'usb6in1|msedgewebview2|WebView2' } |
        Select-Object -First 6
    if (-not $evts) {
        '无相关记录'
    } else {
        ($evts | ForEach-Object {
            $msg = ($_.Message -split "`r?`n" | Select-Object -First 6) -join ' / '
            "[{0}] {1}: {2}" -f $_.TimeCreated.ToString('MM-dd HH:mm:ss'), $_.ProviderName, $msg
        }) -join "`n      "
    }
}

# ---------------------------------------------------------------- 清理（可选）
if ($Clean) {
    Section "清理"
    foreach ($n in @('usb6in1_host', 'msedgewebview2')) {
        $p = Get-Process -Name $n -ErrorAction SilentlyContinue
        if ($p) {
            $p | Stop-Process -Force -ErrorAction SilentlyContinue
            Say "  已结束进程: $n"
        }
    }
    foreach ($udf in $udfCandidates) {
        if (-not (Test-Path $udf)) { continue }
        try {
            $probe = Join-Path $udf ('.write-probe-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
            [IO.File]::WriteAllText($probe, 'x'); Remove-Item $probe -Force
            Say "  UDF 未被锁，保持原样: $udf"
        } catch {
            $bak = "$udf.stale-" + (Get-Date -Format 'yyyyMMdd-HHmmss')
            try { Rename-Item $udf $bak -ErrorAction Stop; Say "  UDF 被锁，已改名为: $bak" }
            catch { Say "  UDF 被锁且无法改名（有进程持有句柄）: $udf" }
        }
    }
}

# ---------------------------------------------------------------- 启动（可选）
Section "结论提示"
Say '  - 若"改名测试"失败 => UDF 被某个进程占用（杀软/索引器/其它实例）'
Say '  - 若目录属性出现 压缩/加密/离线 => WebView2 在该路径上创建文件会失败'
Say '  - 若 exe 带 Zone.Identifier => 可能被安全策略/沙箱限制'
Say '  - 若以上都正常但 dev 仍报 0x800700AA => 请把本日志(dev-diag.log)发出来'
Say ''
Say ("  日志已写入: {0}" -f $LogPath)
$script:lines | Set-Content -Path $LogPath -Encoding UTF8

if ($Run) {
    Section "启动 npm run tauri dev"
    if ($DisableGpu) {
        $env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = '--disable-gpu'
        Say '  已设置 WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS=--disable-gpu（绕过 GPU 相关崩溃）'
    }
    Push-Location $HostRoot
    try {
        & npm run tauri dev 2>&1 | Tee-Object -FilePath (Join-Path $PSScriptRoot 'dev-run.log') -Append
    } finally {
        Pop-Location
    }
} else {
    Say '  （未启动；加 -Run 可诊断后直接启动，加 -Clean 可先清理）'
}
