# Which kind of diagnostic a line of tool output is, when it is one. Sourced by tools\_validation.ps1 and tools\test.ps1.
# A boxed "* WARNING: ... *" line is the banner of a build tool such as wayland-scanner, never compiler output.
# A Catch2 WARN prints "<file>(<line>): warning:" with its text on the next line; a compiler never prints a warning without one.

$script:DiagnosticMarker = '(?i)\bwarning(:|\s+[A-Za-z]+\d+:)'
$script:DiagnosticCatch2 = '^\S.*(\(\d+\)|:\d+): warning:\s*$'
$script:DiagnosticNotice = '^\*\s+WARNING:.*\*$'
$script:DiagnosticLinker = '(?i)\bwarning:?\s+LNK\d+|\bLNK\d{4}\b.*\bwarning\b|^(lld-link|ld\.lld|ld|/usr/bin/ld|collect2|link)(\.exe)?\b[^:]*: warning\b'

# Phase is the phase of the run the line belongs to (Configure, Compile, Tests or Benchmark); a build has no other.
# Returns compiler, linker, benchmark, runtime, or '' for a line that is no diagnostic.
function Get-DiagnosticKind([string]$Line, [string]$Phase = 'Compile') {
    if ($Line -notmatch $script:DiagnosticMarker -or $Line -match $script:DiagnosticNotice) { return '' }
    if ($Line -match $script:DiagnosticCatch2) { if ($Phase -eq 'Benchmark') { return 'benchmark' } else { return 'runtime' } }
    if ($Line -match $script:DiagnosticLinker) { return 'linker' }
    switch ($Phase) {
        'Benchmark' { return 'benchmark' }
        'Tests' { return 'runtime' }
        default { return 'compiler' }
    }
}
