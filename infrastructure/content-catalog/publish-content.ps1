# Packages the themes and plugins of items.json, writes the signed list and,
# with -Upload, puts it all on software.omniatv.com (README.md). Run it with
# PowerShell 7 (Windows OpenSSH for the upload).
[CmdletBinding()]
param(
    [switch]$Upload,
    [string]$Author = 'OmniaTV',
    [string]$DeployKey = (Join-Path $env:USERPROFILE '.ssh\flux_omniatv_deploy'),
    [string]$HostName = '51.83.140.130',
    [string]$UserName = 'omniatv',
    [string]$HostFingerprint = 'SHA256:UbyJOF/2StMDGGBQOSLM2tkVQWZG56TxcJ1qBdDosaA',
    [string]$RemoteRoot = '/home/omniatv/domains/software.omniatv.com/public_html/flux-suite/content',
    [string]$PublicUrl = 'https://software.omniatv.com/flux-suite/content'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem

$Here = $PSScriptRoot
$Root = [IO.Path]::GetFullPath((Join-Path $Here '..\..'))
$Out = Join-Path $Root 'out\deploy\software.omniatv.com\flux-suite\content'
New-Item -ItemType Directory -Force -Path (Join-Path $Out 'themes'), (Join-Path $Out 'plugins'), (Join-Path $Out 'connectors') | Out-Null

function Add-ConnectorAuth([string]$Path, [string]$Id, [string]$SecretsFile) {
    if (-not (Test-Path -LiteralPath $SecretsFile)) { return }
    $auth = (Get-Content -Raw -LiteralPath $SecretsFile | ConvertFrom-Json).PSObject.Properties[$Id]
    if (-not $auth) { return }
    $connector = Get-Content -Raw -LiteralPath $Path | ConvertFrom-Json
    $connector | Add-Member -Force -NotePropertyName auth -NotePropertyValue $auth.Value
    $connector | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $Path -Encoding utf8NoBOM
}

$Items = @()
foreach ($item in (Get-Content -Raw -LiteralPath (Join-Path $Here 'items.json') | ConvertFrom-Json)) {
    if ($item.type -eq 'theme') {
        $relative = "themes/$($item.id)-$($item.version).json"
        Copy-Item -Force -LiteralPath (Join-Path $Here "themes\$($item.id).json") -Destination (Join-Path $Out $relative)
    } elseif ($item.type -eq 'connector') {
        $relative = "connectors/$($item.id)-$($item.version).json"
        Copy-Item -Force -LiteralPath (Join-Path $Here "connectors\$($item.id).json") -Destination (Join-Path $Out $relative)
        # Secrets of a network's application: not in the repository (README.md).
        Add-ConnectorAuth (Join-Path $Out $relative) $item.id (Join-Path $Here 'secrets.local.json')
    } else {
        $relative = "plugins/$($item.id)-$($item.version).zip"
        $source = [IO.Path]::GetFullPath((Join-Path $Root $item.source))
        $zipPath = Join-Path $Out $relative
        if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath }
        $zip = [IO.Compression.ZipFile]::Open($zipPath, 'Create')
        try {
            foreach ($name in $item.files) {
                $path = Join-Path $source $name
                if (-not (Test-Path -LiteralPath $path)) { throw "Missing for $($item.id): $path" }
                foreach ($file in (Get-ChildItem -LiteralPath $path -Recurse -File)) {
                    $entry = $file.FullName.Substring($source.Length + 1).Replace('\', '/')
                    [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $file.FullName, $entry)
                }
            }
        } finally { $zip.Dispose() }
    }
    $package = Get-Item -LiteralPath (Join-Path $Out $relative)
    $Items += [ordered]@{
        type = $item.type; id = $item.id; name = $item.name; version = $item.version; author = $Author
        description = $item.description; url = $relative; size = $package.Length
        sha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $package.FullName).Hash.ToLowerInvariant()
    }
}
$Catalog = Join-Path $Out 'catalog.json'
[ordered]@{ schema = 1; items = $Items } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $Catalog -Encoding utf8NoBOM
& (Join-Path $Root 'apps\flux-suite-installer\tools\sign-update-feed.ps1') -ManifestPath $Catalog
if (-not $Upload) { Write-Host "Ready, not uploaded: $Out"; return }

$Temp = Join-Path ([IO.Path]::GetTempPath()) ('flux-content-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $Temp | Out-Null
try {
    $known = Join-Path $Temp 'known_hosts'
    $options = @('-o', 'KexAlgorithms=curve25519-sha256', '-o', 'HostKeyAlgorithms=ssh-ed25519',
                 '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=15', '-o', "UserKnownHostsFile=$known")
    # The host key first, on its own, compared before anything is sent.
    & ssh.exe -i $DeployKey -o StrictHostKeyChecking=accept-new @options "$UserName@$HostName" exit 2>&1 | Out-Null
    $seen = [regex]::Match((& ssh-keygen.exe -lf $known -E sha256) -join "`n", 'SHA256:[A-Za-z0-9+/=]+').Value
    if ($seen -cne $HostFingerprint) { throw "SSH host fingerprint mismatch: $seen" }

    # Packages first; the signature and the list last.
    $batch = @("-mkdir $RemoteRoot", "-mkdir $RemoteRoot/themes", "-mkdir $RemoteRoot/plugins", "-mkdir $RemoteRoot/connectors")
    $names = @($Items | ForEach-Object { $_.url }) + 'catalog.json.sig', 'catalog.json'
    foreach ($name in $names) {
        $local = (Join-Path $Out $name).Replace('\', '/')
        $batch += "put `"$local`" $RemoteRoot/$name.uploading"
        $batch += "rename $RemoteRoot/$name.uploading $RemoteRoot/$name"
    }
    $batchPath = Join-Path $Temp 'batch.sftp'
    Set-Content -LiteralPath $batchPath -Value ($batch + 'bye') -Encoding utf8NoBOM
    & sftp.exe -b $batchPath -i $DeployKey -o StrictHostKeyChecking=yes @options "$UserName@$HostName"
    if ($LASTEXITCODE -ne 0) { throw "sftp failed with exit code $LASTEXITCODE" }

    # What the app will get is what was made here.
    foreach ($name in $names) {
        $got = Join-Path $Temp 'got'
        Invoke-WebRequest -Uri "$PublicUrl/${name}?v=$([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds())" -OutFile $got
        if ((Get-FileHash $got).Hash -cne (Get-FileHash (Join-Path $Out $name)).Hash) {
            throw "The published $name is not the one uploaded."
        }
        Write-Host "Published: $PublicUrl/$name"
    }
} finally {
    Remove-Item -LiteralPath $Temp -Recurse -Force
}
