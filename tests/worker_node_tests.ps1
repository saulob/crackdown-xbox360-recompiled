# Runs the bug-report Worker's own Node test suite. Headless: no network, no deployment.
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$workerDir = Join-Path $repoRoot 'server\crackdown-bug-reports'

if (-not (Get-Command node -ErrorAction SilentlyContinue)) {
    [Console]::Error.WriteLine('worker: node not found; install Node.js (https://nodejs.org) to run the Worker tests')
    exit 1
}
if (-not (Test-Path -LiteralPath $workerDir -PathType Container)) {
    [Console]::Error.WriteLine("worker: missing folder $workerDir")
    exit 1
}

Push-Location -LiteralPath $workerDir
try {
    & node --test "test/*.test.js"
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}
exit $code