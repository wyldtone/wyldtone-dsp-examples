<#
.SYNOPSIS
Build and validate the eight curated non-Essentials Wyldtone Cloud effects.

.DESCRIPTION
Compiles WAP packages using the native Windows SDK CLI (no Docker needed),
checks each WAP against the exact repository inventory, stages eight
identity-named WAPs plus index.json with SHA-256 digests, and creates a
flat ZIP for Django's reviewed WAP batch import. This intentionally excludes
older polyphonic octave variants and the third-party Amp Collection.
#>
[CmdletBinding()]
param(
    [string]$SdkDir = "",
    [string]$OutputZip = ""
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

function Assert-File([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "Required file not found: $Path"
    }
}

function Assert-Command([string]$What) {
    if ($LASTEXITCODE -ne 0) { throw "$What failed (exit code $LASTEXITCODE)" }
}

function Read-WapManifest([string]$Wap) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [System.IO.Compression.ZipFile]::OpenRead($Wap)
    try {
        $manifestEntry = $archive.GetEntry("manifest.json")
        if ($null -eq $manifestEntry -or $null -eq $archive.GetEntry("plugin.wasm")) {
            throw "WAP missing manifest.json or plugin.wasm: $Wap"
        }
        if ($manifestEntry.Length -gt 1024KB) {
            throw "WAP manifest is larger than 1 MiB: $Wap"
        }
        $stream = $manifestEntry.Open()
        try {
            $reader = [System.IO.StreamReader]::new($stream)
            try { return ($reader.ReadToEnd() | ConvertFrom-Json) }
            finally { $reader.Dispose() }
        }
        finally { $stream.Dispose() }
    }
    finally { $archive.Dispose() }
}

$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
if (-not $SdkDir) {
    $SdkDir = Join-Path (Split-Path -Parent $root) "wyldtone-plugin-sdk"
}
if (-not (Test-Path -LiteralPath $SdkDir -PathType Container)) {
    throw "SDK checkout missing: $SdkDir. Pass -SdkDir."
}
$SdkDir = (Resolve-Path -LiteralPath $SdkDir).Path
$sdkManifest = Join-Path $SdkDir "Cargo.toml"
Assert-File $sdkManifest

foreach ($name in @("cargo", "em++")) {
    if (-not (Get-Command $name -ErrorAction SilentlyContinue)) {
        throw "Missing $name in PATH. Activate your native Rust/Emscripten environment."
    }
}

$inventoryPath = Join-Path $root "catalog\cloud-effects.json"
Assert-File $inventoryPath
$inventory = Get-Content -LiteralPath $inventoryPath -Raw -Encoding UTF8 | ConvertFrom-Json
$selected = @($inventory.plugins)
if ($inventory.format_version -ne 1 -or $selected.Count -ne 8) {
    throw "The public Cloud release inventory must contain exactly eight approved plugins."
}

$seenIds = @{}
$seenDirs = @{}
foreach ($item in $selected) {
    if ($item.directory -notmatch '^[A-Za-z0-9_-]{2,64}$' -or
        $item.id -notmatch '^[A-Za-z0-9][A-Za-z0-9._-]{4,199}$' -or
        $item.id.Contains("..") -or
        [string]::IsNullOrWhiteSpace($item.name)) {
        throw "Invalid release inventory entry: $($item.id)"
    }
    if ($seenIds.ContainsKey($item.id) -or $seenDirs.ContainsKey($item.directory)) {
        throw "Duplicate plugin ID or project directory: $($item.id)"
    }
    $seenIds[$item.id] = $true
    $seenDirs[$item.directory] = $true
}

$outBase = Join-Path $root "artifacts"
$stage = Join-Path $outBase "cloud-effects-staged"
if (-not $OutputZip) { $OutputZip = Join-Path $outBase "Wyldtone-Extra-Effects.zip" }
$OutputZip = [System.IO.Path]::GetFullPath($OutputZip)
if ([System.IO.Path]::GetFullPath($stage) -eq $OutputZip) {
    throw "Output ZIP must not overwrite the staging directory."
}
New-Item -ItemType Directory -Path $outBase -Force | Out-Null
if (Test-Path -LiteralPath $stage) {
    Remove-Item -LiteralPath $stage -Recurse -Force
}
New-Item -ItemType Directory -Path $stage -Force | Out-Null
$index = [ordered]@{format_version=1; plugins=@()}

foreach ($item in $selected) {
    $pluginDir = Join-Path (Join-Path $root "plugins") $item.directory
    $config = Join-Path $pluginDir "plugin.config.json"
    Assert-File $config
    $source = Get-Content -LiteralPath $config -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($source.id -cne $item.id -or $source.name -cne $item.name -or
        [string]::IsNullOrWhiteSpace($source.version) -or
        [string]::IsNullOrWhiteSpace($source.description) -or
        $source.license.expression -ne "Apache-2.0" -or
        @($source.license.notices).Count -lt 1) {
        throw "Cloud metadata is incomplete or inconsistent in $config"
    }

    $outputDir = Join-Path $pluginDir "build\wyldtone"
    New-Item -ItemType Directory -Path $outputDir -Force | Out-Null
    # Delete ONLY generated WAPs in this one project's build directory.
    Get-ChildItem -LiteralPath $outputDir -Filter "*.wap" -File |
        Remove-Item -Force

    Write-Host "Building $($item.name) $($source.version)..."
    & cargo run --locked --release --manifest-path $sdkManifest -p wyldtone-cli -- build $config
    Assert-Command "SDK build for $($item.id)"

    $candidates = @(Get-ChildItem -LiteralPath $outputDir -Filter "*.wap" -File)
    if ($candidates.Count -ne 1) {
        throw "Expected exactly one generated WAP for $($item.id); found $($candidates.Count)."
    }
    $wap = $candidates[0].FullName
    & cargo run --locked --release --manifest-path $sdkManifest -p wyldtone-cli -- validate $wap
    Assert-Command "SDK validate for $($item.id)"

    $manifest = Read-WapManifest $wap
    if ($manifest.format_version -ne 1 -or
        $manifest.plugin.id -cne $item.id -or
        $manifest.plugin.name -cne $item.name -or
        $manifest.plugin.version -cne $source.version -or
        $manifest.plugin.description -cne $source.description -or
        $manifest.plugin.license.expression -ne "Apache-2.0" -or
        @($manifest.plugin.license.notices).Count -lt 1) {
        throw "Built WAP does not match the reviewed release inventory: $wap"
    }
    if ((Get-Item -LiteralPath $wap).Length -gt 16MB) {
        throw "Cloud only accepts WAPs up to 16 MiB: $wap"
    }

    $targetName = "$($item.id).wap"
    $target = Join-Path $stage $targetName
    Copy-Item -LiteralPath $wap -Destination $target -Force
    $hash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()
    $index.plugins += [ordered]@{
        id=$item.id
        name=$item.name
        version=$source.version
        file=$targetName
        sha256=$hash
    }
    Write-Host "PASS $($item.name) $($source.version) SHA256=$hash"
}

if (@($index.plugins).Count -ne 8) { throw "Incomplete release: expected 8 WAPs." }
$indexPath = Join-Path $stage "index.json"
[System.IO.File]::WriteAllText(
    $indexPath,
    (ConvertTo-Json $index -Depth 6 -Compress),
    [System.Text.UTF8Encoding]::new($false)
)

$zipDir = Split-Path -Parent $OutputZip
New-Item -ItemType Directory -Path $zipDir -Force | Out-Null
if (Test-Path -LiteralPath $OutputZip) {
    Remove-Item -LiteralPath $OutputZip -Force
}
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $OutputZip -CompressionLevel Optimal
Write-Host ""
Write-Host "Cloud effects archive: $OutputZip"
Write-Host "Contains the index.json and exactly eight validated WAP packages (no folder prefix)."
Write-Host "Import the archive via Django Admin -> Library -> Plugin versions -> WAP ZIP importieren."
