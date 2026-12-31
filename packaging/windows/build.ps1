param(
    [Parameter(Mandatory=$true)][string]$ModelDirectory,
    [Parameter(Mandatory=$true)][string]$ZstdSource,
    [Parameter(Mandatory=$true)][string]$InnoCompiler,
    [string]$Vcvars
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$models = (Resolve-Path -LiteralPath $ModelDirectory).Path
$zstd = (Resolve-Path -LiteralPath $ZstdSource).Path
$inno = (Resolve-Path -LiteralPath $InnoCompiler).Path
if (-not $Vcvars) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Install the MSVC desktop C++ Build Tools and Windows SDK.' }
    $Vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvarsall.bat'
}
$env:HLIME_VC = (Resolve-Path -LiteralPath $Vcvars).Path
$build = Join-Path $root '.build'
$stage = Join-Path $build 'deploy'
$stageModels = Join-Path $stage 'model'
$output = Join-Path $build 'release'
New-Item -ItemType Directory -Force $stageModels,$output | Out-Null
$hashes = [ordered]@{
  'base.hlm'  = 'abb62a57445c1001c1ed61e75322b091e544303f5a7011cbdba83e644e813a28'
  'class.hlc' = 'a77cf3606e318b7fa02130a642deba401d51bcf67383803776221dbac8064f69'
  'long.hlr'  = '3cfb1f93e9368fab256f8224326301e0f348e27e959dfe207aa2cca19620da27'
  'short.hlr' = '25254b03fe8cf48a44831d18041bd7d9c1f5a4696b2670710b7321c99233abcc'
  'skip.hla'  = '3f6d1e4a327758cbc2b1dd48bc4f0ea65d3adc57fc96378f7bfb7db9a5ff2701'
}
foreach ($name in $hashes.Keys) {
    $asset = Join-Path $models $name
    if ((Get-FileHash -LiteralPath $asset -Algorithm SHA256).Hash -ne $hashes[$name]) {throw "Unexpected model file: $name"}
    if ($asset -ne (Join-Path $stageModels $name)) {Copy-Item -LiteralPath $asset -Destination $stageModels}
}
$sys = Join-Path $zstd 'build\single_file_libs'
$env:HLIME_ZSTD = Join-Path $build 'zstddeclib.c'
Push-Location $sys
try {
    python combine.py -r ../../lib -x legacy/zstd_legacy.h -o $env:HLIME_ZSTD zstddeclib-in.c
    if ($LASTEXITCODE) {throw "Zstandard amalgamation failed: $LASTEXITCODE"}
} finally { Pop-Location }
Copy-Item -LiteralPath (Join-Path $zstd 'LICENSE') -Destination (Join-Path $stage 'Zstandard-LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Setup-guide-zh-CN.txt') -Destination $stage
Push-Location $root
try {
    python packaging/windows/icon.py
    if ($LASTEXITCODE) {throw "Icon generation failed: $LASTEXITCODE"}
    foreach ($arch in @('x64','x86')) {
        cmd.exe /d /c packaging\windows\build-native.cmd $arch
        if ($LASTEXITCODE) {throw "$arch compile failed: $LASTEXITCODE"}
        $suffix = if($arch -eq 'x64') {'64'} else {'32'}
        $check = if($arch -eq 'x64') {'HLIMECheck.exe'} else {'HLIMECheck32.exe'}
        Copy-Item -LiteralPath ".build\objs-$arch\HLIME.dll" -Destination (Join-Path $stage "HLIME$suffix.dll")
        Copy-Item -LiteralPath ".build\objs-$arch\HLIMECheck.exe" -Destination (Join-Path $stage $check)
        & (Join-Path $stage $check)
        if ($LASTEXITCODE) {throw "$arch native TSF smoke test failed: $LASTEXITCODE"}
    }
    & $inno "/DStage=$stage" "/DOutput=$output" (Join-Path $PSScriptRoot 'setup.iss')
    if ($LASTEXITCODE) {throw "Installer generation failed: $LASTEXITCODE"}
    Get-Item "$output\HL-IME-0.1.0-Windows-x64-Setup.exe" | Select-Object FullName,Length
    Get-FileHash -Algorithm SHA256 -LiteralPath "$output\HL-IME-0.1.0-Windows-x64-Setup.exe"
} finally { Pop-Location }
