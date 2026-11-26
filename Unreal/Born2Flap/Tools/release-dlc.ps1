# Publish the world DLC as GitHub release assets under a stable tag, and keep
# DLCManifest.json pointing at them. The in-game downloader reads the manifest
# from the repo (raw.githubusercontent.com, via ManifestURL in DefaultGame.ini)
# and downloads each <World>.b2f-world from this release (302 -> storage CDN).
#
# Prerequisites:
#   1. gh CLI installed + authenticated:  gh auth login
#   2. Staged paks: run build-dlc-win.ps1 once, or let this script stage them.
#
# Usage:
#   powershell -File Tools/release-dlc.ps1              # stage + release all 4 worlds
#   powershell -File Tools/release-dlc.ps1 -Tag dlc     # (default tag is `dlc`)
#
# The release tag is intentionally stable (`dlc`): re-running updates the
# existing release's assets in place, so the manifest URLs never rot. Bump the
# tag only when you want a parallel, versioned set of packages.
param(
    [string]$Tag = 'dlc',
    [string]$Repo = 'dantiel/BORN-2-FLAP',
    [switch]$SkipStage
)

$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path

if (-not (Get-Command gh -ErrorAction SilentlyContinue)) {
    throw "gh CLI not found. Install from https://cli.github.com and run 'gh auth login'."
}
gh auth status 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) {
    throw "gh is not authenticated. Run 'gh auth login' first."
}

# Stage paks + refresh DLCManifest.json (size/sha1/download_url -> this release).
if (-not $SkipStage) {
    & (Join-Path $PSScriptRoot 'stage-dlc-win.ps1')
    if ($LASTEXITCODE -ne 0) { throw "staging failed" }
}

$serverDir = Join-Path $repoRoot 'build-current/DLCServer'
$manifestPath = Join-Path $repoRoot 'Unreal/Born2Flap/Config/DLCManifest.json'

$worlds = @('Murex', 'NeonAbyss', 'Ravenstonefield', 'Yunsha')
$assets = @()
foreach ($w in $worlds) {
    $p = Join-Path $serverDir "$w.b2f-world"
    if (Test-Path -LiteralPath $p) { $assets += $p }
    else { Write-Host "WARNING: staged pak missing: $p" -ForegroundColor Yellow }
}
if ($assets.Count -eq 0) { throw "No staged paks found — run build-dlc-win.ps1 first." }

# Ship a copy of the manifest as a release asset too (handy mirror of the raw copy).
$releaseManifest = Join-Path $serverDir 'DLCManifest.json'
Copy-Item -LiteralPath $manifestPath -Destination $releaseManifest -Force
$assets += $releaseManifest

$title = 'BORN 2 FLAP — World DLC'
$notes = @"
Per-world DLC packages (`<World>.b2f-world`) for the in-game downloader.
Each file is a classic UE .pak carrying one world's full `/Game/<World>` directory
(including its radio soundtrack). The catalogue `DLCManifest.json` is also served
from the repo (raw) and points here for the pak binaries.

Verify integrity in-game: the downloader checks `size_bytes` + `sha1` before mounting.
"@

$existing = gh release view $Tag --repo $Repo --json tagName 2>$null
if ($LASTEXITCODE -eq 0) {
    Write-Host "Release tag '$Tag' exists — uploading/updating assets." -ForegroundColor Cyan
    gh release upload $Tag --repo $Repo --clobber @assets
} else {
    Write-Host "Creating release tag '$Tag'." -ForegroundColor Cyan
    gh release create $Tag --repo $Repo --title $title --notes $notes --prerelease @assets
}

if ($LASTEXITCODE -ne 0) { throw "gh release failed" }
Write-Host "DLC live at https://github.com/$Repo/releases/tag/$Tag" -ForegroundColor Green
