<#
.SYNOPSIS
Build and verify the independent Amp Collection WAP for the Wyldtone Cloud.

.DESCRIPTION
Compiles the 0xFX-based Amp Collection with the native Windows Plugin SDK,
validates the resulting WebAssembly package, and checks that its MIT and
Apache-2.0 notices are embedded byte-for-byte unchanged.
No Docker, network uploads, or publisher signing keys are needed.
#>
[CmdletBinding()]
param(
    [string]$SdkDir = "",
    [string]$OutputWap = ""
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
$pluginDir = Join-Path $root "plugins\0xFXAmpCollection"
$configPath = Join-Path $pluginDir "plugin.config.json"

if (-not $SdkDir) {
    $SdkDir = Join-Path (Split-Path -Parent $root) "wyldtone-plugin-sdk"
}
if (-not (Test-Path -LiteralPath $SdkDir -PathType Container)) {
    throw "SDK checkout missing: $SdkDir. Specify -SdkDir."
}
$SdkDir = (Resolve-Path -LiteralPath $SdkDir).Path
$sdkManifest = Join-Path $SdkDir "Cargo.toml"
if (-not (Test-Path -LiteralPath $sdkManifest -PathType Leaf)) {
    throw "SDK Cargo.toml missing: $sdkManifest"
}
if (-not (Test-Path -LiteralPath $configPath -PathType Leaf)) {
    throw "Amp plugin configuration missing: $configPath"
}
foreach ($command in @("cargo", "emcc", "em++")) {
    if (-not (Get-Command $command -ErrorAction SilentlyContinue)) {
        throw "$command was not found. Activate the Rust and Emscripten environments."
    }
}

$config = Get-Content -LiteralPath $configPath -Raw -Encoding UTF8 | ConvertFrom-Json
if ($config.id -cne "com.wyldtone.0xfx.amp-collection" -or
    $config.name -cne "Amp Collection" -or
    $config.manufacturer -cne "Wyldtone" -or
    $config.version -cne "0.2.0" -or
    $config.category -cne "Amp" -or
    [string]::IsNullOrWhiteSpace($config.description) -or
    $config.description -notmatch "Dan Michael" -or
    $config.license.expression -cne "Apache-2.0 AND MIT") {
    throw "Amp Collection identity, description, or combined license differs from the reviewed release."
}
$expectedNotices = @{
    "licenses/0xFX-MIT.txt" = "MIT"
    "licenses/Wyldtone-Apache-2.0.txt" = "Apache-2.0"
}
$notices = @($config.license.notices)
if ($notices.Count -ne 2) {
    throw "Expected exactly two separate license notices in the Amp Collection."
}
foreach ($notice in $notices) {
    if (-not $expectedNotices.ContainsKey([string]$notice.path) -or
        $expectedNotices[[string]$notice.path] -cne [string]$notice.spdx) {
        throw "Unexpected license notice: $($notice.path)"
    }
    if (-not (Test-Path -LiteralPath (Join-Path $pluginDir $notice.path) -PathType Leaf)) {
        throw "Required license file is missing: $($notice.path)"
    }
}
foreach ($source in @("plugin.cpp", "vendor/0xfx/amp.c", "vendor/0xfx/biquad.c")) {
    if (-not (Test-Path -LiteralPath (Join-Path $pluginDir $source) -PathType Leaf)) {
        throw "Required amp source missing: $source"
    }
}

Write-Host "Building Amp Collection v$($config.version) with SDK: $SdkDir"
& cargo run --locked --release --manifest-path $sdkManifest -p wyldtone-cli -- build $configPath
if ($LASTEXITCODE -ne 0) { throw "Amp Collection SDK build failed (exit code $LASTEXITCODE)." }

$wapPath = Join-Path $pluginDir "build\wyldtone\Amp-Collection.wap"
if (-not (Test-Path -LiteralPath $wapPath -PathType Leaf)) {
    throw "Expected built Amp Collection WAP missing: $wapPath"
}

& cargo run --locked --release --manifest-path $sdkManifest -p wyldtone-cli -- validate $wapPath
if ($LASTEXITCODE -ne 0) { throw "Amp Collection WAP validation failed (exit code $LASTEXITCODE)." }

Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::OpenRead($wapPath)
try {
    $manifestEntry = $archive.GetEntry("manifest.json")
    $wasmEntry = $archive.GetEntry("plugin.wasm")
    if ($null -eq $manifestEntry -or $null -eq $wasmEntry -or
        $manifestEntry.Length -gt 1MB -or $wasmEntry.Length -lt 8) {
        throw "WAP is missing a valid manifest.json or plugin.wasm."
    }
    $reader = [System.IO.StreamReader]::new($manifestEntry.Open())
    try { $manifest = $reader.ReadToEnd() | ConvertFrom-Json }
    finally { $reader.Dispose() }
    $m = $manifest.plugin
    if ($manifest.format_version -ne 1 -or
        $m.id -cne $config.id -or
        $m.name -cne $config.name -or
        $m.version -cne $config.version -or
        $m.description -cne $config.description -or
        $m.category -cne $config.category -or
        $m.license.expression -cne $config.license.expression -or
        @($m.license.notices).Count -ne 2) {
        throw "WAP manifest metadata does not match the reviewed Amp Collection config."
    }
    foreach ($notice in $notices) {
        $path = [string]$notice.path
        $inManifest = @($m.license.notices | Where-Object {
            $_.path -ceq $path -and $_.spdx -ceq $notice.spdx -and
            $_.component -ceq $notice.component
        })
        if ($inManifest.Count -ne 1) {
            throw "WAP manifest license notice differs: $path"
        }
        $entry = $archive.GetEntry($path)
        if ($null -eq $entry -or $entry.Length -lt 1 -or $entry.Length -gt 65536) {
            throw "WAP license notice is missing or oversized: $path"
        }
        $inputStream = $entry.Open()
        $buffer = [System.IO.MemoryStream]::new()
        try {
            $inputStream.CopyTo($buffer)
            $archiveBytes = $buffer.ToArray()
        }
        finally {
            $buffer.Dispose()
            $inputStream.Dispose()
        }
        $sourceBytes = [System.IO.File]::ReadAllBytes((Join-Path $pluginDir $path))
        if ([Convert]::ToBase64String($archiveBytes) -cne
            [Convert]::ToBase64String($sourceBytes)) {
            throw "Bundled license differs byte-for-byte from reviewed source: $path"
        }
        Write-Host "Verified bundled license: $path"
    }
}
finally { $archive.Dispose() }

if ((Get-Item -LiteralPath $wapPath).Length -gt 16MB) {
    throw "WAP exceeds Cloud's 16 MiB upload limit."
}
if (-not $OutputWap) {
    $OutputWap = Join-Path (Join-Path $root "artifacts") "Amp-Collection.wap"
}
$OutputWap = [System.IO.Path]::GetFullPath($OutputWap)
$destinationDir = Split-Path -Parent $OutputWap
New-Item -ItemType Directory -Force -Path $destinationDir | Out-Null
if ($OutputWap -ine [System.IO.Path]::GetFullPath($wapPath)) {
    Copy-Item -LiteralPath $wapPath -Destination $OutputWap -Force
}
$hash = (Get-FileHash -LiteralPath $OutputWap -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Host ""
Write-Host "Verified Amp Collection WAP: $OutputWap"
Write-Host "Plugin ID: $($config.id)"
Write-Host "Version: $($config.version)"
Write-Host "License: $($config.license.expression)"
Write-Host "SHA-256: $hash"
Write-Host "Upload this WAP through Cloud Admin > Library > Plugin Versions > WAP hochladen."
