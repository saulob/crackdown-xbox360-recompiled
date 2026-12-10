# Deploys the one production Cloudflare Worker "crackdown" (server\crackdown) with the Wrangler already installed and
# signed in on this PC. It installs nothing, never logs in and never sets a secret.
#   .\tools\worker.ps1            wrangler deploy
#   .\tools\worker.ps1 -DryRun    wrangler deploy --dry-run (bundles into a temporary folder, uploads nothing)
param([switch]$DryRun)

$ErrorActionPreference = 'Stop'

function Fail([string]$message) {
    [Console]::Error.WriteLine("worker: $message")
    exit 1
}

$repoRoot = Split-Path -Parent $PSScriptRoot
$workerDir = Join-Path $repoRoot 'server\crackdown'
$configPath = Join-Path $workerDir 'wrangler.toml'

if (-not (Test-Path -LiteralPath $workerDir -PathType Container)) { Fail "missing folder $workerDir" }
if (-not (Test-Path -LiteralPath $configPath -PathType Leaf)) { Fail "missing $configPath, the Wrangler configuration" }
$config = Get-Content -Raw -LiteralPath $configPath

if ($config -notmatch '(?m)^name\s*=\s*"crackdown"\s*$') { Fail "$configPath does not name the crackdown Worker" }
if ($config -notmatch '(?m)^main\s*=\s*"([^"]+)"') { Fail "$configPath names no entry point" }
$entry = Join-Path $workerDir $Matches[1]
if (-not (Test-Path -LiteralPath $entry -PathType Leaf)) { Fail "missing $entry, the entry point named by wrangler.toml" }
$source = Get-Content -Raw -LiteralPath $entry
foreach ($class in 'CrackdownLobby', 'CrackdownMatch', 'BugReportDesk') {
    if ($config -notmatch ('class_name\s*=\s*"' + $class + '"')) { Fail "wrangler.toml does not bind the Durable Object $class" }
    if ($config -notmatch ('new_sqlite_classes\s*=\s*\[[^\]]*"' + $class + '"')) { Fail "no migration creates $class" }
    if ($source -notmatch ('(?m)^export class ' + $class + '\b')) { Fail "$entry does not export $class" }
}
foreach ($limiter in 'WS_UPGRADE_LIMITER', 'REPORT_LIMITER') {
    if ($config -notmatch ('name\s*=\s*"' + $limiter + '"\s*namespace_id\s*=\s*"[1-9][0-9]*"')) {
        Fail "wrangler.toml has no $limiter rate limit with its own namespace_id"
    }
}
if ($config -match '(?m)^\s*\w*(TOKEN|SECRET)\w*\s*=') {
    Fail 'wrangler.toml assigns a secret; secrets are set with "npx wrangler secret put", never in a tracked file'
}

# Only a Wrangler that is already there: "npx --no-install" refuses to download one.
$wrangler = Get-Command wrangler -ErrorAction SilentlyContinue
if ($wrangler) {
    $program = $wrangler.Source
    $arguments = @('deploy')
} elseif (Get-Command npx -ErrorAction SilentlyContinue) {
    $program = 'npx'
    $arguments = @('--no-install', 'wrangler', 'deploy')
} else {
    Fail 'Wrangler was not found. Install it (npm install -g wrangler) and sign in with: wrangler login'
}

$bundle = $null
if ($DryRun) {
    $bundle = Join-Path ([System.IO.Path]::GetTempPath()) ('crackdown-worker-dryrun-' + [Guid]::NewGuid().ToString('N'))
    $arguments += @('--dry-run', '--outdir', $bundle)
}

Push-Location -LiteralPath $workerDir
try {
    & $program @arguments
    $code = $LASTEXITCODE
} finally {
    Pop-Location
    # Only the folder named above, which this run alone could have created.
    if ($bundle -and (Test-Path -LiteralPath $bundle -PathType Container)) { Remove-Item -LiteralPath $bundle -Recurse -Force }
}

if ($code -ne 0) {
    [Console]::Error.WriteLine("worker: wrangler exited with code $code")
    exit $code
}
Write-Host ($(if ($DryRun) { 'crackdown bundle checked (dry run, nothing uploaded).' } else { 'crackdown deployed.' }))
