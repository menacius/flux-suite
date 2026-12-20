[CmdletBinding()]
param([string]$PackageDir = '')

# Packages the Flux Broadcaster Stream Deck plugin for the Flux Suite
# installer: the contents of its .sdPlugin folder in
#   Flux_Broadcaster_Stream_Deck_<release label>_windows-x64.zip
# whose size and SHA-256 the installer's catalog
# (apps/flux-suite-installer/resources/manifest.json) takes. The version is
# the Broadcaster's.

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$SourceDir = [IO.Path]::GetFullPath($PSScriptRoot)
$RepositoryRoot = [IO.Path]::GetFullPath((Join-Path $SourceDir '..\..'))
if (-not $PackageDir) { $PackageDir = Join-Path $RepositoryRoot 'out\dist\windows-x64\Flux Broadcaster Stream Deck' }
$PackageDir = [IO.Path]::GetFullPath($PackageDir)

$versionFile = Join-Path $RepositoryRoot 'apps\flux-broadcaster\VERSION.txt'
$ReleaseLabel = ([string]@(Get-Content -LiteralPath $versionFile)[0]).Trim()
$numeric = [regex]::Match($ReleaseLabel, '\d+\.\d+\.\d+').Value
$plugin = Join-Path $SourceDir 'com.fluxsuite.broadcaster.sdPlugin'
$manifest = Get-Content -Raw -LiteralPath (Join-Path $plugin 'manifest.json') | ConvertFrom-Json
if ($manifest.Version -ne "$numeric.0") {
    throw "The plugin's manifest says $($manifest.Version), VERSION.txt $numeric (VERSION in tools\make-icons.js)."
}

New-Item -ItemType Directory -Force -Path $PackageDir | Out-Null
$zip = Join-Path $PackageDir "Flux_Broadcaster_Stream_Deck_$($ReleaseLabel -replace '[\\/:*?\"<>|\s]+', '_')_windows-x64.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
# The logs Stream Deck writes into an installed plugin stay out.
$content = Get-ChildItem -LiteralPath $plugin | Where-Object { $_.Name -ne 'logs' }
Compress-Archive -Path $content.FullName -DestinationPath $zip -CompressionLevel Optimal

Write-Host "ZIP:      $zip" -ForegroundColor Green
Write-Host "Version:  $ReleaseLabel"
Write-Host "SHA-256:  $((Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash.ToLowerInvariant())"
Write-Host "Size:     $((Get-Item -LiteralPath $zip).Length)"
