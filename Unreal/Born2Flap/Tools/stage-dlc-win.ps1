# Stage already-cooked DLC chunks into build-current/WindowsDLC + DLCServer and
# refresh DLCManifest.json with real byte sizes + sha1 — WITHOUT re-cooking.
# Run this after build-dlc-win.ps1 (or any BuildCookRun) when the chunk paks
# already exist under build-current/Win64. Also handy to re-stage after a
# partial -Only run or a moved manifest.
#
# The refreshed manifest carries per-world download_url pointing at the GitHub
# release assets under the stable `dlc` tag (published by release-dlc.ps1).
#
#   powershell -File Tools/stage-dlc-win.ps1
#   powershell -File Tools/stage-dlc-win.ps1 -Only Murex
param(
    [string]$Only = ''
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$archive = Join-Path $repo 'build-current/Win64'

$dlcChunks = @(
    @{ World = 'Murex';           Chunk = 1 },
    @{ World = 'NeonAbyss';       Chunk = 2 },
    @{ World = 'Ravenstonefield'; Chunk = 3 },
    @{ World = 'Yunsha';          Chunk = 4 }
)

if ($Only) {
    $dlcChunks = @($dlcChunks | Where-Object { $_.World -eq $Only })
    if ($dlcChunks.Count -eq 0) { throw "Unknown world: $Only" }
}

$dlcOut = Join-Path $repo 'build-current/WindowsDLC'
$serverOut = Join-Path $repo 'build-current/DLCServer'
$releaseTag = 'dlc'
$releaseBase = "https://github.com/dantiel/BORN-2-FLAP/releases/download/$releaseTag/"
New-Item -ItemType Directory -Force -Path $dlcOut | Out-Null
New-Item -ItemType Directory -Force -Path $serverOut | Out-Null

foreach ($c in $dlcChunks) {
    $pattern = "pakchunk$($c.Chunk)-*.pak"
    $found = Get-ChildItem -Path $archive -Recurse -File -Filter $pattern -ErrorAction SilentlyContinue |
             Where-Object { $_.Name -notmatch 'optional' } |
             Sort-Object Length -Descending |
             Select-Object -First 1
    if ($found) {
        $dst = Join-Path $dlcOut "$($c.World).b2f-world"
        Copy-Item -LiteralPath $found.FullName -Destination $dst -Force
        Copy-Item -LiteralPath $found.FullName -Destination (Join-Path $serverOut "$($c.World).b2f-world") -Force
        Write-Host "DLC staged: $($c.World).b2f-world ($([math]::Round($found.Length/1MB,1)) MB)" -ForegroundColor Green
    } else {
        Write-Host "WARNING: no staged pak found for chunk $($c.Chunk) ($($c.World))" -ForegroundColor Yellow
    }
}

# Refresh the manifest (size + sha1; empty download_url -> runtime BaseURL fallback).
$manifestPath = Join-Path $repo 'Unreal/Born2Flap/Config/DLCManifest.json'
if (Test-Path -LiteralPath $manifestPath) {
    $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    foreach ($w in $manifest.worlds) {
        $pak = Join-Path $dlcOut "$($w.name).b2f-world"
        if (Test-Path -LiteralPath $pak) {
            $hash = Get-FileHash -Algorithm SHA1 -LiteralPath $pak
            $w.size_bytes = [int64](Get-Item -LiteralPath $pak).Length
            $w.sha1 = $hash.Hash.ToLowerInvariant()
            $w.download_url = "$releaseBase$($w.name).b2f-world"
            Write-Host "Manifest updated: $($w.name) sha1=$($w.sha1) size=$($w.size_bytes)" -ForegroundColor Green
        } else {
            Write-Host "Manifest: no staged pak for $($w.name); keeping existing size/sha1" -ForegroundColor Yellow
        }
    }
    $json = $manifest | ConvertTo-Json -Depth 10
    [System.IO.File]::WriteAllText($manifestPath, $json, (New-Object System.Text.UTF8Encoding($false)))
    Copy-Item -LiteralPath $manifestPath -Destination (Join-Path $serverOut 'DLCManifest.json') -Force
} else {
    Write-Host "WARNING: DLC manifest not found: $manifestPath" -ForegroundColor Yellow
}

Write-Host "STAGE_EXIT=$LASTEXITCODE"