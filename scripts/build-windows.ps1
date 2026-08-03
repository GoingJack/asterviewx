[CmdletBinding()]
param(
  [ValidateSet('Debug', 'Release')]
  [string]$Configuration = 'Release',
  [string]$QtRoot = 'C:\Qt\5.15.16\msvc2019_64',
  [string]$VlcRoot = '',
  [string]$BuildDirectory = ''
)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $VlcRoot) { $VlcRoot = Join-Path $projectRoot 'third_party\vlc-3.0.23' }
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $projectRoot 'build-vs' }
$QtRoot = (Resolve-Path $QtRoot).Path
$VlcRoot = (Resolve-Path $VlcRoot).Path

if (-not (Test-Path (Join-Path $QtRoot 'lib\Qt5Widgets.lib'))) {
  throw "Qt MSVC x64 kit was not found: $QtRoot"
}
if (-not (Test-Path (Join-Path $VlcRoot 'sdk\lib\libvlc.lib'))) {
  throw "VLC x64 SDK was not found: $VlcRoot"
}

cmake -S $projectRoot -B $BuildDirectory -G 'Visual Studio 17 2022' -A x64 `
  "-DCMAKE_PREFIX_PATH=$QtRoot" "-DVLC_ROOT=$VlcRoot"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build $BuildDirectory --config $Configuration --parallel
exit $LASTEXITCODE
