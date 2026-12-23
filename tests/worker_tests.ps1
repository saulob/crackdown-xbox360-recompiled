# The Node test suite of the crackdown Worker, and tools\worker.ps1 against a stand-in Wrangler in an isolated temporary
# folder. Headless: no network, no deployment, nothing uploaded.
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$workerDir = Join-Path $repoRoot 'server\crackdown'
$script = Join-Path $repoRoot 'tools\worker.ps1'

if (-not (Get-Command node -ErrorAction SilentlyContinue)) {
    Write-Output 'BLOCKED: node not found; install Node.js 22.13 or later (https://nodejs.org) to run the Worker tests'
    exit 78
}

$problems = [System.Collections.Generic.List[string]]::new()
foreach ($retired in 'server\lobby', 'server\crackdown-bug-reports', 'tools\online-lobby.ps1') {
    if (Test-Path -LiteralPath (Join-Path $repoRoot $retired)) { $problems.Add("retired path still present: $retired") }
}
$parameters = [System.Management.Automation.Language.Parser]::ParseFile($script, [ref]$null, [ref]$null).ParamBlock.Parameters
$names = @($parameters | ForEach-Object { $_.Name.VariablePath.UserPath })
if (($names -join ',') -ne 'DryRun') { $problems.Add("tools\worker.ps1 takes: $($names -join ','), expected only DryRun") }
if ((Get-Content -Raw -LiteralPath $script) -match "'(login|delete|secret)'") {
    $problems.Add('tools\worker.ps1 must pass Wrangler no log in, delete or secret command')
}

$temp = Join-Path ([System.IO.Path]::GetTempPath()) ('crackdown-worker-tests-' + [Guid]::NewGuid().ToString('N'))
if ([System.IO.Path]::GetFullPath($temp).StartsWith($repoRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
    [Console]::Error.WriteLine('worker: the temporary folder is inside the repository')
    exit 1
}
[void](New-Item -ItemType Directory -Path $temp)
$savedPath = $env:PATH
try {
    $record = Join-Path $temp 'arguments.txt'
    # Only -DryRun is ever run, and PATH holds no other Wrangler.
    Set-Content -LiteralPath (Join-Path $temp 'wrangler.cmd') -Value "@echo off`r`n>`"$record`" echo %*`r`nexit /b 7"
    $env:PATH = "$temp;$env:SystemRoot\System32"
    $shell = (Get-Process -Id $PID).Path
    # Windows PowerShell 5.1 raises redirected stderr as an error under 'Stop'.
    $ErrorActionPreference = 'Continue'
    try { $output = & $shell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $script -DryRun 2>&1 | Out-String } finally { $ErrorActionPreference = 'Stop' }
    if ($LASTEXITCODE -ne 7) { $problems.Add("tools\worker.ps1 -DryRun did not pass on Wrangler's exit code: $LASTEXITCODE $output") }
    $given = if (Test-Path -LiteralPath $record) { (Get-Content -Raw -LiteralPath $record).Trim() } else { '' }
    if ($given -notmatch '^deploy --dry-run --outdir ') { $problems.Add("unexpected Wrangler arguments: $given") }
} finally {
    $env:PATH = $savedPath
    Remove-Item -LiteralPath $temp -Recurse -Force
}
foreach ($problem in $problems) { [Console]::Error.WriteLine("worker: $problem") }

Push-Location -LiteralPath $workerDir
try {
    & node --test "test/*.test.js"
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}
if ($problems.Count -gt 0 -and $code -eq 0) { $code = 1 }
exit $code
