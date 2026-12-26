[CmdletBinding()]
param(
  [Parameter(Mandatory)][string]$Destination,
  [Parameter(Mandatory)][string]$QtRoot,
  [Parameter(Mandatory)][string]$VlcRoot,
  [Parameter(Mandatory)][string]$FfmpegRoot,
  [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release'
)

$ErrorActionPreference = 'Stop'
$Destination = (Resolve-Path -LiteralPath $Destination).Path
$major = if (Test-Path -LiteralPath (Join-Path $QtRoot 'bin\Qt6Core.dll')) { '6' } else { '5' }
$suffix = if ($Configuration -eq 'Debug') { 'd' } else { '' }
$modules = 'Core', 'Gui', 'Widgets', 'Svg', 'OpenGL', 'Network'
if ($major -eq '6') { $modules += 'OpenGLWidgets' }
if (Test-Path -LiteralPath (Join-Path $Destination 'asterviewx_tests.exe')) { $modules += 'Test' }

function Copy-RuntimeFile([string]$Source, [string]$TargetDirectory) {
  $sourceInfo = Get-Item -LiteralPath $Source
  $path = Join-Path $TargetDirectory $sourceInfo.Name
  if (Test-Path -LiteralPath $path) {
    $installed = Get-Item -LiteralPath $path
    if ($installed.Length -eq $sourceInfo.Length -and $installed.LastWriteTimeUtc -eq $sourceInfo.LastWriteTimeUtc) { return }
  }
  Copy-Item -LiteralPath $Source -Destination $TargetDirectory -Force
}

foreach ($module in $modules) {
  Copy-RuntimeFile (Join-Path $QtRoot "bin\Qt$major$module$suffix.dll") $Destination
}
foreach ($dll in 'D3Dcompiler_47.dll', "libEGL$suffix.dll", "libGLESv2$suffix.dll", 'opengl32sw.dll', 'dxcompiler.dll', 'dxil.dll') {
  $source = Join-Path $QtRoot "bin\$dll"
  if (Test-Path -LiteralPath $source) { Copy-RuntimeFile $source $Destination }
}
foreach ($directory in 'platforms', 'styles', 'iconengines', 'imageformats') {
  $source = Join-Path $QtRoot "plugins\$directory"
  if (Test-Path -LiteralPath $source) {
    $target = Join-Path $Destination $directory
    New-Item -ItemType Directory -Path $target -Force | Out-Null
    Get-ChildItem -LiteralPath $source -Filter '*.dll' -File | ForEach-Object {
      $isDebugPlugin = $_.BaseName.EndsWith('d') -and `
        (Test-Path -LiteralPath (Join-Path $source ($_.BaseName.Substring(0, $_.BaseName.Length - 1) + '.dll')))
      if ($isDebugPlugin -eq ($Configuration -eq 'Debug')) {
        Copy-RuntimeFile $_.FullName $target
      }
    }
  }
}
foreach ($lib in 'avcodec', 'avformat', 'avutil', 'swscale', 'swresample') {
  if (-not (Get-ChildItem -LiteralPath (Join-Path $FfmpegRoot 'bin') -File -Filter "$lib-*.dll")) {
    throw "Missing $lib DLL in $FfmpegRoot\bin"
  }
}
Get-ChildItem -LiteralPath (Join-Path $FfmpegRoot 'bin') -File -Filter '*.dll' | ForEach-Object {
  Copy-RuntimeFile $_.FullName $Destination
}
foreach ($dll in 'libvlc.dll', 'libvlccore.dll') {
  Copy-RuntimeFile (Join-Path $VlcRoot $dll) $Destination
}
$pluginRoot = (Resolve-Path -LiteralPath (Join-Path $VlcRoot 'plugins')).Path
Get-ChildItem -LiteralPath $pluginRoot -Recurse -File | ForEach-Object {
  $target = Join-Path $Destination ('plugins' + $_.DirectoryName.Substring($pluginRoot.Length))
  if (-not (Test-Path -LiteralPath $target)) { New-Item -ItemType Directory -Path $target -Force | Out-Null }
  Copy-RuntimeFile $_.FullName $target
}
