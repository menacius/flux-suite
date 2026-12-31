[CmdletBinding()]
param(
    [ValidateSet('Release', 'RelWithDebInfo')]
    [string]$Configuration = 'RelWithDebInfo',
    [string]$BuildDir = '',
    [string]$PackageDir = ''
)

# Packages Flux Vision for the Flux Suite installer, as
# apps/flux-broadcaster/package-windows.ps1 does for the Broadcaster: builds it,
# stages the program and its renderer (which Flux Encoder runs) with everything
# they need, zips them as
#   Flux_Vision_<release label>_windows-x64.zip
# and checks that the ZIP's executables are the ones just built. The
# installer's catalog takes the ZIP's size and SHA-256, which this prints.
#
# Configure the build first (CMake preset vision-windows); this script only
# builds and packages.

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$SourceDir = [IO.Path]::GetFullPath($PSScriptRoot)
$RepositoryRoot = [IO.Path]::GetFullPath((Join-Path $SourceDir '..\..'))
if (-not $BuildDir) { $BuildDir = Join-Path $RepositoryRoot 'out\build\vision-windows' }
if (-not $PackageDir) { $PackageDir = Join-Path $RepositoryRoot 'out\dist\windows-x64\Flux Vision' }
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$PackageDir = [IO.Path]::GetFullPath($PackageDir)

# VERSION.txt: the release label, then the development version if any (a
# one-line file reads as a string: keep it an array).
$versionLines = @(Get-Content -LiteralPath (Join-Path $SourceDir 'VERSION.txt'))
$ReleaseLabel = $versionLines[0].Trim()
if (-not $ReleaseLabel) { throw 'VERSION.txt has no release label on its first line.' }

$cache = Join-Path $BuildDir 'CMakeCache.txt'
if (-not (Test-Path -LiteralPath $cache)) {
    throw "No CMake build in $BuildDir. Configure it first: cmake --preset vision-windows"
}
function Get-CacheValue([string]$Name) {
    $line = Select-String -LiteralPath $cache -Pattern "^$([regex]::Escape($Name)):[A-Z]+=(.*)$" | Select-Object -First 1
    if ($line) { return $line.Matches[0].Groups[1].Value } else { return '' }
}

if ((Get-CacheValue 'FLUX_VISION_DRIVER') -eq 'ON') {
    throw 'This build lets a script drive the window. Configure it with -DFLUX_VISION_DRIVER=OFF.'
}

Write-Host "Building Flux Vision ($Configuration)..." -ForegroundColor Cyan
& cmake --build $BuildDir --config $Configuration --target flux-vision flux-vision-renderer
if ($LASTEXITCODE -ne 0) { throw 'The build failed.' }

$builtDir = Join-Path $BuildDir "apps\flux-vision\$Configuration"
$executables = @('Flux Vision.exe', 'flux-vision-renderer.exe')
foreach ($name in $executables) {
    if (-not (Test-Path -LiteralPath (Join-Path $builtDir $name))) { throw "Not built: $name" }
}

# A clean staging folder (the ZIP from a previous run included).
if (Test-Path -LiteralPath $PackageDir) { Remove-Item -LiteralPath $PackageDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $PackageDir | Out-Null
foreach ($name in $executables) { Copy-Item -LiteralPath (Join-Path $builtDir $name) -Destination $PackageDir }
$windeployqt = Get-CacheValue 'FLUX_WINDEPLOYQT'
if (-not $windeployqt -or -not (Test-Path -LiteralPath $windeployqt)) { throw 'windeployqt was not found (FLUX_WINDEPLOYQT).' }
& $windeployqt --release --no-compiler-runtime --no-translations --no-system-d3d-compiler `
    --qmldir (Join-Path $BuildDir 'apps\flux-vision\shared\qml') --qmldir (Join-Path $SourceDir 'qml') `
    (Join-Path $PackageDir 'Flux Vision.exe') | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'windeployqt failed.' }
# The renderer has no window: its Qt platform is "minimal".
Copy-Item -LiteralPath (Join-Path $builtDir 'platforms\qminimal.dll') -Destination (Join-Path $PackageDir 'platforms')

# DirectX shader compiler for Qt's Direct3D 12 renderer, from the Windows
# SDK's redistributables.
$d3dRedist = 'C:\Program Files (x86)\Windows Kits\10\Redist\D3D\x64'
foreach ($dll in @('dxcompiler.dll', 'dxil.dll')) {
    $path = Join-Path $d3dRedist $dll
    if (-not (Test-Path -LiteralPath $path)) { throw "Not found (Windows SDK): $path" }
    Copy-Item -LiteralPath $path -Destination $PackageDir
}

# The Visual C++ runtime, app-local, so no separate redistributable is needed.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$crt = Get-ChildItem -Path (Join-Path $vs 'VC\Redist\MSVC\*\x64\Microsoft.VC14*.CRT') -Directory -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending | Select-Object -First 1
if (-not $crt) { throw 'The Visual C++ runtime (VC\Redist\MSVC\...\x64) was not found.' }
Copy-Item -Path (Join-Path $crt.FullName '*.dll') -Destination $PackageDir

# FFmpeg: the custom OpenSSL build carries its libraries inside its DLLs;
# the obs-deps one needs a few more beside it (as CMakeLists.txt copies).
$avformat = Get-CacheValue 'FLUX_avformat_LIBRARY'
$ffmpegBin = Join-Path (Split-Path (Split-Path $avformat -Parent) -Parent) 'bin'
$ffmpegDlls = @('avformat-62', 'avcodec-62', 'avutil-60', 'swresample-6', 'swscale-9')
if (Test-Path -LiteralPath (Join-Path $ffmpegBin 'librist.dll')) { $ffmpegDlls += 'librist' }
foreach ($dll in $ffmpegDlls) {
    $path = Join-Path $ffmpegBin "$dll.dll"
    if (-not (Test-Path -LiteralPath $path)) { throw "FFmpeg DLL missing: $path" }
    Copy-Item -LiteralPath $path -Destination $PackageDir
}

# libdatachannel, which the shared engine loads, from obs-deps.
$datachannel = Join-Path (Get-CacheValue 'FLUX_BROADCASTER_DEPS') 'bin\datachannel.dll'
if (-not (Test-Path -LiteralPath $datachannel)) { throw "Not found: $datachannel" }
Copy-Item -LiteralPath $datachannel -Destination $PackageDir

# The x264 software encoder, from obs-deps.
$x264 = Join-Path (Get-CacheValue 'FLUX_BROADCASTER_DEPS') 'bin\libx264-164.dll'
if (-not (Test-Path -LiteralPath $x264)) { throw "Not found: $x264" }
Copy-Item -LiteralPath $x264 -Destination $PackageDir -Force

# FSR upscaling of ray traced sets: AMD's DLL, MIT licence. NVIDIA's DLLs
# (DLSS) are left out: their licence and the GPL do not go together.
$fidelityFx = Join-Path (Get-CacheValue 'FLUX_FIDELITYFX_ROOT') 'bin\amd_fidelityfx_dx12.dll'
if (-not (Test-Path -LiteralPath $fidelityFx)) { throw "Not found: $fidelityFx" }
Copy-Item -LiteralPath $fidelityFx -Destination $PackageDir

Copy-Item -LiteralPath (Join-Path $SourceDir 'README.md') -Destination $PackageDir
Copy-Item -LiteralPath (Join-Path $SourceDir 'VERSION.txt') -Destination $PackageDir
$license = Join-Path $RepositoryRoot 'LICENSE'
if (Test-Path -LiteralPath $license) { Copy-Item -LiteralPath $license -Destination $PackageDir }
Copy-Item -LiteralPath (Join-Path $RepositoryRoot 'THIRD_PARTY_NOTICES.md') -Destination $PackageDir
Copy-Item -LiteralPath (Join-Path $RepositoryRoot 'LICENSES') -Destination $PackageDir -Recurse
# The virtual sets' models and textures.
Copy-Item -LiteralPath (Join-Path $RepositoryRoot 'apps\flux-motion\data\virtual-sets') -Destination $PackageDir -Recurse
# The plugins that come with it.
Copy-Item -LiteralPath (Join-Path $SourceDir 'plugins') -Destination $PackageDir -Recurse
# Debug symbols stay out.
Get-ChildItem -LiteralPath $PackageDir -Recurse -File |
    Where-Object { @('.pdb', '.ilk', '.exp', '.lib') -contains $_.Extension } | Remove-Item -Force

$zipName = "Flux_Vision_$($ReleaseLabel -replace '[\\/:*?\"<>|\s]+', '_')_windows-x64.zip"
$zipPath = Join-Path (Split-Path $PackageDir -Parent) $zipName
if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
Compress-Archive -Path (Join-Path $PackageDir '*') -DestinationPath $zipPath -CompressionLevel Optimal
$finalZip = Join-Path $PackageDir $zipName
Move-Item -LiteralPath $zipPath -Destination $finalZip

# The ZIP's executables must be the ones just built.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::OpenRead($finalZip)
try {
    foreach ($name in $executables) {
        $entry = $archive.Entries | Where-Object { $_.FullName -eq $name } | Select-Object -First 1
        if (-not $entry) { throw "$name is missing from the ZIP." }
        $stream = $entry.Open()
        try {
            $sha = [Security.Cryptography.SHA256]::Create()
            try { $zipped = ([BitConverter]::ToString($sha.ComputeHash($stream)) -replace '-', '').ToLowerInvariant() }
            finally { $sha.Dispose() }
        }
        finally { $stream.Dispose() }
        $built = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $builtDir $name)).Hash.ToLowerInvariant()
        if ($zipped -ne $built) { throw "The ZIP holds a stale $name ($zipped, built $built)." }
    }
}
finally { $archive.Dispose() }

$zipHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $finalZip).Hash.ToLowerInvariant()
$zipSize = (Get-Item -LiteralPath $finalZip).Length
Write-Host ''
Write-Host "Package:  $PackageDir" -ForegroundColor Green
Write-Host "ZIP:      $finalZip"
Write-Host "Version:  $ReleaseLabel"
Write-Host "SHA-256:  $zipHash"
Write-Host "Size:     $zipSize"
