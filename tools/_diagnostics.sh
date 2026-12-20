#!/usr/bin/env bash
# Which kind of diagnostic a line of tool output is, when it is one: the counterpart of tools/_diagnostics.ps1.
# A boxed "* WARNING: ... *" line is the banner of a build tool such as wayland-scanner, never compiler output.
# A Catch2 WARN prints "<file>:<line>: warning:" with its text on the next line; a compiler never prints a warning without one.

diagnostic_marker='[Ww][Aa][Rr][Nn][Ii][Nn][Gg](:|[[:space:]]+[A-Za-z]+[0-9]+:)'
diagnostic_catch2='^[^[:space:]].*(\([0-9]+\)|:[0-9]+): warning:[[:space:]]*$'
diagnostic_notice='^[*][[:space:]]+WARNING:.*[*]$'
diagnostic_linker='[Ww]arning:?[[:space:]]+LNK[0-9]+|LNK[0-9]{4}.*[Ww]arning|^(lld-link|ld\.lld|ld|/usr/bin/ld|collect2|link)(\.exe)?[^:]*: warning'

# diagnostic_kind <line> [phase]: sets diagnostic_result to compiler, linker, benchmark or runtime, empty for a line that is no
# diagnostic. A variable and not output, because it runs for every line of a long log.
diagnostic_kind() {
    local line=$1 phase=${2:-Compile}
    diagnostic_result=''
    [[ $line =~ $diagnostic_marker ]] || return 0
    [[ $line =~ $diagnostic_notice ]] && return 0
    if [[ $line =~ $diagnostic_catch2 ]]; then
        if [[ $phase == Benchmark ]]; then diagnostic_result=benchmark; else diagnostic_result=runtime; fi
    elif [[ $line =~ $diagnostic_linker ]]; then diagnostic_result=linker
    elif [[ $phase == Benchmark ]]; then diagnostic_result=benchmark
    elif [[ $phase == Tests ]]; then diagnostic_result=runtime
    else diagnostic_result=compiler; fi
}
