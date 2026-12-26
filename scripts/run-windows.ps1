[CmdletBinding()]
param(
  [ValidateSet('Debug', 'Release')]
  [string]$Configuration = 'Release',
  [string]$QtRoot = 'C:\Qt\5.15.16\msvc2019_64',
  [string]$VlcRoot = '',
  [string]$BuildDirectory = '',
  [string]$FfmpegRoot = $env:FFMPEG_ROOT,
  [Parameter(ValueFromRemainingArguments = $true)]
  [string[]]$Media
)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $VlcRoot) { $VlcRoot = Join-Path $projectRoot 'third_party\vlc-3.0.23' }
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $projectRoot 'build-vs' }
$QtRoot = (Resolve-Path $QtRoot).Path
$VlcRoot = (Resolve-Path $VlcRoot).Path
$releaseDirectory = Join-Path (Resolve-Path -LiteralPath $BuildDirectory).Path $Configuration
$executable = Join-Path $releaseDirectory 'asterviewx.exe'
if (-not (Test-Path -LiteralPath $executable)) {
  throw "Executable not found. Build first: scripts\build-windows.ps1"
}

if (-not $FfmpegRoot) { $FfmpegRoot = Join-Path $projectRoot 'third_party\ffmpeg-7.1.1-msvc-x64' }
& (Join-Path $PSScriptRoot 'deploy-windows.ps1') -Destination $releaseDirectory `
  -QtRoot $QtRoot -VlcRoot $VlcRoot -FfmpegRoot $FfmpegRoot -Configuration $Configuration

# Keep the caller's working directory so relative media paths still resolve.
& $executable @Media
