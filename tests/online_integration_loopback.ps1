# Automated tests only: runs online_integration_tests (several real clients: friends, invites, sessions, relay) against
# the Worker's logic served on loopback with an in-memory database. It is stopped afterwards and writes nothing.
# Players always use the deployed Worker.
param([Parameter(Mandatory = $true)][string]$TestProgram)
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$server = Join-Path $repoRoot 'server\crackdown\local\server.js'
$node = Get-Command node -ErrorAction SilentlyContinue
if (-not $node) {
    Write-Output 'BLOCKED: node not found; install Node.js 22.13 or later to run the online integration tests'
    exit 78
}
if (-not (Test-Path -LiteralPath $TestProgram -PathType Leaf)) {
    [Console]::Error.WriteLine("online: not built: $TestProgram")
    exit 1
}

$port = 18000 + (Get-Random -Maximum 2000)
$start = [Diagnostics.ProcessStartInfo]::new($node.Source)
# One string: the .NET Framework of Windows PowerShell 5.1 has no ProcessStartInfo.ArgumentList.
$start.Arguments = "--no-warnings `"$server`" --host 127.0.0.1 --port $port --db :memory:"
$start.UseShellExecute = $false
$start.CreateNoWindow = $true
$start.RedirectStandardInput = $true
$start.RedirectStandardOutput = $true
$start.RedirectStandardError = $true
$start.WorkingDirectory = $repoRoot
$start.Environment['CRACKDOWN_TEST_SERVICE_STOP_ON_STDIN_END'] = '1'
$lobby = [Diagnostics.Process]::Start($start)
$stdout = $lobby.StandardOutput.ReadToEndAsync()
$stderr = $lobby.StandardError.ReadToEndAsync()

$code = 1
try {
    $listening = $false
    for ($i = 0; $i -lt 100 -and -not $listening -and -not $lobby.HasExited; $i++) {
        try { ([Net.Sockets.TcpClient]::new('127.0.0.1', $port)).Close(); $listening = $true } catch { Start-Sleep -Milliseconds 100 }
    }
    if (-not $listening) {
        [Console]::Error.WriteLine('online: the loopback service did not start')
    } else {
        $env:CRACKDOWN_LOBBY_TEST_URL = "ws://127.0.0.1:$port/"
        & $TestProgram
        $code = $LASTEXITCODE
        # 77 means the program had nothing to run against; here the service is up, so that is a failure too.
        if ($code -eq 77) { $code = 1 }
    }
} finally {
    Remove-Item Env:CRACKDOWN_LOBBY_TEST_URL -ErrorAction SilentlyContinue
    if (-not $lobby.HasExited) {
        try { $lobby.StandardInput.Close() } catch { }
        if (-not $lobby.WaitForExit(5000)) {
            $lobby.Kill()  # the service starts no process of its own
            $lobby.WaitForExit()
        }
    }
    if ($code -ne 0) {
        foreach ($line in (($stdout.Result + $stderr.Result) -split "`r?`n" | Select-Object -Last 20)) { Write-Output "service: $line" }
    }
}
exit $code
