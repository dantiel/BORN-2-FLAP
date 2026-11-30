# Serve the staged DLC (build-current/DLCServer) over a local HTTP server for
# testing the in-game download flow. Run build-dlc-win.ps1 first to populate the
# folder with <World>.b2f-world paks + DLCManifest.json, then:
#
#   powershell -File Tools/serve-dlc.ps1
#
# The game reads ManifestURL/BaseURL from DefaultGame.ini [Born2FlapDLC], which
# already point at http://127.0.0.1:8000 for local testing.
param([int]$Port = 8000)
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$serverDir = Join-Path $repo 'build-current/DLCServer'
if (!(Test-Path -LiteralPath $serverDir)) {
    throw "DLC server dir not found: $serverDir (run build-dlc-win.ps1 first)"
}
Write-Host "Serving DLC from $serverDir on http://127.0.0.1:$Port" -ForegroundColor Cyan
Write-Host "Press Ctrl+C to stop." -ForegroundColor Cyan
python -m http.server $Port --directory $serverDir
