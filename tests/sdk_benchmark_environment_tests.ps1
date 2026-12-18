# tools\_benchmark_env.ps1 with synthetic processor buffers and ninja files: the topology and the affinity plan, the pinning of
# this process only, and the build identity that decides whether a run's harness compiles like the shipped code.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $repoRoot 'tools\_benchmark_env.ps1')

$script:checks = 0
$script:failures = 0
function Check([bool]$Condition, [string]$What) {
    $script:checks++
    if (-not $Condition) { $script:failures++; Write-Output "FAIL: $What" }
}

# One SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX of RelationProcessorCore: 8 bytes of header, then the processor relationship.
function New-CoreEntry([int]$EfficiencyClass, [UInt64]$Mask, [int]$Group = 0) {
    $bytes = New-Object byte[] 48
    [BitConverter]::GetBytes([int]0).CopyTo($bytes, 0)
    [BitConverter]::GetBytes([int]48).CopyTo($bytes, 4)
    $bytes[8] = 1
    $bytes[9] = [byte]$EfficiencyClass
    [BitConverter]::GetBytes([uint16]1).CopyTo($bytes, 30)
    [BitConverter]::GetBytes($Mask).CopyTo($bytes, 32)
    [BitConverter]::GetBytes([uint16]$Group).CopyTo($bytes, 40)
    return , $bytes
}
function Join-Bytes($Parts) { $all = [Collections.Generic.List[byte]]::new(); foreach ($part in $Parts) { $all.AddRange([byte[]]$part) }; return , $all.ToArray() }

# A hybrid CPU: two performance cores with two threads each, two efficient cores with one.
$hybridBuffer = Join-Bytes @((New-CoreEntry 1 0x3), (New-CoreEntry 1 0xC), (New-CoreEntry 0 0x10), (New-CoreEntry 0 0x20))
$cores = @(ConvertFrom-BenchmarkProcessorBuffer $hybridBuffer)
Check ($cores.Count -eq 4 -and $cores[0].EfficiencyClass -eq 1 -and $cores[2].EfficiencyClass -eq 0 -and $cores[1].Mask -eq 0xC) 'the processor buffer is read core by core'
$topology = Get-BenchmarkTopology $cores
Check ($topology.Hybrid -and $topology.Cores -eq 4 -and $topology.Logical -eq 6 -and $topology.PerformanceMask -eq 0xF) 'a hybrid CPU is recognised and its performance mask holds the highest class'
Check ($topology.Description -eq 'class 1: 2 cores, 4 threads; class 0: 2 cores, 2 threads') 'the topology is described by class'
$flat = Get-BenchmarkTopology @(ConvertFrom-BenchmarkProcessorBuffer (Join-Bytes @((New-CoreEntry 0 0x3), (New-CoreEntry 0 0xC))))
Check (-not $flat.Hybrid -and $flat.Logical -eq 4) 'one class is not hybrid'
Check ((Get-BenchmarkTopology @()).Description -eq 'unknown' -and (Get-BenchmarkTopology @()).Logical -eq 0) 'no cores gives an unknown topology'
Check (@(ConvertFrom-BenchmarkProcessorBuffer ([byte[]]@())).Count -eq 0 -and @(ConvertFrom-BenchmarkProcessorBuffer ([byte[]]@(0, 0, 0, 0, 0, 0, 0, 0))).Count -eq 0) 'an empty or malformed buffer gives no cores'
$grouped = Get-BenchmarkTopology @(ConvertFrom-BenchmarkProcessorBuffer (Join-Bytes @((New-CoreEntry 1 0x1 0), (New-CoreEntry 0 0x1 1))))
Check ($grouped.Groups -eq 2) 'the processor groups are counted'

# The plan: only a hybrid CPU in one group is pinned, and only when asked or on Auto.
$auto = Get-BenchmarkAffinityPlan 'Auto' $topology
Check ($auto.Apply -and $auto.Mask -eq 0xF) 'Auto pins a hybrid CPU to its performance cores'
Check ((Get-BenchmarkAffinityPlan 'PCores' $topology).Apply) 'PCores pins a hybrid CPU'
Check (-not (Get-BenchmarkAffinityPlan 'None' $topology).Apply -and (Get-BenchmarkAffinityPlan 'None' $topology).Reason -eq 'not requested') 'None never pins'
$plain = Get-BenchmarkAffinityPlan 'PCores' $flat
Check (-not $plain.Apply -and $plain.Reason -like '*one kind of core*') 'a CPU with one kind of core is not pinned, and says why'
Check (-not (Get-BenchmarkAffinityPlan 'Auto' $grouped).Apply) 'more than one processor group is not pinned'
Check ((Format-BenchmarkAffinity $auto $true) -eq 'performance cores 0xF' -and (Format-BenchmarkAffinity $auto $false) -eq 'none') 'the affinity is written as what was applied'

# Pinning touches this process and nothing else, and is undone.
$sleeper = Start-Process -FilePath (Get-Process -Id $PID).Path -ArgumentList '-NoProfile', '-Command', 'Start-Sleep -Seconds 60' -PassThru -WindowStyle Hidden
try {
    $own = [Diagnostics.Process]::GetCurrentProcess()
    $ownBefore = [Int64]$own.ProcessorAffinity
    $otherBefore = [Int64]$sleeper.ProcessorAffinity
    $lowest = [UInt64]($ownBefore -band (-$ownBefore))
    $previous = Set-BenchmarkAffinity $lowest
    $own.Refresh()
    Check ([Int64]$own.ProcessorAffinity -eq [Int64]$lowest) 'the affinity of this process is set to the mask'
    $sleeper.Refresh()
    Check ([Int64]$sleeper.ProcessorAffinity -eq $otherBefore) 'the affinity of another process is not touched'
    Restore-BenchmarkAffinity $previous
    $own.Refresh()
    Check ([Int64]$own.ProcessorAffinity -eq $ownBefore) 'the affinity of this process is restored'
} finally {
    if (-not $sleeper.HasExited) { $sleeper.Kill() }
    $sleeper.Dispose()
}

# The build identity of a ninja file.
function New-Block([string]$Target, [string]$Source, [string]$Flags, [string]$Defines, [string]$Config = 'Release', [string]$Out = '') {
    if (-not $Out) { $Out = "$Target.dir/$Config/$([IO.Path]::GetFileName($Source)).obj" }
    return @(
        "build ${Out}: CXX_COMPILER__${Target}_unscanned_$Config S`$:/sdk/src/$Source | dep",
        "  CONFIG = $Config", "  DEFINES = $Defines", "  FLAGS = $Flags", "  INCLUDES = -IS`$:/sdk/include", ''
    )
}
$base = '-march=x86-64-v2 -ffile-prefix-map=S:/one=. -O3 -DNDEBUG -std=c++23 -ffp-model=strict -Werror'
$pch = '-Xclang -include-pch -Xclang S:/one/out/pch/Release/cmake_pch.hxx.pch -Xclang -include -Xclang S:/one/out/pch/Release/cmake_pch.hxx'
$ninja = @(New-Block 'rexapp-objects' 'app/a.cpp' "$base $pch" '-DNOMINMAX -DCMAKE_INTDIR=\"Release\"') +
    @(New-Block 'rexapp-objects-monolithic' 'app/a.cpp' "$base $pch" '-DNOMINMAX -DCMAKE_INTDIR=\"Release\" -DREX_BUILDING_KERNEL') +
    @(New-Block 'rexkernel-objects' 'kernel/k.cpp' "$base $pch" '-DNOMINMAX -DREX_BUILDING_KERNEL') +
    @(New-Block 'rexkernel-objects' 'kernel/k.cpp' '-O0 -g -emit-pch' '' 'Release' 'kernel/Release/cmake_pch.hxx.pch') +
    @(New-Block 'rexkernel-objects' 'kernel/k.cpp' '-O0 -g -D_DEBUG' '-DDEBUGONLY' 'Debug') +
    @(New-Block 'TracyClient' 'tracy/t.cpp' "$base" '-DTRACY_ENABLE')
$identity = Get-BenchmarkBuildIdentity $ninja 'Release'
Check ($identity.Equivalent -and $identity.Problems.Count -eq 0) "a copy that differs only by the macros that make it the owner is equivalent ($($identity.Problems -join '; '))"
Check ($identity.Optimization -eq '-DNDEBUG -ffp-model=strict -march=x86-64-v2 -O3') "the optimisation tokens are the release ones ($($identity.Optimization))"
Check ($identity.Commands -eq 4 -and $identity.Targets -eq 4 -and $identity.Copies -eq 1) 'the precompiled header objects and the other configuration are not counted'
Check ($identity.Instrumentation -eq '') 'the Tracy library switching Tracy on is not instrumentation of the SDK code'

$moved = $ninja -replace 'S:/one', 'D:/another/place'
Check ((Get-BenchmarkBuildIdentity $moved 'Release').FlagsHash -eq $identity.FlagsHash) 'the hash does not depend on the build folder'
$slower = @(New-Block 'rexapp-objects' 'app/a.cpp' ($base -replace '-O3', '-O1') '-DNOMINMAX') + @(New-Block 'rexkernel-objects' 'kernel/k.cpp' $base '')
Check ((Get-BenchmarkBuildIdentity $slower 'Release').FlagsHash -ne $identity.FlagsHash -and (Get-BenchmarkBuildIdentity $slower 'Release').Optimization -like '*-O1*') 'another optimisation level changes the hash and the tokens'

$otherFlags = @(New-Block 'rexapp-objects' 'app/a.cpp' $base '-DNOMINMAX') + @(New-Block 'rexapp-objects-monolithic' 'app/a.cpp' ($base -replace '-O3', '-O1') '-DNOMINMAX -DREX_BUILDING_KERNEL')
$bad = Get-BenchmarkBuildIdentity $otherFlags 'Release'
Check (-not $bad.Equivalent -and $bad.Problems[0] -like '*other flags*') 'a copy compiled with other flags is not equivalent'
$otherDefine = @(New-Block 'rexapp-objects' 'app/a.cpp' $base '-DNOMINMAX') + @(New-Block 'rexapp-objects-monolithic' 'app/a.cpp' $base '-DNOMINMAX -DSOMETHING_ELSE')
Check (-not (Get-BenchmarkBuildIdentity $otherDefine 'Release').Equivalent -and (Get-BenchmarkBuildIdentity $otherDefine 'Release').Problems[0] -like '*SOMETHING_ELSE*') 'a copy with another definition is not equivalent'
$lostDefine = @(New-Block 'rexapp-objects' 'app/a.cpp' $base '-DNOMINMAX -DKEEP_ME') + @(New-Block 'rexapp-objects-monolithic' 'app/a.cpp' $base '-DNOMINMAX')
Check (-not (Get-BenchmarkBuildIdentity $lostDefine 'Release').Equivalent) 'a copy that lost a definition is not equivalent'
$stb = @(New-Block 'rexui-objects' 'ui/d.cpp' $base '') + @(New-Block 'rexui-objects-monolithic' 'ui/d.cpp' $base '-DSTB_IMAGE_STATIC')
Check ((Get-BenchmarkBuildIdentity $stb 'Release').Equivalent) 'the file-local stb_image macro is an allowed difference'
$missing = @(New-Block 'rexapp-objects' 'app/a.cpp' $base '') + @(New-Block 'rexapp-objects' 'app/b.cpp' $base '') + @(New-Block 'rexapp-objects-monolithic' 'app/a.cpp' $base '')
Check (-not (Get-BenchmarkBuildIdentity $missing 'Release').Equivalent -and (Get-BenchmarkBuildIdentity $missing 'Release').Problems[0] -like '*does not compile b.cpp*') 'a copy that does not compile a source of its original is not equivalent'
$orphan = @(New-Block 'rexapp-objects-monolithic' 'app/a.cpp' $base '')
Check (-not (Get-BenchmarkBuildIdentity $orphan 'Release').Equivalent) 'a copy without an original is not equivalent'
$empty = Get-BenchmarkBuildIdentity @() 'Release'
Check (-not $empty.Equivalent -and $empty.Problems[0] -like 'no compile commands*') 'no compile commands is a problem, not a pass'

$copyPch = '-Xclang -include-pch -Xclang D:/elsewhere/copy.dir/Release/cmake_pch.hxx.pch -Xclang -include -Xclang D:/elsewhere/copy.dir/Release/cmake_pch.hxx'
$paths = @(New-Block 'rexapp-objects' 'app/a.cpp' "$base $pch" '-DNOMINMAX') + @(New-Block 'rexapp-objects-monolithic' 'app/a.cpp' ("$base $copyPch" -replace 'S:/one=', 'D:/elsewhere=') '-DNOMINMAX -DREX_BUILDING_KERNEL')
Check ((Get-BenchmarkBuildIdentity $paths 'Release').Equivalent) 'other precompiled header files and another path prefix are not a difference'
$language = @(New-Block 'rexapp-objects' 'app/a.cpp' "$base $pch" '-DNOMINMAX') + @(New-Block 'rexapp-objects-monolithic' 'app/a.cpp' "$base -x c++ $pch" '-DNOMINMAX')
$languageIdentity = Get-BenchmarkBuildIdentity $language 'Release'
Check (-not $languageIdentity.Equivalent -and $languageIdentity.Problems[0] -like '*(+-x +c++)*') "an explicit language flag on the copy is named in the problem ($($languageIdentity.Problems[0]))"
$reordered = @(New-Block 'rexapp-objects' 'app/a.cpp' '-O3 -DNDEBUG -Werror' '') + @(New-Block 'rexapp-objects-monolithic' 'app/a.cpp' '-DNDEBUG -O3 -Werror' '')
Check ((Get-BenchmarkBuildIdentity $reordered 'Release').Problems[0] -like '*same flags in another order*') 'the same flags in another order are reported as such'
$shared = @(New-Block 'rexui-objects' 'ui/d.cpp' $base '') + @(New-Block 'rexui-objects-monolithic' 'ui/d.cpp' $base '-DSTB_IMAGE_STATIC -DREX_BUILDING_KERNEL')
Check ((Get-BenchmarkBuildIdentity $shared 'Release').Equivalent) 'the import macros and the file-local stb_image macro together are equivalent'
$copyScript = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'sdk_internal\monolithic_objects.cmake')
Check ($copyScript -notmatch '(?m)^\s+[A-Z_ ]*\bLANGUAGE\s*[)\s]*$' -and $copyScript -notmatch 'copied_source_properties\s*[^)]*\bLANGUAGE\b') 'the copy does not copy the LANGUAGE of a source'
if ($IsWindows -or $env:OS -eq 'Windows_NT') { Check ((Get-BenchmarkCpuName) -notin 'unknown', '') 'the processor name is read' }

$traced = @(New-Block 'rexbase' 'base/b.cpp' $base '-DTRACY_ENABLE -DREXGLUE_ENABLE_PERF_COUNTERS') + @(New-Block 'rexkernel-objects' 'kernel/k.cpp' "$base -fsanitize=address" '')
$found = Get-BenchmarkBuildIdentity $traced 'Release'
Check ($found.Instrumentation -like '*-DTRACY_ENABLE*' -and $found.Instrumentation -like '*-DREXGLUE_ENABLE_PERF_COUNTERS*' -and $found.Instrumentation -like '*-fsanitize=address*') 'Tracy, perf counters and sanitizers in the SDK code are reported'
$pgo = @(New-Block 'rexgpu-xenos-d3d12' 'gpu/g.cpp' "$base -flto=thin -fprofile-use=S:/repo/patches/pgo/rexgpu-xenos.profdata" '') + @(New-Block 'rexbase' 'base/b.cpp' $base '')
$pgoIdentity = Get-BenchmarkBuildIdentity $pgo 'Release'
Check ($pgoIdentity.Specialized -eq 'rexgpu-xenos-d3d12' -and $pgoIdentity.Optimization -like '*-fprofile-use=rexgpu-xenos.profdata*' -and $pgoIdentity.Optimization -notlike '*S:/*') 'the targets built with LTO or a profile are listed, without the profile path'

# The ninja file is found for either layout.
$tree = Join-Path ([IO.Path]::GetTempPath()) ('crackdown-bench-env-' + [guid]::NewGuid().ToString('N'))
try {
    New-Item -ItemType Directory -Path (Join-Path $tree 'CMakeFiles') | Out-Null
    Check ((Get-BenchmarkNinjaPath $tree 'Release') -eq '') 'a tree without compile commands has no ninja file'
    [IO.File]::WriteAllLines((Join-Path $tree 'build.ninja'), $ninja)
    Check ((Get-BenchmarkNinjaPath $tree 'Release') -eq (Join-Path $tree 'build.ninja')) 'a single-configuration tree uses build.ninja'
    [IO.File]::WriteAllLines((Join-Path $tree 'CMakeFiles\impl-Release.ninja'), $ninja)
    Check ((Get-BenchmarkNinjaPath $tree 'Release') -eq (Join-Path $tree 'CMakeFiles\impl-Release.ninja')) 'a multi-configuration tree uses the file of the configuration'
    Check ((Get-BenchmarkBuildIdentityOfTree $tree 'Release').FlagsHash -eq $identity.FlagsHash -and $null -eq (Get-BenchmarkBuildIdentityOfTree (Join-Path $tree 'none') 'Release')) 'the identity of a tree is read from its file'

    # The record written beside a CSV.
    $csv = Join-Path $tree 'run.csv'
    [IO.File]::WriteAllLines($csv, @('schema,test_case,benchmark,samples,iterations,mean_ns,mean_low_ns,mean_high_ns,config,commit,sdk_version,compiler,os,os_version,arch,cpu,logical_cores,memory_mb,run_utc', '2,"c","b",100,1,10,9,11,Release,abc,0.15.0,clang 22,Windows,10,x86_64,"CPU",8,1,2026-01-01T00:00:00Z'))
    $xml = Join-Path $tree 'run.xml'
    [IO.File]::WriteAllText($xml, "<?xml version=`"1.0`"?>`n<Catch2TestRun name=`"unit_tests.exe`" rng-seed=`"123456`" xml-format-version=`"3`">`n")
    $info = [pscustomobject]@{ Tree = $tree; SdkVersion = '0.15.0'; Commit = ('a' * 40); Series = ('B' * 64) }
    $environment = New-BenchmarkEnvironment $info $topology $auto $true $identity '' 3
    Complete-BenchmarkEnvironment $environment $csv $xml
    $json = ($environment | ConvertTo-Json -Depth 4) | ConvertFrom-Json
    Check ($json.seed -eq '123456' -and $json.samples -eq 100 -and $json.compiler -eq 'clang 22' -and $json.repeat -eq 3) 'the seed, the samples and the compiler come from the XML and the CSV'
    Check ($json.affinity -eq 'performance cores 0xF' -and $json.flags_hash -eq $identity.FlagsHash -and $json.optimization -eq $identity.Optimization -and $json.harness_equivalent -eq $true) 'the affinity and the build identity are in the record'
    Check ($json.patch_fingerprint -eq ('B' * 64) -and $json.sdk_commit -eq ('a' * 40) -and $json.priority -eq 'high' -and $json.finished_utc -and $json.started_utc) 'the SDK, the patch fingerprint, the priority and the times are in the record'
    Check ($json.logical_cores -ge 1 -and "$($json.cpu)" -ne '' -and "$($json.power_plan)" -ne '') 'the machine is in the record'
    Write-BenchmarkEnvironment $environment (Join-Path $tree 'run.csv.environment.json')
    Check ((Get-Content -LiteralPath (Join-Path $tree 'run.csv.environment.json') -Raw -Encoding UTF8 | ConvertFrom-Json).seed -eq '123456') 'the record is written as JSON'
    Set-Content -LiteralPath (Join-Path $tree 'CMakeCache.txt') -Value 'REXTEST_BENCHMARK_HIGH_PRIORITY:BOOL=OFF'
    Check ((New-BenchmarkEnvironment $info $topology $auto $false $null '' 1).priority -eq 'normal') 'a build with the high priority switched off is recorded as normal'
} finally {
    $full = [IO.Path]::GetFullPath($tree)
    if ($full.StartsWith([IO.Path]::GetFullPath([IO.Path]::GetTempPath())) -and $full -like '*crackdown-bench-env-*') { Remove-Item -LiteralPath $full -Recurse -Force -ErrorAction SilentlyContinue }
}

Write-Output "sdk_benchmark_environment tests: $script:checks checks, $script:failures failed"
exit $(if ($script:failures) { 1 } else { 0 })
