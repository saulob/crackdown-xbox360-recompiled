# The Windows build environment the official scripts prepare, and the SDK source workspace the tests read. A step that runs
# without the Visual Studio environment fails in rc.exe with RC1015 (cannot open include file 'winresrc.h') and leaves MSYS2
# tools in a CMake cache; a workspace another platform patched fails tests on code that is right. Fake folders and a temporary
# git checkout only; the machine's own environment is read, saved and restored, and no build runs.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
$script:BuildToolchain = $null
. (Join-Path $PSScriptRoot '..\tools\rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot '..\tools\_test_runner.ps1')

$script:failures = 0
$script:checks = 0
function Check([bool]$Condition, [string]$What) {
    $script:checks++
    if (-not $Condition) { $script:failures++; Write-Output "FAIL $What" }
}
function Read-Text([string]$Relative) { return [IO.File]::ReadAllText((Join-Path $repoRoot $Relative)).Replace("`r`n", "`n") }

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot ('crackdown-build-environment-' + [guid]::NewGuid().ToString('N'))) $tempRoot $repoRoot
New-Item -ItemType Directory -Path $work | Out-Null
$saved = Save-BuildEnvironment

try {
    # --- the resource compiler environment, on stand-ins
    $headers = Join-Path $work 'um'
    $other = Join-Path $work 'shared'
    $bin = Join-Path $work 'bin'
    New-Item -ItemType Directory -Path $headers, $other, $bin | Out-Null
    [IO.File]::WriteAllText((Join-Path $headers 'winresrc.h'), '/* stand-in */')
    [IO.File]::WriteAllText((Join-Path $bin 'rc.exe'), 'stand-in')
    $env:PATHEXT = '.EXE;.CMD'
    $withoutRc = Join-Path $work 'empty-path'
    New-Item -ItemType Directory -Path $withoutRc | Out-Null

    $env:INCLUDE = ''
    $env:PATH = $withoutRc
    $problems = @(Get-ResourceCompilerEnvironmentProblems)
    Check ($problems.Count -eq 1 -and $problems[0] -match 'INCLUDE is empty') 'a process without INCLUDE is refused, as the one that failed with RC1015 was'
    Remove-Item Env:INCLUDE -ErrorAction SilentlyContinue  # Windows PowerShell 5.1 already removed it when it was set to ''
    Check ((@(Get-ResourceCompilerEnvironmentProblems) -join ' ') -match 'INCLUDE is empty') 'an unset INCLUDE is refused too'

    $env:INCLUDE = "$other;C:\nowhere"
    $problems = @(Get-ResourceCompilerEnvironmentProblems)
    Check (($problems -join ' ') -match 'winresrc\.h' -and ($problems -join ' ') -match 'rc\.exe is not on PATH') 'INCLUDE without winresrc.h and no rc.exe are both reported'

    $env:INCLUDE = "$other;$headers"
    $env:PATH = "$withoutRc;$bin"
    Check (@(Get-ResourceCompilerEnvironmentProblems).Count -eq 0) 'winresrc.h in one INCLUDE folder and rc.exe on PATH are enough'
    $env:PATH = $withoutRc
    $problems = @(Get-ResourceCompilerEnvironmentProblems)
    Check ($problems.Count -eq 1 -and $problems[0] -match 'rc\.exe is not on PATH') 'a missing rc.exe is reported on its own'

    # --- MSYS2 tools in a CMake cache
    $cache = @{ PKG_CONFIG_EXECUTABLE = 'C:/msys64/mingw64/bin/pkg-config.exe'; PYTHON_EXECUTABLE = 'C:\msys64\ucrt64\bin\python3.exe'
        CMAKE_RC_COMPILER = 'E:/Windows Kits/10/bin/10.0.26100.0/x64/rc.exe'; CMAKE_C_COMPILER = 'C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/Llvm/x64/bin/clang.exe'
        CMAKE_MAKE_PROGRAM = 'C:/tools/msys640/ninja.exe' }
    $msys = @(Get-CMakeCacheMsysEntries $cache)
    Check ($msys.Count -eq 2 -and $msys[0] -match '^PKG_CONFIG_EXECUTABLE=' -and $msys[1] -match '^PYTHON_EXECUTABLE=') 'the MSYS2 entries of a cache are named, and only those'
    Check (@(Get-CMakeCacheMsysEntries @{ A = 'x'; B = 'C:/Windows/System32/cmd.exe' }).Count -eq 0) 'a cache without MSYS2 tools has none'
    $cacheFolder = Join-Path $work 'cache'
    New-Item -ItemType Directory -Path $cacheFolder | Out-Null
    [IO.File]::WriteAllText((Join-Path $cacheFolder 'CMakeCache.txt'), "PKG_CONFIG_EXECUTABLE:FILEPATH=C:/msys64/mingw64/bin/pkg-config.exe`nCMAKE_BUILD_TYPE:STRING=Release`n")
    Check (@(Get-CMakeCacheMsysEntries (Read-CMakeCache $cacheFolder)).Count -eq 1) 'the entries are read from a real CMakeCache.txt'
    $before = [IO.File]::ReadAllText((Join-Path $cacheFolder 'CMakeCache.txt'))
    $null = Get-CMakeCacheMsysEntries (Read-CMakeCache $cacheFolder)
    Check ([IO.File]::ReadAllText((Join-Path $cacheFolder 'CMakeCache.txt')) -ceq $before) 'looking at a cache never changes it'

    # --- the machine's Visual Studio environment, when there is one: what Import-BuildEnvironment makes is what rc.exe needs
    Restore-BuildEnvironment $saved
    $toolchain = $null
    try { $toolchain = Get-BuildToolchain } catch { Write-Output "Visual Studio is not installed here: the real environment check was left out ($($_.Exception.Message))" }
    if ($toolchain) {
        Remove-Item Env:INCLUDE -ErrorAction SilentlyContinue
        Check (@(Get-ResourceCompilerEnvironmentProblems | Where-Object { $_ -match 'INCLUDE' }).Count -eq 1) 'a process that never loaded the Visual Studio environment has no INCLUDE: the RC1015 case'
        Restore-BuildEnvironment $saved
        Import-BuildEnvironment $toolchain
        Check (@(Get-ResourceCompilerEnvironmentProblems).Count -eq 0) 'after Import-BuildEnvironment winresrc.h is in INCLUDE and rc.exe is on PATH'
        Check (-not (($env:PATH -split ';') | Where-Object { $_ -match '(?i)\\msys(32|64)\\' })) 'and MSYS2 is not on PATH'
        Restore-BuildEnvironment $saved
    }

    # --- the source workspace a test reads holds this platform's series
    $layout = Get-RexglueLayout $repoRoot 'Release'
    $patches = @(Get-RexglueRuntimePatches $layout.PatchDir)
    $series = Get-SdkPatchSeriesStamp $layout.Baseline $patches
    $checkout = Join-Path $work 'sdk'
    New-Item -ItemType Directory -Path $checkout | Out-Null
    [IO.File]::WriteAllText((Join-Path $checkout 'tracked.txt'), "one`n")
    & git -C $checkout init -q
    & git -C $checkout -c core.autocrlf=false -c core.safecrlf=false add tracked.txt 2>$null
    & git -C $checkout -c user.name=test -c user.email=test@example.invalid commit -q -m base
    $workspace = [pscustomobject]@{ Path = $checkout }
    $problem = Get-SdkWorkspaceSeriesProblem $layout $workspace
    Check ($problem -match 'does not hold the windows patch series' -and $problem -match "$($patches.Count) patches") 'a checkout without the series stamp is refused, naming the platform and the patch count'
    [IO.File]::WriteAllText((Join-Path $checkout 'tracked.txt'), "one patched`n")
    Write-SdkWorkspaceStamp $checkout $series
    Check ((Get-SdkWorkspaceSeriesProblem $layout $workspace) -eq '') 'a checkout stamped with the series and unchanged since is accepted'
    Check ((Update-SdkWorkspaceSeries $layout $workspace) -eq '') 'an accepted workspace is not prepared again'
    [IO.File]::WriteAllText((Join-Path $checkout 'tracked.txt'), "one patched by the other platform`n")
    Check ([bool]((Get-SdkWorkspaceSeriesProblem $layout $workspace) -match 'another platform'))  'a file changed after the stamp (the other platform'"'"'s series) is refused'
    [IO.File]::WriteAllText((Join-Path $checkout 'tracked.txt'), "one patched`n")
    Check ((Get-SdkWorkspaceSeriesProblem $layout $workspace) -eq '') 'and accepted again when it is back'
    $fakeRoot = Join-Path $work 'fake-builder'
    New-Item -ItemType Directory -Path (Join-Path $fakeRoot 'tools') | Out-Null
    [IO.File]::WriteAllText((Join-Path $fakeRoot 'tools\build-patched-rexruntime.ps1'),
        "param([string]`$Config, [switch]`$PrepareSource)`nWrite-Host 'ReXGlue source: prepared'`n[IO.File]::WriteAllText('$(Join-Path $checkout 'tracked.txt')', `"one patched``n`")`n")
    $fakeLayout = [ordered]@{}
    foreach ($key in $layout.Keys) { $fakeLayout[$key] = $layout[$key] }
    $fakeLayout['Root'] = $fakeRoot
    [IO.File]::WriteAllText((Join-Path $checkout 'tracked.txt'), "one patched by the other platform`n")
    $prepared = @(Update-SdkWorkspaceSeries $fakeLayout $workspace)
    Check ($prepared.Count -eq 1 -and $prepared[0] -eq '') "the output of a successful preparation is not reported as a problem ($($prepared -join ' | '))"
    [IO.File]::WriteAllText((Join-Path $checkout 'added.txt'), "new`n")
    Check ((Get-SdkWorkspaceSeriesProblem $layout $workspace) -ne '') 'a file added after the stamp is refused'
    $linuxStamp = $series
    $changedSeries = Get-SdkPatchSeriesStamp $layout.Baseline @($patches | Select-Object -Skip 1)
    Remove-Item -LiteralPath (Join-Path $checkout 'added.txt')
    Write-SdkWorkspaceStamp $checkout $changedSeries
    Check ((Get-SdkWorkspaceSeriesProblem $layout $workspace) -ne '') 'a stamp of another series (one patch fewer) is refused'

    # --- what the scripts are wired to
    $internal = Read-Text 'tools\run-sdk-internal-test.ps1'
    Check ($internal.Contains('Import-BuildEnvironment $toolchain') -and $internal.Contains('Restore-BuildEnvironment $savedEnvironment')) 'the SDK-internal test step loads the Visual Studio environment and restores the caller''s'
    Check ($internal.Contains('Get-ResourceCompilerEnvironmentProblems') -and $internal.Contains('exit 78')) 'it is blocked, not failed late, when the environment cannot build resources'
    Check ($internal.IndexOf('Import-BuildEnvironment') -lt $internal.IndexOf('Invoke-SdkInternalTest -Name')) 'the environment is ready before the configure and the build'
    Check ($internal.Contains('Get-SdkWorkspaceSeriesProblem')) 'the step does not build inside a workspace of another series'
    $test = Read-Text 'tools\test.ps1'
    Check ($test.Contains('Update-SdkWorkspaceSeries') -and $test.Contains('Get-SdkWorkspaceSeriesProblem')) 'test.ps1 puts the series back before it builds tests that read the workspace, and stops with -NoBuild'
    Check ($test.IndexOf('Update-SdkWorkspaceSeries') -lt $test.IndexOf('$conditionalHeaders = @{') -or $test.IndexOf('Update-SdkWorkspaceSeries') -lt $test.IndexOf('function Get-DiscoveredPureTargets')) 'and before the tests are discovered'
    $builder = Read-Text 'tools\build-patched-rexruntime.ps1'
    Check ($builder.Contains('[switch]$PrepareSource') -and $builder.Contains('Initialize-RexglueSource $Layout $workspace $patches')) 'the builder can only prepare the source, with no toolchain'
    Check ($builder.IndexOf('if ($PrepareSource)') -lt $builder.IndexOf('Get-BuildToolchain')) 'and does so before it looks for a compiler'
    foreach ($script in 'tools\run-sdk-internal-test.ps1', 'tools\test.ps1', 'tools\build.ps1') {
        $text = Read-Text $script
        Check (-not ($text -match 'Remove-Item[^\n]*CMakeCache')) "$script never deletes a CMake cache"
    }
} finally {
    Restore-BuildEnvironment $saved
    $safe = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
    if (Test-Path -LiteralPath $safe) { Remove-Item -LiteralPath $safe -Recurse -Force }
}

if ($script:failures -gt 0) {
    Write-Output "windows_build_environment_tests: FAILED ($script:checks checks, $script:failures failed)"
    exit 1
}
Write-Output "windows_build_environment_tests: passed ($script:checks checks)"
exit 0
