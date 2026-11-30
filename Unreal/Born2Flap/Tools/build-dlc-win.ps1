# Cook + stage the downloadable worlds for Windows (Win64) as DLC paks.
#
# Produces build-current/WindowsDLC/<World>.b2f-world for each non-base world
# (chunk 1..4) and refreshes Unreal/Born2Flap/Config/DLCManifest.json with the
# real byte size + sha1. The base game (chunk 0: Shiomori + shared content) is
# NOT staged here — it stays in the shipped build.
#
# Chunk IDs MUST match Tools/create_dlc_chunks.py, build-android.ps1 and
# Source/Born2Flap/DLC/Born2FlapDLCSubsystem.cpp.
#
# Usage:
#   powershell -File Tools/build-dlc-win.ps1
#   powershell -File Tools/build-dlc-win.ps1 -Only Murex
param(
    [string]$EngineRoot = 'V:\UE_5.8\UE_5.8',
    [string]$Only = ''   # restrict to a single world name, e.g. 'Murex'
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$project = Join-Path $repo 'Unreal/Born2Flap/Born2Flap.uproject'
$config = 'Development'
$archive = Join-Path $repo 'build-current/Win64'

$uat = Join-Path $EngineRoot 'Engine/Build/BatchFiles/RunUAT.bat'
if (!(Test-Path -LiteralPath $uat)) {
    throw "RunUAT.bat not found at $uat"
}

Write-Host "== Windows DLC BuildCookRun ($config) ==" -ForegroundColor Cyan
Write-Host "Engine: $EngineRoot"
Write-Host "Project: $project"
Write-Host "Archive: $archive"

& $uat BuildCookRun `
    -project="$project" `
    -platform=Win64 `
    -clientconfig="$config" `
    -cook -stage -pak -archive `
    -archivedirectory="$archive" `
    -utf8output

if ($LASTEXITCODE -ne 0) {
    Write-Host "Cook failed; skipping DLC chunk staging." -ForegroundColor Yellow
    exit $LASTEXITCODE
}

# --- DLC chunk staging -----------------------------------------------------
# bGenerateChunks=True (DefaultGame.ini) makes the cook emit pakchunk<N>-<platform>.pak.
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
        # Also mirror into DLCServer (what the local HTTP server serves).
        Copy-Item -LiteralPath $found.FullName -Destination (Join-Path $serverOut "$($c.World).b2f-world") -Force
        Write-Host "DLC staged: $($c.World).b2f-world ($([math]::Round($found.Length/1MB,1)) MB)" -ForegroundColor Green
    } else {
        Write-Host "WARNING: no staged pak found for chunk $($c.Chunk) ($($c.World))" -ForegroundColor Yellow
    }
}

# --- Refresh DLC manifest (size + sha1, empty download_url -> BaseURL) ------
$manifestPath = Join-Path $repo 'Unreal/Born2Flap/Config/DLCManifest.json'
if (Test-Path -LiteralPath $manifestPath) {
    $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    foreach ($w in $manifest.worlds) {
        $pak = Join-Path $dlcOut "$($w.name).b2f-world"
        if (Test-Path -LiteralPath $pak) {
            $hash = Get-FileHash -Algorithm SHA1 -LiteralPath $pak
            $w.size_bytes = [int64](Get-Item -LiteralPath $pak).Length
            $w.sha1 = $hash.Hash.ToLowerInvariant()
            # Empty download_url -> runtime falls back to BaseURL + <name>.b2f-world.
            $w.download_url = ''
            Write-Host "Manifest updated: $($w.name) sha1=$($w.sha1) size=$($w.size_bytes)" -ForegroundColor Green
        } else {
            Write-Host "Manifest: no staged pak for $($w.name); keeping existing size/sha1" -ForegroundColor Yellow
        }
    }
    $json = $manifest | ConvertTo-Json -Depth 10
    [System.IO.File]::WriteAllText($manifestPath, $json, (New-Object System.Text.UTF8Encoding($false)))

    # Mirror the manifest into DLCServer so it is served alongside the paks.
    Copy-Item -LiteralPath $manifestPath -Destination (Join-Path $serverOut 'DLCManifest.json') -Force
} else {
    Write-Host "WARNING: DLC manifest not found: $manifestPath" -ForegroundColor Yellow
}

Write-Host "BUILD_EXIT=$LASTEXITCODE"
exit $LASTEXITCODE
