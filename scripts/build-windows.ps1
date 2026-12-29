[CmdletBinding()]
param(
  [ValidateSet('Debug', 'Release')]
  [string]$Configuration = 'Release',
  [string]$QtRoot = 'C:\Qt\5.15.16\msvc2019_64',
  [string]$VlcRoot = '',
  [string]$BuildDirectory = '',
  [string]$FfmpegRoot = $env:FFMPEG_ROOT,
  [switch]$SkipOcrBuild,
  [switch]$Test,
  [switch]$DesktopTest,
  [switch]$Package
)

$ErrorActionPreference = 'Stop'
if ($Package -and $Configuration -ne 'Release') { throw 'Use Release to create a runnable package.' }
if ($Package -and $SkipOcrBuild) { throw 'Windows packages include the offline OCR engine.' }
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $VlcRoot) { $VlcRoot = Join-Path $projectRoot 'third_party\vlc-3.0.23' }
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $projectRoot 'build-vs' }
if (-not $FfmpegRoot) { $FfmpegRoot = Join-Path $projectRoot 'third_party\ffmpeg-7.1.1-msvc-x64' }
$QtRoot = (Resolve-Path -LiteralPath $QtRoot).Path
$VlcRoot = (Resolve-Path -LiteralPath $VlcRoot).Path
$FfmpegRoot = (Resolve-Path -LiteralPath $FfmpegRoot).Path

if (-not (Get-ChildItem -LiteralPath (Join-Path $QtRoot 'lib') -File -Filter 'Qt?Widgets.lib')) {
  throw "Qt MSVC x64 kit was not found: $QtRoot"
}
foreach ($item in 'sdk\lib\libvlc.lib','sdk\include\vlc\libvlc.h','libvlc.dll','libvlccore.dll','plugins') {
  if (-not (Test-Path -LiteralPath (Join-Path $VlcRoot $item))) {
    throw "Missing VLC SDK file or directory: $VlcRoot\$item"
  }
}
foreach ($item in 'include\libavcodec\avcodec.h','lib\avformat.lib','lib\avcodec.lib','lib\avutil.lib','lib\swscale.lib','lib\swresample.lib','bin') {
  if (-not (Test-Path -LiteralPath (Join-Path $FfmpegRoot $item))) {
    throw "Missing FFmpeg SDK file or directory: $FfmpegRoot\$item"
  }
}
$testing = if ($Test -or $DesktopTest) { 'ON' } else { 'OFF' }
$qt6 = Test-Path -LiteralPath (Join-Path $QtRoot 'lib\Qt6Widgets.lib')
$packageOptions = @()
if ($Package) { $packageOptions += '-DASTER_SPEECH=ON' }
cmake -S $projectRoot -B $BuildDirectory -G 'Visual Studio 17 2022' -A x64 `
  "-DCMAKE_PREFIX_PATH=$QtRoot" "-DVLC_ROOT=$VlcRoot" "-DFFMPEG_ROOT=$FfmpegRoot" `
  "-DASTER_BUILD_APP=ON" "-DBUILD_TESTING=$testing" "-DCMAKE_DISABLE_FIND_PACKAGE_Qt6=$(-not $qt6)" @packageOptions
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build $BuildDirectory --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& (Join-Path $PSScriptRoot 'deploy-windows.ps1') -Destination (Join-Path $BuildDirectory $Configuration) `
  -QtRoot $QtRoot -VlcRoot $VlcRoot -FfmpegRoot $FfmpegRoot -Configuration $Configuration
$packageDirectory = Join-Path $projectRoot 'dist\AsterViewX'
if (-not $SkipOcrBuild) {
  $destinations = @(Join-Path $BuildDirectory $Configuration)
  if ($Package) { $destinations += $packageDirectory }
  & (Join-Path $PSScriptRoot 'build-ocr-windows.ps1') -Destination $destinations
}
if ($Test) {
  ctest --test-dir $BuildDirectory -C $Configuration --output-on-failure
  if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
if ($DesktopTest) {
  # Keep clipboard, global hotkey and desktop capture tests out of this session.
  $cases = @(
    'commonWindowFrame', 'minimumWindowSize', 'fileSearchIntegration',
    'recordingLayout', 'settingsLayout', 'libraryLayout', 'independentImages',
    'previewMenus', 'playbackSettings'
  )
  if ($env:ASTERVIEWX_TEST_MEDIA) {
    $cases += @(
      'librarySearchWidth', 'independentVideos', 'playerControls', 'playbackArrowFocus',
      'playbackTrackMenus', 'playbackRateControl', 'rendererTransitions'
    )
  } else {
    Write-Warning 'Set ASTERVIEWX_TEST_MEDIA to the test fixtures directory to include video playback.'
  }
  $platform = $env:QT_QPA_PLATFORM
  $desktop = $env:ASTERVIEWX_TEST_DESKTOP
  try {
    $env:QT_QPA_PLATFORM = 'windows'
    $env:ASTERVIEWX_TEST_DESKTOP = '1'
    $runner = Join-Path (Join-Path $BuildDirectory $Configuration) 'asterviewx_desktop_tests.exe'
    & $runner -v1 @cases
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
  } finally {
    $env:QT_QPA_PLATFORM = $platform
    $env:ASTERVIEWX_TEST_DESKTOP = $desktop
  }
}
if ($Package) {
  New-Item -ItemType Directory -Path $packageDirectory -Force | Out-Null
  Copy-Item -LiteralPath (Join-Path $BuildDirectory 'Release\asterviewx.exe') -Destination $packageDirectory -Force
  Copy-Item -LiteralPath (Join-Path $BuildDirectory 'Release\speech') -Destination $packageDirectory -Recurse -Force
  & (Join-Path $PSScriptRoot 'deploy-windows.ps1') -Destination $packageDirectory `
    -QtRoot $QtRoot -VlcRoot $VlcRoot -FfmpegRoot $FfmpegRoot -Configuration Release
  Write-Output "AsterViewX is ready in $packageDirectory"
}
