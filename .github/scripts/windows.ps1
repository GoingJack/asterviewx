$ErrorActionPreference = 'Stop'
$deps = Join-Path $env:RUNNER_TEMP 'media-sdk'
New-Item -ItemType Directory -Path $deps -Force | Out-Null

function Install-MediaArchive([string]$Url, [string]$Sha256) {
  $archive = Join-Path $deps (Split-Path -Leaf $Url)
  curl.exe --fail --location --retry 4 --output $archive $Url
  if ($LASTEXITCODE -ne 0) { throw "Download failed: $Url" }
  if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $Sha256) {
    throw "SHA-256 mismatch: $archive"
  }
  7z x $archive "-o$deps" -y -bso0
  if ($LASTEXITCODE -ne 0) { throw "Extraction failed: $archive" }
}

# VideoLAN ships the MSVC import libraries in the 7z distribution.
Install-MediaArchive 'https://download.videolan.org/pub/videolan/vlc/3.0.23/win64/vlc-3.0.23-win64.7z' `
  'eb4fd8a28291da73608c733786a09610fea865fbe94113bcb60b91c1ebb8404a'
Install-MediaArchive 'https://github.com/GyanD/codexffmpeg/releases/download/7.1.1/ffmpeg-7.1.1-full_build-shared.zip' `
  '9f28727e8b472a04c1d2e520aaa425dca82721b995139b35710091130ea6e699'

$vlc = Join-Path $deps 'vlc-3.0.23'
$ffmpeg = Join-Path $deps 'ffmpeg-7.1.1-full_build-shared'
$env:ASTERVIEWX_TEST_MEDIA = Join-Path $env:RUNNER_TEMP 'fixtures'
python tests/make_media.py $env:ASTERVIEWX_TEST_MEDIA --ffmpeg "$ffmpeg\bin\ffmpeg.exe"
if ($LASTEXITCODE -ne 0) { throw 'Could not generate test media' }
& ./scripts/build-windows.ps1 -QtRoot $env:QT_ROOT_DIR -VlcRoot $vlc -FfmpegRoot $ffmpeg -Test -Package
if ($LASTEXITCODE -ne 0) { throw 'Windows build or tests failed' }

# Include the x64 runtime so a clean machine does not need Visual Studio.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$runtime = Get-ChildItem "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory |
  Sort-Object { [version]$_.Parent.Parent.Name } -Descending | Select-Object -First 1
if (-not $runtime) { throw 'MSVC x64 redistributable missing' }
$app = 'dist\AsterViewX'
Copy-Item "$($runtime.FullName)\*.dll" $app
Copy-Item "$vlc\COPYING.txt" "$app\VLC-COPYING.txt"
Copy-Item "$ffmpeg\README.txt" "$app\FFmpeg-README.txt"
Copy-Item 'docs\THIRD_PARTY.md' $app
New-Item -ItemType Directory -Path 'packages' -Force | Out-Null
$archive = Join-Path $PWD 'packages\AsterViewX-windows-x64.zip'
Push-Location 'dist'
try {
  # The FFmpeg CLI uses these three libraries to create test media. The player does not.
  7z a -tzip -mx=5 $archive AsterViewX -bso0 `
    '-x!AsterViewX\avdevice-*.dll' '-x!AsterViewX\avfilter-*.dll' '-x!AsterViewX\postproc-*.dll'
  if ($LASTEXITCODE -ne 0) { throw 'ZIP creation failed' }
} finally {
  Pop-Location
}

$check = Join-Path $env:RUNNER_TEMP 'check-windows'
7z x $archive "-o$check" -y -bso0
if ($LASTEXITCODE -ne 0) { throw 'ZIP extraction failed' }
$exe = Get-Item -LiteralPath "$check\AsterViewX\asterviewx.exe"
$version = (Select-String -Path 'build-vs\CMakeCache.txt' -Pattern '^CMAKE_PROJECT_VERSION:STATIC=(.+)$').Matches.Groups[1].Value
if (-not $version -or $exe.VersionInfo.FileVersion -ne $version -or $exe.VersionInfo.ProductVersion -ne $version) {
  throw "Packaged Windows executable does not match project version $version"
}
python .github/scripts/smoke.py $exe.FullName
if ($LASTEXITCODE -ne 0) { throw 'Windows launch check failed' }
