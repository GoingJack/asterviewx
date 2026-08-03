[CmdletBinding()]
param(
  [ValidateSet('Debug', 'Release')]
  [string]$Configuration = 'Release',
  [string]$QtRoot = 'C:\Qt\5.15.16\msvc2019_64',
  [string]$VlcRoot = '',
  [string]$BuildDirectory = '',
  [Parameter(ValueFromRemainingArguments = $true)]
  [string[]]$Media
)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $VlcRoot) { $VlcRoot = Join-Path $projectRoot 'third_party\vlc-3.0.23' }
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $projectRoot 'build-vs' }
$QtRoot = (Resolve-Path $QtRoot).Path
$VlcRoot = (Resolve-Path $VlcRoot).Path
$releaseDirectory = Join-Path $BuildDirectory $Configuration
$executable = Join-Path $releaseDirectory 'asterviewx.exe'
if (-not (Test-Path $executable)) {
  throw "Executable not found. Build first: scripts\build-windows.ps1"
}

# Deploy from the selected x64 Qt kit directly.  This avoids resolving an
# incompatible Qt DLL that may already exist in the output directory.
$qtDlls = 'Qt5Core.dll', 'Qt5Gui.dll', 'Qt5Widgets.dll', 'Qt5Svg.dll', 'Qt5OpenGL.dll',
  'D3Dcompiler_47.dll', 'libEGL.dll', 'libGLESv2.dll', 'opengl32sw.dll'
foreach ($dll in $qtDlls) {
  $source = Join-Path $QtRoot "bin\$dll"
  if (Test-Path $source) { Copy-Item $source $releaseDirectory -Force }
}
foreach ($pluginDirectory in 'platforms', 'styles', 'iconengines', 'imageformats') {
  $source = Join-Path $QtRoot "plugins\$pluginDirectory"
  if (Test-Path $source) {
    $destination = Join-Path $releaseDirectory $pluginDirectory
    New-Item -ItemType Directory -Force -Path $destination | Out-Null
    Get-ChildItem $source | Copy-Item -Destination $destination -Recurse -Force
  }
}

Get-ChildItem $VlcRoot -Filter '*.dll' -File | Copy-Item -Destination $releaseDirectory -Force
Copy-Item (Join-Path $VlcRoot 'plugins') (Join-Path $releaseDirectory 'plugins') -Recurse -Force

Push-Location $releaseDirectory
try {
  & $executable @Media
} finally {
  Pop-Location
}
