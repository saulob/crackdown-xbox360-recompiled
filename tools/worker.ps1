# Bundles/deploys the bug-report Worker (server\crackdown-bug-reports) with Wrangler.
#   .\tools\worker.ps1            npx wrangler deploy
#   .\tools\worker.ps1 -DryRun    npx wrangler deploy --dry-run (bundles only, uploads nothing)
# Configuration (routes, secrets, Durable Object/SQLite bindings) lives in wrangler.toml and Cloudflare.
param([switch]$DryRun)

$ErrorActionPreference = 'Stop'

function Fail([string]$message) {
    [Console]::Error.WriteLine("worker: $message")
    exit 1
}

$repoRoot = Split-Path -Parent $PSScriptRoot
$workerDir = Join-Path $repoRoot 'server\crackdown-bug-reports'

if (-not (Test-Path -LiteralPath $workerDir -PathType Container)) { Fail "missing folder $workerDir" }
$configPath = Join-Path $workerDir 'wrangler.toml'
if (-not (Test-Path -LiteralPath $configPath -PathType Leaf)) {
    Fail "missing $configPath (the Wrangler configuration)"
}

$configText = Get-Content -Raw -LiteralPath $configPath
if ($configText -match '(?m)^\s*main\s*=\s*"([^"]+)"') {
    $entry = Join-Path $workerDir $Matches[1]
    if (-not (Test-Path -LiteralPath $entry -PathType Leaf)) {
        Fail "missing $entry (the entry point named by wrangler.toml)"
    }
}
if ($configText -notmatch '(?m)^\s*name\s*=\s*"crackdown-bug-reports"') {
    Fail 'wrangler.toml name is not "crackdown-bug-reports"; refusing to deploy under another identity'
}
if (-not $DryRun -and $configText -match '(?m)^\s*namespace_id\s*=\s*"0"') {
    Fail 'wrangler.toml ratelimits namespace_id is still the "0" placeholder; create the rate-limit namespace in Cloudflare and set it before deploying'
}

if (-not (Get-Command npx -ErrorAction SilentlyContinue)) {
    Fail 'npx not found; install Node.js (https://nodejs.org) and open a new terminal'
}

$wrangler = @('wrangler', 'deploy')
if ($DryRun) { $wrangler += '--dry-run' }

Push-Location -LiteralPath $workerDir
try {
    & npx @wrangler
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}

if ($code -ne 0) {
    [Console]::Error.WriteLine("worker: wrangler exited with code $code")
    exit $code
}
if ($DryRun) {
    Write-Host 'Worker bundle checked (dry run, nothing uploaded).'
} else {
    Write-Host 'Worker deployed.'
}