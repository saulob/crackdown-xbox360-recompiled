# Regression tests for Lote 16: incremental CMake/Ninja builds, PCH reuse/invalidation,
# write-if-changed timestamp preservation, runtime stamp/staging validation, and codegen isolation.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
$script:BuildToolchain = $null
. (Join-Path $PSScriptRoot '..\tools\codegen-inputs.ps1')
. (Join-Path $PSScriptRoot '..\tools\rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot '..\tools\_test_runner.ps1')

$failures = 0
$checks = 0

function Check([bool]$condition, [string]$what) {
    $script:checks++
    if (-not $condition) {
        $script:failures++
        Write-Output "FAIL $what"
    }
}

function Write-Utf8([string]$Path, [string]$Text) {
    $parent = Split-Path -Parent $Path
    if ($parent -and -not (Test-Path -LiteralPath $parent -PathType Container)) {
        New-Item -ItemType Directory -Force -Path $parent | Out-Null
    }
    [IO.File]::WriteAllText($Path, $Text, (New-Object Text.UTF8Encoding $false))
}

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot "crackdown-lote16-inc-$PID") $tempRoot $repoRoot
New-Item -ItemType Directory -Force -Path $work | Out-Null

$savedEnv = $null
try {
    # 1. Copy-IfChanged and timestamp preservation
    $srcFile = Join-Path $work 'copy-src.txt'
    $dstFile = Join-Path $work 'copy-dst.txt'
    Write-Utf8 $srcFile "hello world`n"
    Check (Copy-IfChanged $srcFile $dstFile) 'Copy-IfChanged copies new file'
    $t0 = [DateTime]::UtcNow.AddSeconds(-30)
    (Get-Item -LiteralPath $dstFile).LastWriteTimeUtc = $t0
    Check (-not (Copy-IfChanged $srcFile $dstFile)) 'Copy-IfChanged skips identical content'
    Check ((Get-Item -LiteralPath $dstFile).LastWriteTimeUtc -eq $t0) 'Copy-IfChanged preserves timestamp on identical content'
    Write-Utf8 $srcFile "hello world updated`n"
    Check (Copy-IfChanged $srcFile $dstFile) 'Copy-IfChanged updates modified content'
    Check ((Get-Item -LiteralPath $dstFile).LastWriteTimeUtc -gt $t0) 'Copy-IfChanged advances timestamp on modified content'

    # 2. src/embed_files.cmake write-if-changed stability
    $toolchain = Get-BuildToolchain
    $embedIn = Join-Path $work 'icon.svg'
    $embedList = Join-Path $work 'icons.txt'
    $embedOut = Join-Path $work 'icons.cpp'
    Write-Utf8 $embedIn '<svg></svg>'
    Write-Utf8 $embedList ($embedIn.Replace('\', '/'))
    & $toolchain.CMake "-DINPUT_LIST=$embedList" "-DOUTPUT=$embedOut" '-DSYMBOL=kTestIcons' -P (Join-Path $repoRoot 'src\embed_files.cmake')
    Check ($LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $embedOut)) 'embed_files.cmake generates C++ output'
    $embedTime = [DateTime]::UtcNow.AddSeconds(-20)
    (Get-Item -LiteralPath $embedOut).LastWriteTimeUtc = $embedTime
    & $toolchain.CMake "-DINPUT_LIST=$embedList" "-DOUTPUT=$embedOut" '-DSYMBOL=kTestIcons' -P (Join-Path $repoRoot 'src\embed_files.cmake')
    Check ($LASTEXITCODE -eq 0) 'embed_files.cmake second run succeeds'
    Check ((Get-Item -LiteralPath $embedOut).LastWriteTimeUtc -eq $embedTime) 'embed_files.cmake preserves timestamp when output is identical'

    # 3. Synthetic CMake/Ninja incremental build + PCH reuse/invalidation fixture
    $savedEnv = Save-BuildEnvironment
    Import-BuildEnvironment $toolchain
    $synSrc = Assert-SafeIsolatedPath (Join-Path $work 'syn-cmake-src') $work $repoRoot
    $synBld = Assert-SafeIsolatedPath (Join-Path $work 'syn-cmake-bld') $work $repoRoot
    $synNoPchBld = Assert-SafeIsolatedPath (Join-Path $work 'syn-cmake-nopch') $work $repoRoot
    New-Item -ItemType Directory -Force -Path $synSrc | Out-Null

    Write-Utf8 (Join-Path $synSrc 'common_pch.h') "#pragma once`n#include <cstdint>`nconstexpr uint32_t kPchVal = 10u;`n"
    Write-Utf8 (Join-Path $synSrc 'a.cpp') "#include `"common_pch.h`"`nuint32_t FnA() { return kPchVal + 1u; }`n"
    Write-Utf8 (Join-Path $synSrc 'b.cpp') "#include `"common_pch.h`"`nuint32_t FnB() { return kPchVal + 2u; }`n"
    Write-Utf8 (Join-Path $synSrc 'main.cpp') "#include `"common_pch.h`"`nuint32_t FnA(); uint32_t FnB();`nint main() { return (FnA() + FnB() == 23u) ? 0 : 1; }`n"
    Write-Utf8 (Join-Path $synSrc 'CMakeLists.txt') @"
cmake_minimum_required(VERSION 3.25)
project(syn_inc LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
option(CRACKDOWN_ENABLE_PCH "Enable PCH" ON)
add_executable(syn_app main.cpp a.cpp b.cpp)
if(CRACKDOWN_ENABLE_PCH)
    target_precompile_headers(syn_app PRIVATE common_pch.h)
endif()
"@

    $null = & $toolchain.CMake -S $synSrc -B $synBld -G Ninja -DCMAKE_BUILD_TYPE=Release `
        "-DCMAKE_CXX_COMPILER:FILEPATH=$($toolchain.ClangXX)" "-DCMAKE_LINKER:FILEPATH=$($toolchain.LldLink)" `
        "-DCMAKE_MAKE_PROGRAM:FILEPATH=$($toolchain.Ninja)" 2>&1
    Check ($LASTEXITCODE -eq 0) 'synthetic CMake/Ninja configure with PCH succeeds'

    $build1 = (& $toolchain.CMake --build $synBld --parallel 1 2>&1) -join "`n"
    Check ($LASTEXITCODE -eq 0) 'synthetic first build with PCH succeeds'

    # Unchanged second build must do zero work.
    $build2 = (& $toolchain.CMake --build $synBld --parallel 1 2>&1) -join "`n"
    Check ($LASTEXITCODE -eq 0 -and $build2 -match 'ninja: no work to do\.') 'unchanged second build performs no compilation'

    $objA = @(Get-ChildItem -LiteralPath $synBld -Recurse -Filter 'a.cpp.obj' | Select-Object -First 1)
    $objB = @(Get-ChildItem -LiteralPath $synBld -Recurse -Filter 'b.cpp.obj' | Select-Object -First 1)
    $pchFile = @(Get-ChildItem -LiteralPath $synBld -Recurse -Filter '*.pch' | Select-Object -First 1)
    Check ($objA.Count -eq 1 -and $objB.Count -eq 1 -and $pchFile.Count -eq 1) 'first build produced a.cpp.obj, b.cpp.obj, and PCH'

    $aTimeBefore = $objA[0].LastWriteTimeUtc
    $bTimeBefore = $objB[0].LastWriteTimeUtc
    $pchTimeBefore = $pchFile[0].LastWriteTimeUtc

    # Changing unrelated b.cpp must rebuild b.cpp.obj but preserve a.cpp.obj and PCH.
    Start-Sleep -Milliseconds 1100
    Write-Utf8 (Join-Path $synSrc 'b.cpp') "#include `"common_pch.h`"`nuint32_t FnB() { return kPchVal + 3u; }`n"
    $null = & $toolchain.CMake --build $synBld --parallel 1 2>&1
    Check ($LASTEXITCODE -eq 0) 'partial rebuild after b.cpp change succeeds'
    Check ((Get-Item -LiteralPath $objB[0].FullName).LastWriteTimeUtc -gt $bTimeBefore) 'b.cpp.obj rebuilt when b.cpp changed'
    Check ((Get-Item -LiteralPath $objA[0].FullName).LastWriteTimeUtc -eq $aTimeBefore) 'a.cpp.obj preserved when unrelated b.cpp changed'
    Check ((Get-Item -LiteralPath $pchFile[0].FullName).LastWriteTimeUtc -eq $pchTimeBefore) 'PCH preserved when unrelated b.cpp changed'

    # Changing PCH header must invalidate and rebuild PCH and dependent objects.
    Start-Sleep -Milliseconds 1100
    Write-Utf8 (Join-Path $synSrc 'common_pch.h') "#pragma once`n#include <cstdint>`nconstexpr uint32_t kPchVal = 20u;`n"
    $null = & $toolchain.CMake --build $synBld --parallel 1 2>&1
    Check ($LASTEXITCODE -eq 0) 'rebuild after PCH header change succeeds'
    Check ((Get-Item -LiteralPath $pchFile[0].FullName).LastWriteTimeUtc -gt $pchTimeBefore) 'PCH rebuilt when common_pch.h changed'
    Check ((Get-Item -LiteralPath $objA[0].FullName).LastWriteTimeUtc -gt $aTimeBefore) 'dependent a.cpp.obj rebuilt when common_pch.h changed'

    # Building with PCH disabled must also succeed.
    $null = & $toolchain.CMake -S $synSrc -B $synNoPchBld -G Ninja -DCMAKE_BUILD_TYPE=Release -DCRACKDOWN_ENABLE_PCH=OFF `
        "-DCMAKE_CXX_COMPILER:FILEPATH=$($toolchain.ClangXX)" "-DCMAKE_LINKER:FILEPATH=$($toolchain.LldLink)" `
        "-DCMAKE_MAKE_PROGRAM:FILEPATH=$($toolchain.Ninja)" 2>&1
    $null = & $toolchain.CMake --build $synNoPchBld --parallel 1 2>&1
    Check ($LASTEXITCODE -eq 0) 'synthetic build succeeds when CRACKDOWN_ENABLE_PCH=OFF'

    # 3b. Dynamic CRACKDOWN_RUNTIME_FINGERPRINT extraction and automatic CMake reconfiguration
    $fpSrc = Assert-SafeIsolatedPath (Join-Path $work 'syn-fp-src') $work $repoRoot
    $fpBld = Assert-SafeIsolatedPath (Join-Path $work 'syn-fp-bld') $work $repoRoot
    New-Item -ItemType Directory -Force -Path $fpSrc | Out-Null
    $fpStamp = Join-Path $fpSrc 'rexruntime-patch-Release.txt'
    Write-Utf8 $fpStamp "inputs_sha256=1A913E83236BBE99EB7035F3209F33441CC22BB440212AB6F687EF1B6D41E05C`n"
    Write-Utf8 (Join-Path $fpSrc 'fp_main.cpp') "#include <cstdio>`nint OtherFn();`nint main() { std::printf(`"%s`", CRACKDOWN_RUNTIME_FINGERPRINT); return OtherFn() == 7 ? 0 : 1; }`n"
    Write-Utf8 (Join-Path $fpSrc 'other.cpp') "int OtherFn() { return 7; }`n"
    Write-Utf8 (Join-Path $fpSrc 'CMakeLists.txt') @"
cmake_minimum_required(VERSION 3.25)
project(syn_fp LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CRACKDOWN_RUNTIME_FINGERPRINT_VALUE "unknown")
set(_stamp_file "`${CMAKE_CURRENT_SOURCE_DIR}/rexruntime-patch-Release.txt")
if(EXISTS "`${_stamp_file}")
    file(STRINGS "`${_stamp_file}" _lines REGEX "^inputs_sha256=[0-9A-Fa-f]+")
    if(_lines)
        list(GET _lines 0 _first)
        string(REGEX REPLACE "^inputs_sha256=" "" _full "`${_first}")
        string(LENGTH "`${_full}" _len)
        if(_len GREATER_EQUAL 12)
            string(SUBSTRING "`${_full}" 0 12 CRACKDOWN_RUNTIME_FINGERPRINT_VALUE)
        endif()
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "`${_stamp_file}")
endif()
add_library(other_obj OBJECT other.cpp)
add_executable(fp_app fp_main.cpp `$<TARGET_OBJECTS:other_obj>)
target_compile_definitions(fp_app PRIVATE CRACKDOWN_RUNTIME_FINGERPRINT="`${CRACKDOWN_RUNTIME_FINGERPRINT_VALUE}")
"@
    $null = & $toolchain.CMake -S $fpSrc -B $fpBld -G Ninja -DCMAKE_BUILD_TYPE=Release `
        "-DCMAKE_CXX_COMPILER:FILEPATH=$($toolchain.ClangXX)" "-DCMAKE_LINKER:FILEPATH=$($toolchain.LldLink)" `
        "-DCMAKE_MAKE_PROGRAM:FILEPATH=$($toolchain.Ninja)" 2>&1
    $null = & $toolchain.CMake --build $fpBld --parallel 1 2>&1
    Check ($LASTEXITCODE -eq 0) 'dynamic runtime fingerprint fixture builds'
    $fpExe = Join-Path $fpBld 'fp_app.exe'
    $fpOut1 = "$(& $fpExe)".Trim()
    Check ($fpOut1 -ceq '1A913E83236B') "dynamic fingerprint embeds initial stamp identity (got '$fpOut1')"
    $fpNoop = (& $toolchain.CMake --build $fpBld --parallel 1 2>&1) -join "`n"
    Check ($LASTEXITCODE -eq 0 -and $fpNoop -match 'ninja: no work to do\.') 'unchanged runtime stamp triggers zero rebuild'
    $otherObj = @(Get-ChildItem -LiteralPath $fpBld -Recurse -Filter 'other.cpp.obj' | Select-Object -First 1)
    $otherTimeBefore = $otherObj[0].LastWriteTimeUtc
    Start-Sleep -Milliseconds 1100
    Write-Utf8 $fpStamp "inputs_sha256=8904EB0B2505DF4FEC8F6055E2D275A2B7EA9071E1BA09B61B830152EF2E4FBF`n"
    $null = & $toolchain.CMake --build $fpBld --parallel 1 2>&1
    Check ($LASTEXITCODE -eq 0) 'updated runtime stamp triggers automatic CMake reconfigure and rebuild'
    $fpOut2 = "$(& $fpExe)".Trim()
    Check ($fpOut2 -ceq '8904EB0B2505') "updated stamp embeds new fingerprint without stale value (got '$fpOut2')"
    Check ((Get-Item -LiteralPath $otherObj[0].FullName).LastWriteTimeUtc -eq $otherTimeBefore) 'unrelated object preserved when runtime stamp changes'

    $sysInfoText = [IO.File]::ReadAllText((Join-Path $repoRoot 'src\system_info.cpp'))
    Check (-not $sysInfoText.Contains('640AC84F5186')) 'src/system_info.cpp contains no hardcoded stale runtime fingerprint'

    Restore-BuildEnvironment $savedEnv
    $savedEnv = $null

    # 4. Runtime stamp, stock/stale runtime, mixed-config staging, and platform isolation
    $synTree = Assert-SafeIsolatedPath (Join-Path $work 'syn-runtime-tree') $work $repoRoot
    $sdkDir = Join-Path $synTree 'tools\rexglue\win-amd64'
    $patchDir = Join-Path $synTree 'patches\rexglue-sdk'
    $stageDir = Join-Path $synTree 'build-release'
    New-Item -ItemType Directory -Force -Path (Join-Path $sdkDir 'bin'), (Join-Path $sdkDir 'lib'), $patchDir, $stageDir | Out-Null

    Write-Utf8 (Join-Path $sdkDir 'bin\rexruntime.dll') 'PATCHED-RUNTIME-V1'
    Write-Utf8 (Join-Path $sdkDir 'lib\rexruntime.lib') 'PATCHED-LIB-V1'
    Write-Utf8 (Join-Path $sdkDir 'bin\rexgpu-xenos.dll') 'PATCHED-GPU-V1'
    $stockRtHash = Get-TextSha256 'STOCK-RUNTIME'
    $stockLibHash = Get-TextSha256 'STOCK-LIB'
    $stockGpuHash = Get-TextSha256 'STOCK-GPU'
    Write-Utf8 (Join-Path $patchDir 'baseline.env') @"
SDK_VERSION=0.10.0
SDK_TAG=v0.10.0
SDK_COMMIT=f5337cdc947ff6d4c4196737e2c807a48f2a1fc2
SDK_REPO=https://github.com/rexglue/rexglue-sdk.git
SHA256_bin/rexruntime.dll=$stockRtHash
SHA256_lib/rexruntime.lib=$stockLibHash
SHA256_bin/rexgpu-xenos.dll=$stockGpuHash
"@
    Write-Utf8 (Join-Path $patchDir '0001-runtime-fix.windows.patch') "diff --git a/src/runtime.cpp b/src/runtime.cpp`n--- a/src/runtime.cpp`n+++ b/src/runtime.cpp`n"

    $layout = Get-RexglueLayout $synTree 'Release'
    $inputsWin1 = Get-RexglueRuntimeInputs $layout 'patched'
    $fpWin1 = Get-RexglueInputsSha256 $inputsWin1

    # Missing stamp must fail.
    Check (@(Get-RexglueInstallProblems $layout 'patched').Count -gt 0) 'missing runtime stamp is rejected'

    # Valid stamp passes.
    Write-RexglueStamp $layout $inputsWin1
    Check (@(Get-RexglueInstallProblems $layout 'patched').Count -eq 0) 'valid runtime stamp passes'

    # Manually replacing DLL with stale bytes while valid stamp remains must fail.
    Write-Utf8 (Join-Path $sdkDir 'bin\rexruntime.dll') 'STALE-COPIED-DLL'
    Check (@(Get-RexglueInstallProblems $layout 'patched').Count -gt 0) 'stale DLL beside valid stamp is rejected'

    # Replacing DLL with stock release bytes in patched mode must fail.
    Write-Utf8 (Join-Path $sdkDir 'bin\rexruntime.dll') 'STOCK-RUNTIME'
    $pStock = @(Get-RexglueInstallProblems $layout 'patched')
    Check (($pStock -join ' ') -match 'stock release file') 'stock runtime DLL rejected in patched mode'

    # Restore valid patched DLL and test staging + mixed-config rejection.
    Write-Utf8 (Join-Path $sdkDir 'bin\rexruntime.dll') 'PATCHED-RUNTIME-V1'
    Sync-RexglueStaging $layout $stageDir 'Release'
    Check (@(Get-RexglueStagingProblems $layout $stageDir 'Release').Count -eq 0) 'Sync-RexglueStaging produces clean staging'

    # Identical DLL re-sync preserves timestamp.
    $stagedRt = Join-Path $stageDir 'rexruntime.dll'
    $stageT0 = [DateTime]::UtcNow.AddSeconds(-25)
    (Get-Item -LiteralPath $stagedRt).LastWriteTimeUtc = $stageT0
    Sync-RexglueStaging $layout $stageDir 'Release'
    Check ((Get-Item -LiteralPath $stagedRt).LastWriteTimeUtc -eq $stageT0) 'Sync-RexglueStaging preserves timestamp of identical DLL'

    # Mixing RelWithDebInfo DLL into Release staging directory must fail.
    Write-Utf8 (Join-Path $stageDir 'rexruntimerd.dll') 'WRONG-CONFIG'
    $pMixed = @(Get-RexglueStagingProblems $layout $stageDir 'Release')
    Check (($pMixed -join ' ') -match 'mixed configuration') 'mixed Release and RelWithDebInfo DLLs rejected'
    Remove-Item -LiteralPath (Join-Path $stageDir 'rexruntimerd.dll') -Force

    # Linux-only patch must NOT change Windows runtime fingerprint or codegen identity.
    $cgIdBefore = Get-CodegenToolIdentity $synTree
    Check ($cgIdBefore -eq 'stock') 'runtime-only patch keeps codegen identity as stock'
    Write-Utf8 (Join-Path $patchDir '0002-linux-only.linux.patch') "diff --git a/src/vulkan.cpp b/src/vulkan.cpp`n"
    $fpWin2 = Get-RexglueInputsSha256 (Get-RexglueRuntimeInputs $layout 'patched')
    Check ($fpWin2 -ceq $fpWin1) 'Linux-only patch does not invalidate Windows runtime fingerprint'
    Check ((Get-CodegenToolIdentity $synTree) -ceq $cgIdBefore) 'Linux-only patch does not invalidate codegen identity'

    # Codegen template patch MUST invalidate codegen identity.
    Write-Utf8 (Join-Path $patchDir '0003-template-fix.patch') "diff --git a/resources/templates/codegen/pch_h.inja b/resources/templates/codegen/pch_h.inja`n"
    $cgIdTemplate = Get-CodegenToolIdentity $synTree
    Check ($cgIdTemplate -like 'patched-*' -and $cgIdTemplate -cne $cgIdBefore) 'resources/templates/codegen/ patch invalidates codegen identity'

    # Codegen source patch MUST also change codegen identity.
    Write-Utf8 (Join-Path $patchDir '0004-codegen-src.patch') "diff --git a/src/codegen/builder/vector.cpp b/src/codegen/builder/vector.cpp`n"
    $cgIdSrc = Get-CodegenToolIdentity $synTree
    Check ($cgIdSrc -like 'patched-*' -and $cgIdSrc -cne $cgIdTemplate) 'src/codegen/ patch invalidates codegen identity'
    # 5. Modular runtime (v0.12.0 layout): one selector names the stack and its baseline; stamps, stock and stale files,
    #    versions, headers and staging are all verified against the module inventory.
    $modTree = Assert-SafeIsolatedPath (Join-Path $work 'syn-modular-tree') $work $repoRoot
    $modSdk = Join-Path $modTree 'tools\rexglue\win-amd64'
    $modPatches = Join-Path $modTree 'patches\rexglue-sdk-v0.12'
    $legacyPatches = Join-Path $modTree 'patches\rexglue-sdk'
    $modStage = Join-Path $modTree 'build-release'
    New-Item -ItemType Directory -Force -Path (Join-Path $modSdk 'bin'), (Join-Path $modSdk 'lib\cmake\rexglue'), (Join-Path $modSdk 'include\rex'), $modPatches, $legacyPatches, $modStage | Out-Null
    $modFiles = [ordered]@{
        'bin/rexbase.dll' = 'PATCHED-BASE'; 'bin/rexkernel.dll' = 'PATCHED-KERNEL'; 'bin/SDL3.dll' = 'STOCK-SDL3'
        'lib/rexbase.lib' = 'BASE-IMPLIB'; 'lib/rexxenos.lib' = 'XENOS-STATIC'
    }
    $baselineLines = New-Object System.Collections.Generic.List[string]
    foreach ($line in 'SDK_VERSION=0.12.0', 'SDK_TAG=v0.12.0', 'SDK_COMMIT=80d48f47ea2e68a5edcc8aec8ba758d8de07fefe',
        'SDK_REPO=https://github.com/rexglue/rexglue-sdk.git', 'SDK_RUNTIME_LAYOUT=modular',
        'SDK_WINDOWS_MODULES=rexbase,rexkernel,SDL3,TracyClient', 'SDK_WINDOWS_IMPORT_LIBS=rexbase',
        'SDK_WINDOWS_STATIC_LIBS=rexxenos', 'SDK_WINDOWS_PATCHED_MODULES=rexbase,rexkernel', 'SDK_RELEASE_OMITS=TracyClient') {
        $baselineLines.Add($line)
    }
    foreach ($leaf in $modFiles.Keys) {
        Write-Utf8 (Join-Path $modSdk $leaf.Replace('/', '\')) $modFiles[$leaf]
        $stock = if ($leaf -eq 'bin/SDL3.dll') { $modFiles[$leaf] } else { "STOCK-$leaf" }
        $baselineLines.Add("SHA256_$leaf=$(Get-TextSha256 $stock)")
    }
    Write-Utf8 (Join-Path $modPatches 'baseline.env') (($baselineLines -join "`n") + "`n")
    Write-Utf8 (Join-Path $modSdk 'lib\cmake\rexglue\rexglueConfigVersion.cmake') "set(PACKAGE_VERSION `"0.12.0`")`n"
    Write-Utf8 (Join-Path $modSdk 'lib\cmake\rexglue\rexglueConfig.cmake') "set(REXGLUE_VERSION_STRING `"0.12.0`")`n"
    Write-Utf8 (Join-Path $modSdk 'include\rex\version.h') "#define REXGLUE_VERSION_STRING `"0.12.0`"`n"
    Write-Utf8 (Join-Path $modSdk 'include\rex\foo.h') "// patched header`n"
    Write-Utf8 (Join-Path $modPatches '0001-kernel-fix.windows.patch') "diff --git a/src/kernel/x.cpp b/src/kernel/x.cpp`n--- a/src/kernel/x.cpp`n+++ b/src/kernel/x.cpp`ndiff --git a/include/rex/foo.h b/include/rex/foo.h`n"
    Write-Utf8 (Join-Path $legacyPatches 'baseline.env') "SDK_VERSION=0.10.0`nSDK_TAG=v0.10.0`nSDK_COMMIT=f5337cdc947ff6d4c4196737e2c807a48f2a1fc2`nSDK_REPO=x`n"
    Write-Utf8 (Join-Path $modTree 'patches\rexglue-sdk-stack.env') "ACTIVE_SDK_STACK=rexglue-sdk-v0.12`n"

    Check ((Get-RexglueStackName $modTree) -eq 'rexglue-sdk-v0.12') 'one selector names the active patch stack'
    $mod = Get-RexglueLayout $modTree 'Release'
    Check ($mod.Modular -and $mod.StackName -eq 'rexglue-sdk-v0.12' -and $mod.Baseline['SDK_VERSION'] -eq '0.12.0') 'the selected stack supplies its own baseline'
    $modLeaves = @(Get-RexglueManagedFiles $mod | ForEach-Object { $_.Leaf })
    Check (($modLeaves -join ',') -ceq 'bin/rexbase.dll,bin/rexkernel.dll,bin/SDL3.dll,lib/rexbase.lib,lib/rexxenos.lib') 'Release inventory is the declared modules without the omitted Tracy client'
    Check (@(Get-RexglueStagedNames 'Debug' $mod) -contains 'TracyClientd.dll' -and @(Get-RexglueStagedNames 'Release' $mod) -notcontains 'TracyClient.dll') 'Tracy client is staged for Debug only'
    Check ((@(Get-RexglueHeaderLeaves $mod) -join ',') -ceq 'include/rex/foo.h') 'headers changed by the patches are tracked'

    $modProblems = @(Get-RexglueInstallProblems $mod 'patched')
    Check (($modProblems -join ' ') -match 'not built yet') 'a stack without a stamp is reported as not built yet, never as current'
    $modInputs = Get-RexglueRuntimeInputs $mod 'patched'
    Check ($modInputs.Contains('layout.files') -and $modInputs.Contains('patch.manifest') -and $modInputs['layout.headers'] -eq 'include/rex/foo.h') 'stamp inputs carry the module list, the patch manifest and the headers'
    Write-RexglueStamp $mod $modInputs
    Check (@(Get-RexglueInstallProblems $mod 'patched').Count -eq 0) 'a patched modular runtime with a valid stamp passes'
    Check ((Get-Content -LiteralPath $mod.StampFile | Where-Object { $_ -like 'file *' }).Count -eq $modLeaves.Count) 'the stamp holds a hash for every module file'

    Write-Utf8 (Join-Path $modSdk 'bin\rexkernel.dll') 'MODIFIED-AFTER-INSTALL'
    Check ((@(Get-RexglueInstallProblems $mod 'patched') -join ' ') -match 'rexkernel.dll was replaced or modified') 'a module changed after install is rejected'
    Write-Utf8 (Join-Path $modSdk 'bin\rexkernel.dll') 'PATCHED-KERNEL'
    Remove-Item -LiteralPath (Join-Path $modSdk 'bin\SDL3.dll') -Force
    Check ((@(Get-RexglueInstallProblems $mod 'patched') -join ' ') -match 'missing: bin\\SDL3.dll') 'a missing modular library is rejected'
    Write-Utf8 (Join-Path $modSdk 'bin\SDL3.dll') 'STOCK-SDL3'

    Write-Utf8 (Join-Path $modSdk 'bin\rexbase.dll') 'STOCK-bin/rexbase.dll'
    Check ((@(Get-RexglueInstallProblems $mod 'patched') -join ' ') -match 'rexbase.dll is the stock release file') 'a stock module is rejected where the patches change it'
    Write-Utf8 (Join-Path $modSdk 'bin\rexbase.dll') 'PATCHED-BASE'

    Write-Utf8 (Join-Path $modSdk 'include\rex\foo.h') "// other header`n"
    Check ((@(Get-RexglueInstallProblems $mod 'patched') -join ' ') -match 'header include\\rex\\foo.h does not match') 'a header that is not the patched build is rejected'
    Write-Utf8 (Join-Path $modSdk 'include\rex\foo.h') "// patched header`n"
    Write-Utf8 (Join-Path $modSdk 'include\rex\version.h') "#define REXGLUE_VERSION_STRING `"0.11.0`"`n"
    Check ((@(Get-RexglueInstallProblems $mod 'patched') -join ' ') -match 'mixed ReXGlue versions') 'headers of another SDK version are rejected'
    Write-Utf8 (Join-Path $modSdk 'lib\cmake\rexglue\rexglueConfigVersion.cmake') "set(PACKAGE_VERSION `"0.10.0`")`n"
    Write-Utf8 (Join-Path $modSdk 'lib\cmake\rexglue\rexglueConfig.cmake') "set(REXGLUE_VERSION_STRING `"0.10.0`")`n"
    Write-Utf8 (Join-Path $modSdk 'include\rex\version.h') "#define REXGLUE_VERSION_STRING `"0.10.0`"`n"
    Check ((@(Get-RexglueInstallProblems $mod 'patched') -join ' ') -match 'wrong ReXGlue baseline') 'an SDK of another version than the baseline is rejected'
    Write-Utf8 (Join-Path $modSdk 'lib\cmake\rexglue\rexglueConfigVersion.cmake') "set(PACKAGE_VERSION `"0.12.0`")`n"
    Write-Utf8 (Join-Path $modSdk 'lib\cmake\rexglue\rexglueConfig.cmake') "set(REXGLUE_VERSION_STRING `"0.12.0`")`n"
    Write-Utf8 (Join-Path $modSdk 'include\rex\version.h') "#define REXGLUE_VERSION_STRING `"0.12.0`"`n"
    Check (@(Get-RexglueInstallProblems $mod 'patched').Count -eq 0) 'the runtime passes again once files and versions are restored'

    $stampText = [IO.File]::ReadAllText($mod.StampFile)
    [IO.File]::AppendAllText($mod.StampFile, "garbage line`n")
    Check ((@(Get-RexglueInstallProblems $mod 'patched') -join ' ') -match 'stamp is invalid|rexruntime-patch.txt is invalid') 'a stamp with an unrecognized line is rejected'
    [IO.File]::WriteAllText($mod.StampFile, $stampText.Replace('input mode=patched', 'input mode=stock'))
    Check ((@(Get-RexglueInstallProblems $mod 'patched') -join ' ') -match 'inputs_sha256 does not match') 'a stamp whose input lines were edited is rejected'
    [IO.File]::WriteAllText($mod.StampFile, $stampText + "file $('A' * 64)  bin/extra.dll`n")
    Check ((@(Get-RexglueInstallProblems $mod 'patched') -join ' ') -match 'bin/extra.dll, which is not part') 'a stamp that lists files outside the inventory is rejected'
    [IO.File]::WriteAllText($mod.StampFile, $stampText)
    Write-Utf8 (Join-Path $modPatches '0002-more.windows.patch') "diff --git a/src/base/y.cpp b/src/base/y.cpp`n"
    Check ((@(Get-RexglueInstallProblems $mod 'patched') -join ' ') -match 'built from other inputs') 'a stamp from other patches is stale'
    Remove-Item -LiteralPath (Join-Path $modPatches '0002-more.windows.patch') -Force
    Check (@(Get-RexglueInstallProblems $mod 'patched').Count -eq 0) 'the stamp is current again with the same patches'

    New-Item -ItemType Directory -Force -Path $modStage | Out-Null
    foreach ($name in @(Get-RexglueStagedNames 'Release' $mod)) { Copy-Item -LiteralPath (Join-Path $modSdk "bin\$name") -Destination $modStage -Force }
    Check (@(Get-RexglueStagingProblems $mod $modStage 'Release').Count -eq 0) 'the staged modular libraries match the installed ones'
    Write-Utf8 (Join-Path $modStage 'rexbased.dll') 'DEBUG-BASE'
    Check ((@(Get-RexglueStagingProblems $mod $modStage 'Release') -join ' ') -match 'mixed configuration') 'a Debug module next to Release modules is rejected'
    Remove-Item -LiteralPath (Join-Path $modStage 'rexbased.dll') -Force
    Remove-Item -LiteralPath (Join-Path $modStage 'rexkernel.dll') -Force
    Check ((@(Get-RexglueStagingProblems $mod $modStage 'Release') -join ' ') -match 'rexkernel.dll is not next to crackdown.exe') 'a missing staged module is rejected'

    $stockMod = [IO.File]::ReadAllText((Join-Path $modPatches 'baseline.env'))
    Write-Utf8 (Join-Path $modPatches 'baseline.env') (($stockMod -split "`n" | Where-Object { $_ -notlike 'SHA256_lib/rexxenos.lib=*' }) -join "`n")
    $threw = $false
    try { $null = Get-RexglueInstallProblems (Get-RexglueLayout $modTree 'Release') 'patched' } catch { $threw = ($_.Exception.Message -match 'has no SHA256_lib/rexxenos.lib') }
    Check $threw 'a baseline without the stock hash of a managed file is refused'
    Write-Utf8 (Join-Path $modPatches 'baseline.env') $stockMod

    Write-Utf8 (Join-Path $modTree 'patches\rexglue-sdk-stack.env') "ACTIVE_SDK_STACK=rexglue-sdk`n"
    $rolled = Get-RexglueLayout $modTree 'Release'
    Check ((Get-RexglueStackName $modTree) -eq 'rexglue-sdk' -and -not $rolled.Modular -and $rolled.Baseline['SDK_VERSION'] -eq '0.10.0') 'flipping the one selector rolls back to the v0.10.0 stack and baseline'
    Check ((@(Get-RexglueManagedFiles $rolled | ForEach-Object { $_.Leaf }) -join ',') -ceq 'bin/rexruntime.dll,lib/rexruntime.lib,bin/rexgpu-xenos.dll') 'the rolled back stack keeps the two-library layout'
    Write-Utf8 (Join-Path $modTree 'patches\rexglue-sdk-stack.env') "ACTIVE_SDK_STACK=rexglue-sdk-v9.9`n"
    $threw = $false
    try { $null = Get-RexglueStackName $modTree } catch { $threw = $true }
    Check $threw 'a selector that names a stack without a baseline is refused'
} finally {
    if ($null -ne $savedEnv) { Restore-BuildEnvironment $savedEnv }
    $safeClean = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
    if (Test-Path -LiteralPath $safeClean) {
        Remove-Item -LiteralPath $safeClean -Recurse -Force
    }
}

if ($failures -gt 0) {
    Write-Output "lote16_incremental_build_tests: FAILED ($checks checks, $failures failed)"
    exit 1
}
Write-Output "lote16_incremental_build_tests: passed ($checks checks)"
exit 0
