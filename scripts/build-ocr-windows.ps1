[CmdletBinding()]
param(
  # One or more application directories, each containing asterviewx.exe.
  [Parameter(Mandatory)][string[]]$Destination
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$cache = Join-Path $root 'third_party\ocr-sources'
$work = Join-Path $root 'build\ocr-windows'
New-Item -ItemType Directory -Path $cache, $work -Force | Out-Null

function Get-OcrInput([string]$Name, [string]$Url, [string]$Sha256) {
  $path = Join-Path $cache $Name
  if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
    curl.exe --fail --location --retry 4 --output "$path.part" $Url
    if ($LASTEXITCODE) { throw "Download failed: $Url" }
    if ((Get-FileHash -LiteralPath "$path.part" -Algorithm SHA256).Hash -ne $Sha256) {
      throw "SHA-256 mismatch: $Url"
    }
    Move-Item -LiteralPath "$path.part" -Destination $path
  } elseif ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $Sha256) {
    throw "SHA-256 mismatch in OCR cache: $path"
  }
}

function Invoke-OcrCMake {
  & cmake @args
  if ($LASTEXITCODE) { throw "OCR build failed: cmake $args" }
}

# Pin the source archives and models. No installers or network access at runtime.
$tess = 'tesseract-5.5.6'
$lept = 'leptonica-1.87.0'
$models = 'https://raw.githubusercontent.com/tesseract-ocr/tessdata_fast/87416418657359cb625c412a48b6e1d6d41c29bd'
Get-OcrInput "$tess.tar.gz" 'https://codeload.github.com/tesseract-ocr/tesseract/tar.gz/refs/tags/5.5.6' `
  '0344a7f4dee60cb59aa3898537db71e704657e7ed5d1ab3d4abf21f15c8a6cdd'
Get-OcrInput "$lept.tar.gz" 'https://codeload.github.com/DanBloomberg/leptonica/tar.gz/refs/tags/1.87.0' `
  'fa2b40c5caea96d1bb93a97486262aed8731b69ce25a84a6bf5d25323e33f631'
Get-OcrInput 'chi_sim.traineddata' "$models/chi_sim.traineddata" `
  'a5fcb6f0db1e1d6d8522f39db4e848f05984669172e584e8d76b6b3141e1f730'
Get-OcrInput 'eng.traineddata' "$models/eng.traineddata" `
  '7d4322bd2a7749724879683fc3912cb542f19906c83bcc1a52132556427170b2'
Get-OcrInput 'tessdata-LICENSE' "$models/LICENSE" `
  'cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30'

# Leptonica can read PGM directly from stdin. Keep only the LSTM engine,
# with no extra DLLs, external image codecs, archive or URL support.
Push-Location -LiteralPath $work
try {
  foreach ($source in $lept, $tess) {
    Invoke-OcrCMake -E tar xzf "$cache\$source.tar.gz"
  }
  $prefix = Join-Path $work 'stage'
  $common = @('-G', 'Visual Studio 17 2022', '-A', 'x64', '-DBUILD_SHARED_LIBS=OFF',
              "-DCMAKE_INSTALL_PREFIX=$prefix")
  Invoke-OcrCMake -S $lept -B lept @common -DSW_BUILD=OFF -DCMAKE_POLICY_DEFAULT_CMP0091=NEW `
    -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DENABLE_ZLIB=OFF -DENABLE_PNG=OFF -DENABLE_JPEG=OFF `
    -DENABLE_TIFF=OFF -DENABLE_GIF=OFF -DENABLE_WEBP=OFF -DENABLE_OPENJPEG=OFF
  Invoke-OcrCMake --build lept --target install --config Release --parallel
  Invoke-OcrCMake -S $tess -B tess @common "-DLeptonica_DIR=$prefix/lib/cmake/leptonica" `
    -DWIN32_MT_BUILD=ON -DGRAPHICS_DISABLED=ON -DDISABLED_LEGACY_ENGINE=ON -DBUILD_TRAINING_TOOLS=OFF `
    -DDISABLE_ARCHIVE=ON -DDISABLE_TIFF=ON -DDISABLE_CURL=ON -DINSTALL_CONFIGS=OFF -DENABLE_NATIVE=OFF `
    '-DCMAKE_CXX_FLAGS_INIT=/DTESSERACT_DISABLE_DEBUG_FONTS'
  Invoke-OcrCMake --build tess --target tesseract --config Release --parallel
} finally {
  Pop-Location
}

foreach ($app in $Destination) {
  $ocr = Join-Path $app 'ocr'
  New-Item -ItemType Directory -Path "$ocr\doc", "$ocr\tessdata" -Force | Out-Null
  Copy-Item -LiteralPath "$work\tess\bin\Release\tesseract.exe" -Destination $ocr -Force
  Copy-Item -LiteralPath "$work\$tess\LICENSE", "$work\$tess\AUTHORS", "$work\$lept\leptonica-license.txt" `
    -Destination "$ocr\doc" -Force
  Copy-Item -LiteralPath "$cache\tessdata-LICENSE" -Destination "$ocr\tessdata\LICENSE" -Force
  Copy-Item -LiteralPath "$cache\chi_sim.traineddata", "$cache\eng.traineddata" -Destination "$ocr\tessdata" -Force
  Copy-Item -LiteralPath "$root\docs\THIRD_PARTY.md" -Destination $app -Force
}
