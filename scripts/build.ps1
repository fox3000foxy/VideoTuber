[CmdletBinding()]
param(
    [string]$ObsSource = "",
    [string]$FFmpegSource = "",
    [string]$BuildDirectory = "",
    [string]$DistDirectory = ""
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (!$BuildDirectory) { $BuildDirectory = Join-Path $root 'build' }
if (!$DistDirectory) { $DistDirectory = Join-Path $root 'dist' }
$BuildDirectory = [IO.Path]::GetFullPath($BuildDirectory)
$DistDirectory = [IO.Path]::GetFullPath($DistDirectory)

function Run-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program exited with code $LASTEXITCODE" }
}
function Get-Headers([string]$Path, [string]$Name, [string]$Url, [string]$Tag, [string]$Commit) {
    if ($Path) { return (Resolve-Path $Path).Path }
    $deps = Join-Path $root '.deps'
    New-Item -ItemType Directory -Force $deps | Out-Null
    $repo = Join-Path $deps $Name
    if (!(Test-Path $repo)) {
        Run-Checked 'git' @('clone','--depth','1','--branch',$Tag,$Url,$repo) | Out-Host
    }
    $actual = (& git -C $repo rev-parse HEAD).Trim()
    if ($LASTEXITCODE -ne 0 -or $actual -ne $Commit) { throw "Unexpected commit for $Name ($actual)" }
    return $repo
}

Get-Command cl.exe,lib.exe -ErrorAction Stop | Out-Null
$ObsSource = Get-Headers $ObsSource 'obs-studio' 'https://github.com/obsproject/obs-studio.git' '33.0.3' 'f2aa9ce69caa7239ef26660b5889de4f53d9880e'
$FFmpegSource = Get-Headers $FFmpegSource 'ffmpeg' 'https://github.com/FFmpeg/FFmpeg.git' 'n8.0.1' '894da5ca7d742e4429ffb2af534fcda0103ef593'
$obsHeaders = Join-Path $ObsSource 'libobs'
$generated = Join-Path $BuildDirectory 'generated'
New-Item -ItemType Directory -Force $BuildDirectory,$DistDirectory,(Join-Path $generated 'libavutil') | Out-Null
@'
#pragma once
#define OBS_RELEASE_CANDIDATE 0
#define OBS_BETA 0
'@ | Set-Content -Encoding Ascii (Join-Path $generated 'obsconfig.h')
@'
#ifndef AVUTIL_AVCONFIG_H
#define AVUTIL_AVCONFIG_H
#define AV_HAVE_BIGENDIAN 0
#define AV_HAVE_FAST_UNALIGNED 1
#endif
'@ | Set-Content -Encoding Ascii (Join-Path $generated 'libavutil\avconfig.h')
$libs = @()
foreach ($name in @('obs','avformat-62','avcodec-62','avutil-60','swscale-9')) {
    $def = Join-Path $root "imports\$name.def"
    $lib = Join-Path $BuildDirectory "$name.lib"
    Run-Checked 'lib.exe' @('/nologo','/machine:x64',"/def:$def","/out:$lib")
    $libs += $lib
}
$dll = Join-Path $BuildDirectory 'videotuber.dll'
Push-Location $BuildDirectory
try {
    $args = @('/nologo','/std:c++17','/EHsc','/O2','/MT','/LD','/utf-8',
        "/I$generated","/I$obsHeaders","/I$FFmpegSource",
        (Join-Path $root 'src\videotuber.cpp')) + $libs + @('user32.lib') + @('/link',"/OUT:$dll","/IMPLIB:$(Join-Path $BuildDirectory 'videotuber.lib')")
    Run-Checked 'cl.exe' $args
} finally {
    Pop-Location
}

$package = Join-Path $BuildDirectory 'package'
if (Test-Path $package) { Remove-Item $package -Recurse -Force }
$plugin = Join-Path $package 'videotuber'
New-Item -ItemType Directory -Force $plugin,(Join-Path $plugin 'data') | Out-Null
Copy-Item $dll (Join-Path $plugin 'videotuber.dll') -Force
$detectorExe = Join-Path $DistDirectory 'videotuber-detect.exe'
if (Test-Path $detectorExe) {
    Copy-Item $detectorExe (Join-Path $plugin 'videotuber-detect.exe') -Force
    Write-Host 'Including optional standalone mouth detector'
}
Copy-Item (Join-Path $root 'LICENSE') (Join-Path $plugin 'LICENSE.txt') -Force
Copy-Item (Join-Path $root 'THIRD_PARTY_NOTICES.md') (Join-Path $plugin 'data\THIRD_PARTY_NOTICES.txt') -Force
'VideoTuber uses the OBS and FFmpeg libraries provided by the installed OBS Studio.' | Set-Content -Encoding Ascii (Join-Path $plugin 'data\README.txt')
$zip = Join-Path $DistDirectory 'VideoTuber-windows-x64.zip'
Compress-Archive -Path $plugin -DestinationPath $zip -Force
Copy-Item $dll (Join-Path $DistDirectory 'videotuber.dll') -Force
Get-FileHash $zip,(Join-Path $DistDirectory 'videotuber.dll') -Algorithm SHA256 |
    ForEach-Object { "$($_.Hash.ToLowerInvariant())  $([IO.Path]::GetFileName($_.Path))" } |
    Set-Content -Encoding Ascii (Join-Path $DistDirectory 'SHA256SUMS.txt')
Write-Host "Release files: $DistDirectory"
