[CmdletBinding()]
param(
    [string]$SdkRoot = '',
    [string]$OutputDir = '',
    [string]$Version = '0.2.0'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $SdkRoot) {
    $SdkRoot = 'C:\Users\dfolg\Documents\Adventure Time Pirates of the Enchiridion\VitaPort\vitasdk'
}
if (-not $OutputDir) { $OutputDir = Join-Path $root 'dist' }
$SdkRoot = [IO.Path]::GetFullPath($SdkRoot)
$build = Join-Path $root 'build\app'
$vgBuild = Join-Path $build 'vitagxm'
$tmp = Join-Path $root '.tmp'
$vgRoot = Join-Path $root 'third_party\vitagxm'
$liveHostSrc = Join-Path $root 'firmware\live\host\rtlsdr_host.c'
$liveHostYml = Join-Path $root 'firmware\live\host\rtlsdr_host.yml'
$titleId = 'RTLV00002'
$title = 'RTL-SDR Vita'
$vpkName = "rtlsdr-vita-$Version.vpk"

New-Item -ItemType Directory -Force -Path $build, $vgBuild, $OutputDir, $tmp | Out-Null
$env:VITASDK = $SdkRoot
$env:PATH = (Join-Path $SdkRoot 'bin') + ';' + $env:PATH
$env:TEMP = $tmp; $env:TMP = $tmp; $env:TMPDIR = $tmp

$gcc = Join-Path $SdkRoot 'bin\arm-vita-eabi-gcc.exe'
$ar = Join-Path $SdkRoot 'bin\arm-vita-eabi-ar.exe'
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

$commonFlags = @(
    '-std=gnu11', '-Os', '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-unused-function',
    '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard',
    '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-fno-jump-tables',
    '-ffunction-sections', '-fdata-sections', '-Wl,-q'
)

$vgLib = Join-Path $vgBuild 'libVitaGXM.a'
$vgSources = Get-ChildItem (Join-Path $vgRoot 'src') -Filter 'vgxm_*.c' | Sort-Object Name
$vgObjects = @()
$needLib = -not (Test-Path -LiteralPath $vgLib)
foreach ($s in $vgSources) {
    $obj = Join-Path $vgBuild ($s.BaseName + '.o')
    $vgObjects += $obj
    if (-not (Test-Path -LiteralPath $obj) -or ($s.LastWriteTimeUtc -gt (Get-Item -LiteralPath $obj).LastWriteTimeUtc)) {
        Invoke-Tool -Tool $gcc -LogName ('vg-' + $s.BaseName) -Arguments ($commonFlags + @(
            "-I$vgRoot\include", "-I$vgRoot\src", '-c', $s.FullName, '-o', $obj
        )) | Out-Null
        $needLib = $true
    }
}
if ($needLib) {
    if (Test-Path -LiteralPath $vgLib) { Remove-Item -LiteralPath $vgLib -Force }
    $arOut = & $ar rcs $vgLib @vgObjects 2>&1
    if ($LASTEXITCODE -ne 0) { throw "VitaGXM archive failed: $arOut" }
}

$objects = @()
foreach ($name in @('dsp.c', 'ui.c', 'audio.c', 'rtlsdr_vita.c', 'rtlsdr\tuner_r82xx.c', 'main.c')) {
    $src = Join-Path $root ('app\src\' + $name)
    $obj = Join-Path $build ([IO.Path]::GetFileName($name) + '.o')
    $objects += $obj
    Invoke-Tool -Tool $gcc -LogName ('app-' + $name.Replace('\', '-')) -Arguments ($commonFlags + @(
        "-I$root\app\src", "-I$root\app\src\rtlsdr", "-I$root\shared", "-I$vgRoot\include", '-c', $src, '-o', $obj
    )) | Out-Null
}

# Live SceUsbd kernel helper: USB host setup, RTL2832U register init, bulk ring.
$hostObj = Join-Path $build 'rtlsdr_host.o'
Invoke-Tool -Tool $gcc -LogName 'host-compile' -Arguments ($commonFlags + @(
    '-nostdlib', "-I$root\shared", '-c', $liveHostSrc, '-o', $hostObj
)) | Out-Null
$hostElf = Join-Path $build 'rtlsdr_host.elf'
Invoke-Tool -Tool $gcc -LogName 'host-link' -Arguments @(
    '-nostdlib', '-Wl,-q,-gc-sections,--undefined=module_stop', $hostObj, '-o', $hostElf,
    '-lSceCpuForDriver_stub', '-lSceSysmemForDriver_stub', '-lSceIofilemgrForDriver_stub',
    '-lSceThreadmgrForDriver_stub', '-lSceSysclibForDriver_stub',
    '-lSceUsbdForDriver_stub', '-lSceUsbServForDriver_stub'
) | Out-Null
$hostVelf = Join-Path $build 'rtlsdr_host.velf'
Invoke-Tool -Tool $elfCreate -LogName 'host-elf-create' -Arguments @('-e', $liveHostYml, $hostElf, $hostVelf) | Out-Null
$hostSelf = Join-Path $build 'rtlsdr_host.skprx'
Invoke-Tool -Tool $makeFself -LogName 'host-make-fself' -Arguments @('-c', $hostVelf, $hostSelf) | Out-Null
Copy-Item -LiteralPath $hostSelf -Destination (Join-Path $OutputDir 'rtlsdr_host.skprx') -Force

$elf = Join-Path $build 'rtlsdr-vita.elf'
Invoke-Tool -Tool $gcc -LogName 'app-link' -Arguments (@(
    '-Os', '-Wl,-q,-gc-sections'
) + $objects + @(
    $vgLib, '-o', $elf,
    '-lSceGxm_stub', '-lSceDisplay_stub', '-lSceKernelDmacMgr_stub', '-lSceSysmodule_stub',
    '-lSceCtrl_stub', '-lSceLibKernel_stub', '-lScePower_stub', '-lSceIofilemgr_stub', '-lSceAudio_stub',
    '-lSceSysmem_stub', '-ltaihen_stub',
    '-lc', '-lm'
)) | Out-Null

$velf = Join-Path $build 'rtlsdr-vita.velf'
Invoke-Tool -Tool $elfCreate -LogName 'app-elf-create' -Arguments @($elf, $velf) | Out-Null
$eboot = Join-Path $build 'eboot.bin'
Invoke-Tool -Tool $makeFself -LogName 'app-make-fself' -Arguments @('-c', $velf, $eboot) | Out-Null
$param = Join-Path $build 'param.sfo'
Invoke-Tool -Tool $mksfo -LogName 'app-mksfo' -Arguments @(
    '-s', "TITLE_ID=$titleId", '-s', 'APP_VER=01.00', '-s', 'VERSION=01.00',
    '-d', 'ATTRIBUTE2=12', $title, $param
) | Out-Null

$icon = Join-Path $root 'assets\icon0.png'
$outVpk = Join-Path $OutputDir $vpkName
if (Test-Path -LiteralPath $outVpk) { Remove-Item -LiteralPath $outVpk -Force }
$packArgs = @('-s', $param, '-b', $eboot, '-a', "$hostSelf=rtlsdr_host.skprx")
if (Test-Path -LiteralPath $icon) { $packArgs += @('-a', "$icon=sce_sys/icon0.png") }
$pic0 = Join-Path $root 'assets\pic0.png'
if (Test-Path -LiteralPath $pic0) { $packArgs += @('-a', "$pic0=sce_sys/pic0.png") }
$liveareaDir = Join-Path $root 'assets\livearea\contents'
if (Test-Path -LiteralPath $liveareaDir) {
    foreach ($name in @('bg.png', 'startup.png', 'template.xml')) {
        $item = Join-Path $liveareaDir $name
        if (Test-Path -LiteralPath $item) {
            $packArgs += @('-a', "$item=sce_sys/livearea/contents/$name")
        }
    }
}
$packArgs += $outVpk
Invoke-Tool -Tool $pack -LogName 'app-pack-vpk' -Arguments $packArgs | Out-Null

$hash = (Get-FileHash -LiteralPath $outVpk -Algorithm SHA256).Hash.ToLowerInvariant()
$record = [ordered]@{
    name = $title
    version = $Version
    titleId = $titleId
    generatedUtc = (Get-Date).ToUniversalTime().ToString('o')
    renderer = 'native sceGxm via vendored MIT VitaGXM helper (prebaked GXP shaders, no runtime shader compiler)'
    vpk = $outVpk
    vpkBytes = (Get-Item -LiteralPath $outVpk).Length
    vpkSha256 = $hash
    hostSha256 = (Get-FileHash -LiteralPath $hostSelf -Algorithm SHA256).Hash.ToLowerInvariant()
    hardwareVerified = $false
    notes = @(
        'Stock 333 MHz RTL-SDR Vita development build: live 1.024 MS/s R820T2 path, assisted reconnect, numeric frequency entry, automatic FM/AM audio and gradient spectrum.',
        'D-pad up/down selects a field; left/right adjusts. CENTER is edge-triggered one-step. TRIANGLE opens digit frequency entry. SQUARE toggles audio.',
        'Manual gain and sample bandwidth are locked.',
        'Graph offset is vertical trace placement. PPM correction is separate. R820T does not support librtlsdr LO offset tuning.',
        'A rebuild changes the VPK hash; hardware verification applies only to the matching artifact.'
    )
}
New-Item -ItemType Directory -Force -Path (Join-Path $root 'reports') | Out-Null
$record | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $root 'reports\app-demo-build.json') -Encoding UTF8
Write-Host "Built $vpkName ($($record.vpkBytes) bytes)"
Write-Host "Title ID $titleId; SHA-256 $hash"
