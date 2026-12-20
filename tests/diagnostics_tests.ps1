# Tests of tools\_diagnostics.ps1: the kind of diagnostic a line of output is.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\tools\_diagnostics.ps1')

$failures = 0
$checks = 0
function Check([bool]$Condition, [string]$Name) {
    $script:checks++
    if (-not $Condition) { $script:failures++; Write-Host "FAIL $Name" }
}
function Kind([string]$Line, [string]$Phase = 'Compile') { return Get-DiagnosticKind $Line $Phase }

Check ((Kind 'src/a.cpp:12:5: warning: unused variable [-Wunused-variable]') -eq 'compiler') 'a clang warning is a compiler warning'
Check ((Kind 'S:\sdk\src\a.cpp(12,5): warning: unused variable') -eq 'compiler') 'a clang-cl warning is a compiler warning'
Check ((Kind 'a.cpp(12): warning C4100: unreferenced parameter') -eq 'compiler') 'an MSVC warning is a compiler warning'
Check ((Kind 'clang: warning: argument unused during compilation: -fprofile-use') -eq 'compiler') 'a driver warning is a compiler warning'
Check ((Kind 'lld-link: warning: locally defined symbol imported: x [LNK4217]') -eq 'linker') 'an lld-link warning is a linker warning'
Check ((Kind 'a.obj : warning LNK4217: symbol imported in b.obj') -eq 'linker') 'a link.exe warning is a linker warning'
Check ((Kind 'ld.lld: warning: duplicate symbol') -eq 'linker') 'an ld.lld warning is a linker warning'
Check ((Kind '/usr/bin/ld: warning: x.o: missing .note.GNU-stack section') -eq 'linker') 'a GNU ld warning is a linker warning'
Check ((Kind 'warning: LNK4099: PDB not found') -eq 'linker') 'a bare LNK number marks a linker warning'

$catch2Windows = 'tests\unit\gpu\spirv_translation_benchmark_test.cpp(63): warning:'
$catch2Linux = 'tests/unit/gpu/spirv_translation_benchmark_test.cpp:63: warning:'
Check ((Kind $catch2Windows 'Benchmark') -eq 'benchmark') 'a Catch2 message during the benchmarks is a benchmark diagnostic'
Check ((Kind $catch2Linux 'Benchmark') -eq 'benchmark') 'the Linux form of it too'
Check ((Kind $catch2Windows 'Tests') -eq 'runtime') 'a Catch2 message of a running test is a runtime diagnostic'
Check ((Kind $catch2Windows 'Compile') -eq 'runtime') 'a Catch2 message is never a compiler warning, whatever phase the run was in'
$banner = '* WARNING: XML failed validation against built-in DTD *'
Check ((Kind $banner) -eq '' -and (Kind $banner 'Tests') -eq '') 'the boxed banner of wayland-scanner is no compiler warning'
Check ((Kind 'src/WARNING: x.cpp:1:1: warning: unused') -eq 'compiler') 'a real warning that mentions WARNING stays a compiler warning'
Check ((Kind 'a.cpp:3:1: warning: x' 'Benchmark') -eq 'benchmark') 'text of another program during the benchmarks is not a compiler warning'
Check ((Kind 'sdk: warning: texture cache is cold' 'Tests') -eq 'runtime') 'a warning printed by a running test is a runtime diagnostic'
Check ((Kind 'lld-link: warning: x [LNK4217]' 'Tests') -eq 'linker') 'a linker warning stays one in any phase'

Check ((Kind '  old: PS FSI generic, 4 tfetch and 32 ALU: 32714 words, 163 calls' 'Benchmark') -eq '') 'the text under a Catch2 message is no diagnostic'
Check ((Kind 'Building CXX object warning_helper.cpp.obj') -eq '') 'a file named after warnings is no diagnostic'
Check ((Kind 'Warnings are errors in this build') -eq '') 'prose is no diagnostic'
Check ((Kind '[1/9] Linking CXX executable x.exe') -eq '') 'an ordinary build line is no diagnostic'
Check ((Kind '') -eq '') 'an empty line is no diagnostic'

if ($failures) { Write-Host "diagnostics tests: $checks checks, $failures failed"; exit 1 }
Write-Host "diagnostics tests: $checks checks, 0 failed"
