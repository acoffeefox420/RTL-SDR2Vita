[CmdletBinding()]
param(
    [string]$SdkRoot = '',
    [string]$OutputDir = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $SdkRoot) {
    $SdkRoot = 'C:\Users\dfolg\Documents\Adventure Time Pirates of the Enchiridion\VitaPort\vitasdk'
}
if (-not $OutputDir) { $OutputDir = Join-Path $root 'dist' }
$SdkRoot = [IO.Path]::GetFullPath($SdkRoot)
$build = Join-Path $root 'build\gate0'
$tmp = Join-Path $root '.tmp'
$src = Join-Path $root 'firmware\gate0\src\main.c'
$hostSrc = Join-Path $root 'firmware\gate0\host\gate0_host.c'
$hostYml = Join-Path $root 'firmware\gate0\host\gate0_host.yml'
$fontInc = Join-Path $root 'third_party\font8x8'
$titleId = 'RTLV00001'
$version = '0.1.0'
$title = 'RTL-SDR Vita Gate 0 USB Probe'
$vpkName = "rtlsdr-vita-gate0-$version.vpk"

New-Item -ItemType Directory -Force -Path $build, $OutputDir, $tmp | Out-Null
$env:VITASDK = $SdkRoot
$env:PATH = (Join-Path $SdkRoot 'bin') + ';' + $env:PATH
$env:TEMP = $tmp; $env:TMP = $tmp; $env:TMPDIR = $tmp

$gcc = Join-Path $SdkRoot 'bin\arm-vita-eabi-gcc.exe'
$readelf = Join-Path $SdkRoot 'bin\arm-vita-eabi-readelf.exe'
$elfCreate = Join-Path $SdkRoot 'bin\vita-elf-create.exe'
$makeFself = Join-Path $SdkRoot 'bin\vita-make-fself.exe'
$mksfo = Join-Path $SdkRoot 'bin\vita-mksfoex.exe'
$pack = Join-Path $SdkRoot 'bin\vita-pack-vpk.exe'

function Invoke-Tool {
    param([string]$Tool, [string[]]$Arguments, [string]$LogName)
    $log = Join-Path $build ($LogName + '.log')
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    & $Tool @Arguments *> $log
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($code -ne 0) {
        Get-Content -LiteralPath $log -TotalCount 100 | ForEach-Object { Write-Host $_ }
        throw "$LogName failed with exit code $code (see $log)"
    }
    return $log
}

$obj = Join-Path $build 'main.o'
Invoke-Tool -Tool $gcc -LogName 'compile' -Arguments @(
    '-std=gnu11', '-Os', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-variable',
    '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard',
    '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-fno-jump-tables',
    '-ffunction-sections', '-fdata-sections', '-Wl,-q',
    "-I$fontInc", '-c', $src, '-o', $obj
) | Out-Null

# The Gate 0 host helper is a small kernel SceUsbd driver, loaded on demand
# from app0 by the user-mode probe. Build it before packaging the VPK.
$hostObj = Join-Path $build 'gate0_host.o'
Invoke-Tool -Tool $gcc -LogName 'host-compile' -Arguments @(
    '-std=gnu11', '-Os', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-variable',
    '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard', '-nostdlib',
    '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-fno-jump-tables',
    '-ffunction-sections', '-fdata-sections', '-Wl,-q',
    '-c', $hostSrc, '-o', $hostObj
) | Out-Null

$hostElf = Join-Path $build 'gate0_host.elf'
Invoke-Tool -Tool $gcc -LogName 'host-link' -Arguments @(
    '-nostdlib', '-Wl,-q,-gc-sections,--undefined=module_stop', $hostObj, '-o', $hostElf,
    '-lSceCpuForDriver_stub', '-lSceIofilemgrForDriver_stub', '-lSceThreadmgrForDriver_stub',
    '-lSceSysclibForDriver_stub', '-lSceUsbdForDriver_stub', '-lSceUsbServForDriver_stub'
) | Out-Null
$hostVelf = Join-Path $build 'gate0_host.velf'
Invoke-Tool -Tool $elfCreate -LogName 'host-elf-create' -Arguments @('-e', $hostYml, $hostElf, $hostVelf) | Out-Null
$hostSelf = Join-Path $build 'gate0_host.skprx'
Invoke-Tool -Tool $makeFself -LogName 'host-make-fself' -Arguments @('-c', $hostVelf, $hostSelf) | Out-Null
Copy-Item -LiteralPath $hostSelf -Destination (Join-Path $OutputDir 'gate0_host.skprx') -Force

$elf = Join-Path $build 'rtlsdr-gate0.elf'
Invoke-Tool -Tool $gcc -LogName 'link' -Arguments @(
    '-Os', '-Wl,-q,-gc-sections', $obj, '-o', $elf,
    '-lSceDisplay_stub', '-lScePower_stub', '-lSceUsbd_stub', '-lSceUsbServ_stub',
    '-lSceIofilemgr_stub', '-lSceKernelThreadMgr_stub', '-lSceLibKernel_stub',
    '-ltaihen_stub', '-lc', '-lm'
) | Out-Null

$velf = Join-Path $build 'rtlsdr-gate0.velf'
Invoke-Tool -Tool $elfCreate -LogName 'elf-create' -Arguments @($elf, $velf) | Out-Null

$eboot = Join-Path $build 'eboot.bin'
Invoke-Tool -Tool $makeFself -LogName 'make-fself' -Arguments @('-c', $velf, $eboot) | Out-Null

$param = Join-Path $build 'param.sfo'
Invoke-Tool -Tool $mksfo -LogName 'mksfo' -Arguments @(
    '-s', "TITLE_ID=$titleId", '-s', 'APP_VER=01.00', '-s', 'VERSION=01.00',
    '-d', 'ATTRIBUTE2=12', $title, $param
) | Out-Null

$icon = Join-Path $root 'assets\icon0.png'
$outVpk = Join-Path $OutputDir $vpkName
if (Test-Path -LiteralPath $outVpk) { Remove-Item -LiteralPath $outVpk -Force }
$packArgs = @('-s', $param, '-b', $eboot, '-a', "$hostSelf=gate0_host.skprx")
if (Test-Path -LiteralPath $icon) { $packArgs += @('-a', "$icon=sce_sys/icon0.png") }
$packArgs += $outVpk
Invoke-Tool -Tool $pack -LogName 'pack-vpk' -Arguments $packArgs | Out-Null

$hash = (Get-FileHash -LiteralPath $outVpk -Algorithm SHA256).Hash.ToLowerInvariant()
$record = [ordered]@{
    name = $title
    version = $version
    titleId = $titleId
    generatedUtc = (Get-Date).ToUniversalTime().ToString('o')
    target = 'PS Vita 3.65 HENkaku/taiHEN; PCH-2000; user-mode SceUsbd Gate 0'
    vpk = $outVpk
    vpkBytes = (Get-Item -LiteralPath $outVpk).Length
    vpkSha256 = $hash
    hostSha256 = (Get-FileHash -LiteralPath $hostSelf -Algorithm SHA256).Hash.ToLowerInvariant()
    hardwareVerified = $false
    notes = @(
        'Diagnostic only: direct display framebuffer, no GXM UI, no RF tuning, no bulk transfer.',
        'Installs no plugins and does not write to the RTL-SDR.',
        'Reads clocks, requests 500/222/166, activates accessory mode, calls sceUsbdInit, and polls devices.',
        'A rebuild changes the VPK hash; hardware verification applies only to the matching artifact.'
    )
}
$reports = Join-Path $root 'reports'
New-Item -ItemType Directory -Force -Path $reports | Out-Null
$reportPath = Join-Path $reports 'gate0-build.json'
$record | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $reportPath -Encoding UTF8
Write-Host "Built $vpkName ($($record.vpkBytes) bytes)"
Write-Host "Title ID $titleId; SHA-256 $hash"
