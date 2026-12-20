#!/usr/bin/env bash
# The compact run of tools/test.sh, sourced by it: the Linux counterpart of tools/_validation.ps1, ported from the validation
# framework of Dragon's Crown Pro PC. A numbered folder under out/logs/validation, the script and every test group writing
# their own log as they run, one progress area, and summary.txt and summary.json (copied to latest/).

# shellcheck source=_diagnostics.sh
. "${BASH_SOURCE[0]%/*}/_diagnostics.sh"

# Fields: name|status|seconds|detail|stage|log|parent
validation_results=()
validation_dir='' validation_latest='' validation_title='' validation_command='' validation_root_dir=''
validation_closed=1 validation_verbose=0 validation_began=0 validation_sent=0 validation_drawn=0 validation_drawn_at=-1
validation_current='' validation_pid='' validation_log='' validation_stage='' validation_step_begin=0
validation_phase=Prepare validation_activity='' validation_running='' validation_running_set=() validation_ninja='' validation_ninja_done=0 validation_ninja_total=0
validation_sub_plan=0 validation_sub_done=0 validation_diag_compiler=0 validation_diag_linker=0 validation_diag_benchmark=0 validation_diag_runtime=0
validation_last_heartbeat=0 validation_alerts=0
validation_meta=() validation_facts=() validation_notes=()
validation_secrets=()

# validation_start <title> <command> [log root]. Progress goes to descriptor 3, the caller's own output.
validation_start() {
    local logs=${3:-${CRACKDOWN_VALIDATION_ROOT:-${root:?}/out/logs/validation}} last=0 entry number name
    mkdir -p "$logs/latest"
    for entry in "$logs"/run_*; do
        number=${entry##*/run_}
        [[ $number =~ ^[0-9]+$ ]] && ((10#$number > last)) && last=$((10#$number))
    done
    while :; do
        last=$((last + 1))
        validation_dir=$(printf '%s/run_%03d' "$logs" "$last")
        mkdir "$validation_dir" 2>/dev/null && break
        [[ -d $validation_dir ]] || return 1
    done
    mkdir "$validation_dir/suites"
    validation_latest=$logs/latest validation_title=$1 validation_command=$2 validation_root_dir=$logs
    validation_began=$SECONDS validation_drawn=0 validation_closed=0 validation_results=() validation_stage=''
    validation_meta=() validation_facts=() validation_notes=()
    validation_diag_compiler=0 validation_diag_linker=0 validation_diag_benchmark=0 validation_diag_runtime=0
    validation_artifacts=() validation_skipped=() validation_commands=()
    validation_share=$validation_dir/crackdown-validation.zip validation_share_state=pending validation_share_error=''
    validation_secrets=()
    for name in $(compgen -e); do
        [[ ${name^^} =~ PASSWORD|PASSWD|SECRET|TOKEN|STOREPASS|KEYPASS|API_KEY ]] || continue
        entry=${!name}
        # A value that is part of the replacement would be replaced forever.
        ((${#entry} < 3)) || [[ '***' == *"$entry"* ]] || validation_secrets+=("$entry")
    done
    exec 3>&1
    printf '%s | %s | started %s\n' "$1" "$2" "$(date '+%F %T %z')" >"$validation_dir/validation.log"
    printf '%s - logs: %s\n' "$1" "$validation_dir" >&3
    validation_write RUNNING
}

validation_redact() {
    local line secret
    while IFS= read -r line || [[ -n $line ]]; do
        for secret in ${validation_secrets[@]+"${validation_secrets[@]}"}; do line=${line//"$secret"/***}; done
        printf '%s\n' "$line"
    done | sed -u -E 's/([A-Za-z0-9_]*(password|passwd|secret|token|storepass|keypass)[A-Za-z0-9_]*["'\'']?[[:space:]]*[=:][[:space:]]*)("[^"]*"|'\''[^'\'']*'\''|[^[:space:],;]+)/\1***/Ig'
}

validation_is_terminal() {
    case ${CRACKDOWN_PROGRESS:-} in 1) return 0 ;; 0) return 1 ;; esac
    [[ ${TERM:-} != dumb && -t 3 ]]
}

validation_color() { [[ -z ${NO_COLOR:-} ]]; }

validation_time() {
    if (($1 >= 3600)); then printf '%d:%02d:%02d' $(($1 / 3600)) $(($1 % 3600 / 60)) $(($1 % 60))
    else printf '%02d:%02d' $(($1 / 60)) $(($1 % 60)); fi
}

# 61 -> 1m 01s, 5 -> 5s
validation_span() {
    local s=$1
    if ((s >= 3600)); then printf '%dh %02dm %02ds' $((s / 3600)) $((s % 3600 / 60)) $((s % 60))
    elif ((s >= 60)); then printf '%dm %02ds' $((s / 60)) $((s % 60))
    else printf '%ds' "$s"; fi
}

# Results that are counted: every test group, and a step unless its own groups already tell how it went.
validation_units() {
    local entry name status seconds detail stage log parent other o_status o_parent rest children bad
    for entry in ${validation_results[@]+"${validation_results[@]}"}; do
        IFS='|' read -r name status seconds detail stage log parent <<<"$entry"
        if [[ -n $parent ]]; then echo "$entry"; continue; fi
        children=0 bad=0
        for other in "${validation_results[@]}"; do
            IFS='|' read -r rest o_status rest rest rest rest o_parent <<<"$other"
            [[ $o_parent == "$name" ]] || continue
            children=1
            case $o_status in failed|crashed|timeout|interrupted) bad=1 ;; esac
        done
        if ((!children)) || { [[ $status != passed && $status != cached ]] && ((!bad)); }; then echo "$entry"; fi
    done
}

# The groups when there are any, else the steps.
validation_counted() {
    local units groups
    units=$(validation_units)
    groups=$(awk -F'|' 'NF >= 7 && $7 != ""' <<<"$units")
    if [[ -n $groups ]]; then printf '%s\n' "$groups"; else printf '%s\n' "$units"; fi
}

# validation_count <units> <statuses>
validation_count() {
    local name status rest total=0 wanted=" $2 "
    while IFS='|' read -r name status rest; do
        [[ -n $status && $wanted == *" $status "* ]] && total=$((total + 1))
    done <<<"$1"
    echo "$total"
}

validation_completed() {
    local entry total=0
    for entry in ${validation_results[@]+"${validation_results[@]}"}; do
        [[ ${entry##*|} != '' ]] || total=$((total + 1))
    done
    echo "$total"
}

validation_percent() {
    local percent=0
    if [[ $validation_phase == Benchmark ]] && ((validation_sub_plan <= 0)); then echo -1; return; fi
    if ((validation_sub_plan > 0)); then percent=$((validation_sub_done * 100 / validation_sub_plan))
    elif ((validation_ninja_total > 0)); then percent=$((validation_ninja_done * 100 / validation_ninja_total))
    fi
    ((percent <= 100)) || percent=100
    ((validation_closed)) || ((percent < 100)) || percent=99
    echo "$percent"
}

# The ETA of a run whose groups are not timed beforehand: what is left at the pace so far.
validation_eta() {
    local left
    if ((validation_sub_plan > 0 && validation_sub_done > 0)); then
        left=$(((validation_sub_plan - validation_sub_done) * (SECONDS - validation_exec_begin) / validation_sub_done))
        printf '~%s (low confidence)|~%s' "$(validation_span "$left")" "$(date -d "+${left} seconds" '+%H:%M' 2>/dev/null || echo '--:--')"
    else printf 'calculating|--:--'; fi
}
validation_exec_begin=0 validation_bench_known=0

validation_progress_lines() {
    local percent fill bar rest units pass cached fail skipped blocked running='' detail='' phase=$validation_phase eta finish time_line
    local percent_text
    percent=$(validation_percent)
    fill=$((percent > 0 ? percent * 30 / 100 : 0))
    if ((percent < 0)); then percent_text=' --'; else printf -v percent_text '%3d' "$percent"; fi
    printf -v bar '%*s' "$fill" ''
    printf -v rest '%*s' $((30 - fill)) ''
    if ((validation_sub_plan > 0)); then detail=" $validation_sub_done/$validation_sub_plan $([[ $validation_phase == Benchmark ]] && echo benchmarks || echo groups)"
    elif [[ -n $validation_ninja ]]; then detail=" $validation_ninja"; fi
    if [[ -n $validation_current ]]; then
        if [[ $validation_phase == Tests ]]; then
            if [[ -n $validation_running ]]; then running="Running: $validation_running"
            elif ((validation_sub_done >= validation_sub_plan)); then running='Finishing: report'
            else running='Running: starting the next group'; fi
        else running="$validation_phase: ${validation_activity:-preparing the build}"; fi
    else phase=Done; fi
    units=$(validation_counted)
    pass=$(validation_count "$units" passed)
    cached=$(validation_count "$units" cached)
    fail=$(validation_count "$units" 'failed crashed timeout interrupted')
    skipped=$(validation_count "$units" 'skipped')
    blocked=$(validation_count "$units" blocked)
    IFS='|' read -r eta finish <<<"$(validation_eta)"
    printf '%-9s [%s%s] %s%%%s\n' "$phase" "${bar// /=}" "${rest// /-}" "$percent_text" "$detail"
    printf '%s\n' "$running"
    local diagnostics extra=''
    diagnostics=$((validation_diag_benchmark + validation_diag_runtime))
    ((diagnostics == 0)) || extra=" | Diagnostics $diagnostics"
    local cached_text=''
    ((cached == 0)) || cached_text=" (+$cached CACHED)"
    printf 'PASS %d%s | FAIL %d | SKIPPED %d | BLOCKED %d | Warnings %d%s\n' "$pass" "$cached_text" "$fail" "$skipped" "$blocked" "$((validation_diag_compiler + validation_diag_linker))" "$extra"
    [[ $validation_phase != Benchmark || $eta != calculating ]] || eta=unknown
    printf 'Elapsed %s | ETA %s | Finish %s\n' "$(validation_time $((SECONDS - validation_began)))" "$eta" "$finish"
}

validation_draw() {
    ((!validation_verbose)) && validation_is_terminal || return 0
    local line width=${COLUMNS:-120} n=0 text
    ((width > 20)) || width=20
    ((!validation_drawn)) || printf '\033[%dA\r' "$validation_drawn" >&3
    while IFS= read -r line; do
        n=$((n + 1))
        text=$line
        ((${#text} <= width - 1)) || text="${text:0:width-4}..."
        if validation_color; then
            case $n in
                1) text=$'\033[36m'"$text"$'\033[0m' ;;
                3) text=${text//PASS/$'\033[32mPASS'$'\033[0m'}; text=${text//SKIPPED/$'\033[33mSKIPPED'$'\033[0m'} ;;
                4) text=$'\033[90m'"$text"$'\033[0m' ;;
            esac
        fi
        printf '\033[2K%s\n' "$text" >&3
    done < <(validation_progress_lines)
    validation_drawn=$n
}

# A line above the area, so a failure is seen when it happens.
validation_alert() {
    if validation_is_terminal && ((!validation_verbose)); then
        ((!validation_drawn)) || printf '\033[%dA\r\033[0J' "$validation_drawn" >&3
        validation_drawn=0
        printf '%s\n' "$1" >&3
        validation_draw
    else
        printf '%s\n' "$1" >&3
    fi
}

validation_heartbeat() {
    validation_is_terminal && return 0
    ((SECONDS - validation_last_heartbeat >= 30)) || return 0
    validation_last_heartbeat=$SECONDS
    local lines
    mapfile -t lines < <(validation_progress_lines)
    printf '   %s | %s | %s\n' "${lines[0]//  / }" "${lines[1]}" "${lines[3]}" >&3
}

validation_fact() { validation_facts+=("$1=$2"); }
validation_fact_value() {
    local entry
    for entry in ${validation_facts[@]+"${validation_facts[@]}"}; do
        [[ $entry == "$1="* ]] && { printf '%s' "${entry#*=}"; return 0; }
    done
    return 1
}

# Several groups can run at once: the first by name and how many more.
validation_running_text() {
    local count=${#validation_running_set[@]}
    if ((count == 0)); then validation_running=''
    elif ((count == 1)); then validation_running=${validation_running_set[0]}
    else validation_running="${validation_running_set[0]} +$((count - 1)) ($count running)"; fi
}

validation_running_forget() {
    local kept=() entry
    for entry in ${validation_running_set[@]+"${validation_running_set[@]}"}; do [[ $entry == "$1" ]] || kept+=("$entry"); done
    validation_running_set=(${kept[@]+"${kept[@]}"})
    validation_running_text
}

# A marker of a child test run: @@crackdown-result|platform|status|seconds|name|log|detail.
validation_marker() {
    local line=$1 kind platform status seconds name log detail word
    IFS='|' read -r kind platform status seconds name log detail <<<"$line"
    case $kind in
        @@crackdown-plan) validation_sub_plan=$platform validation_phase=Tests validation_ninja='' validation_ninja_total=0
            validation_exec_begin=$SECONDS ;;
        @@crackdown-running)
            validation_running_set+=("$platform")
            validation_running_text ;;
        @@crackdown-bench) validation_sub_plan=$platform validation_sub_done=0 validation_exec_begin=$SECONDS validation_bench_known=1 ;;
        @@crackdown-meta) validation_meta+=("${line#*|}"); printf '[meta] %s\n' "${line#*|}" >>"$validation_dir/validation.log" ;;
        @@crackdown-note) validation_note "${line#*|}" ;;
        @@crackdown-fact) validation_fact "$platform" "${line#*|*|}"; printf '[fact] %s\n' "${line#*|}" >>"$validation_dir/validation.log" ;;
        @@crackdown-result)
            ((validation_sub_done += 1))
            validation_running_forget "$name"
            validation_results+=("${name//|//}|$status|${seconds%.*}|${detail//|//}|${platform^^}|${log}|$validation_current")
            printf '[%s] %s after %s s %s\n' "$name" "${status^^}" "$seconds" "$detail" >>"$validation_dir/validation.log"
            case $status in
                failed) word=FAIL ;; crashed) word=CRASH ;; timeout) word=TIMEOUT ;; blocked) word=BLOCKED ;; *) word='' ;;
            esac
            [[ -z $word ]] || validation_alert "$(printf '  %-8s %s%s' "$word" "$name" "${detail:+ - $detail}")" ;;
    esac
}

validation_line() {
    local line=$1
    if [[ $line == @@crackdown-* ]]; then validation_marker "$line"; return; fi
    printf '[%s] %s\n' "$validation_current" "$line" >>"$validation_dir/validation.log"
    ((!validation_verbose)) || printf '%s\n' "$line" >&3
    if [[ $line =~ ^\[([0-9]+)/([0-9]+)\]\  ]]; then
        validation_ninja="ninja ${BASH_REMATCH[1]}/${BASH_REMATCH[2]}"
        validation_ninja_done=${BASH_REMATCH[1]} validation_ninja_total=${BASH_REMATCH[2]}
        if [[ $line == *'] Running every benchmark'* ]]; then validation_phase=Benchmark validation_ninja='' validation_ninja_total=0
        elif [[ $validation_phase != Tests && $validation_phase != Benchmark ]]; then validation_phase=Compile; fi
    elif [[ $line =~ ^benchmark\ name[[:space:]]+samples ]]; then validation_phase=Benchmark validation_ninja='' validation_ninja_total=0
    elif [[ $validation_phase == Benchmark && $line =~ ^([^[:space:]].*[^[:space:]])[[:space:]]{2,}[0-9]+[[:space:]]+[0-9]+[[:space:]]+[0-9.]+[[:space:]]*[^[:space:]]+[[:space:]]*$ ]]; then
        validation_activity=${BASH_REMATCH[1]}
        ((!validation_bench_known || validation_sub_done >= validation_sub_plan)) || validation_sub_done=$((validation_sub_done + 1))
    elif [[ $line =~ ^==\>\ (.+)$ ]]; then
        validation_activity=${BASH_REMATCH[1]}
        validation_activity=${validation_activity/ in * (-j/ (-j}
        if [[ $validation_phase != Tests ]]; then
            case $validation_activity in
                Configuring*) validation_phase=Configure validation_ninja='' validation_ninja_total=0 ;;
                Building*) validation_phase=Compile validation_ninja='' validation_ninja_total=0 ;;
                Benchmarking*) validation_phase=Benchmark validation_ninja='' validation_ninja_total=0 ;;
            esac
        fi
    fi
    diagnostic_kind "$line" "$validation_phase"
    [[ -z $diagnostic_result ]] || printf -v "validation_diag_$diagnostic_result" '%d' $((validation_diag_$diagnostic_result + 1))
    if ((!validation_verbose && validation_alerts < 5)) && [[ $validation_phase != Tests && $line =~ (error|fatal\ error):|^ninja:\ (error|build\ stopped)|^CMake\ Error|^ERROR: ]]; then
        validation_alerts=$((validation_alerts + 1))
        validation_alert "  ERROR    ${line:0:200}"
    fi
    return 0
}

# Reads the step's new lines. With "all", an unfinished last line too.
validation_drain() {
    local total line
    [[ -f $validation_log ]] || return 0
    if [[ ${1:-} == all ]]; then total=$(awk 'END { print NR }' "$validation_log"); else total=$(wc -l <"$validation_log"); fi
    ((total > validation_sent)) || return 0
    while IFS= read -r line; do validation_line "$line"; done < <(sed -n "$((validation_sent + 1)),${total}p" "$validation_log")
    validation_sent=$total
}

# validation_record <name> <status> <seconds> <detail> <log> [parent]
validation_record() {
    local name=${1//|//} detail=${4//|//} parent=${6:-}
    validation_results+=("$name|$2|$3|$detail|$validation_stage|$5|$parent")
    printf '[%s] %s after %ss %s\n' "$name" "${2^^}" "$3" "$detail" >>"$validation_dir/validation.log"
    [[ -z $parent ]] || return 0
    if ! validation_is_terminal && ((!validation_verbose)) && [[ $2 != passed ]]; then
        printf '%-8s %s (%ss)%s\n' "${2^^}" "$name" "$3" "${detail:+ - $detail}" >&3
    fi
    validation_write RUNNING
    validation_draw
}

# Stops a step and everything it started.
validation_kill_tree() {
    local child
    for child in $(ps -o pid= --ppid "$1" 2>/dev/null); do validation_kill_tree "$child"; done
    kill -TERM "$1" 2>/dev/null || true
}

# validation_step <stage> <name> <seconds> <log name> <command...>
validation_step() {
    local stage=$1 name=$2 limit=$3 log=$validation_dir/$4 code=0 timed_out=0 status detail='' seconds
    shift 4
    validation_stage=$stage
    : >"$log"
    validation_current=$name validation_log=$log validation_sent=0 validation_step_begin=$SECONDS
    validation_phase=Prepare validation_activity='' validation_running='' validation_running_set=() validation_ninja='' validation_sub_plan=0 validation_sub_done=0 validation_alerts=0
    validation_bench_known=0
    (set -o pipefail; CRACKDOWN_VALIDATION_CHILD=1 CRACKDOWN_VALIDATION_SUITES="$validation_dir/suites" "$@" </dev/null 2>&1 | validation_redact >>"$log") 2>/dev/null &
    validation_pid=$!
    while kill -0 "$validation_pid" 2>/dev/null; do
        validation_drain
        if ((SECONDS != validation_drawn_at)); then validation_drawn_at=$SECONDS; validation_draw; validation_heartbeat; fi
        if ((SECONDS - validation_step_begin >= limit)); then
            timed_out=1
            validation_kill_tree "$validation_pid"
            break
        fi
        sleep 0.2
    done
    wait "$validation_pid" 2>/dev/null || code=$?
    validation_drain all
    seconds=$((SECONDS - validation_step_begin))
    validation_current='' validation_pid='' validation_log=''
    if ((timed_out)); then status=timeout detail="no result within $limit s; the process and what it started were stopped"
    elif ((code == 0)); then status=passed
    elif ((code == 2)) && [[ $(printf '%s\n' ${validation_results[@]+"${validation_results[@]}"} | awk -F'|' -v n="$name" '$7 == n && $2 == "blocked"' | wc -l) -gt 0 ]]; then status=passed
    elif ((code == 78)); then
        status=blocked
        detail=$(sed -n 's/^BLOCKED: *//p' "$log" | head -n 1)
    elif ((code >= 128)); then status=crashed detail="exit code $code"
    else status=failed detail="exit code $code"
    fi
    validation_commands+=("$name | $status | exit $code | $*")
    validation_record "$name" "$status" "$seconds" "$detail" "$log"
}

validation_skip() {
    local log=$validation_dir/$3
    validation_stage=$1
    printf 'SKIPPED: %s\n' "$4" >"$log"
    validation_record "$2" skipped 0 "$4" "$log"
}

validation_failure_lines() {
    [[ -f $1 ]] || return 0
    awk '
        /^[[:space:]]*FAIL(ED)?([^A-Za-z]|$)|^not ok|(^|[^A-Za-z])(fatal )?error:|^ERROR:|undefined (reference|symbol)|CHECK failed|Assertion .*failed|^CMake Error|^ninja: (error|build stopped)|^TIMEOUT|^BLOCKED:/ {
            key = $0; sub(/^[ \t]+/, "", key)
            if (!(key in count)) { if (n >= 100) exit; order[++n] = key; context_of = key; left = 4 }
            count[key]++
            next
        }
        left > 0 && /^[ \t]+[^ \t]/ { line = $0; sub(/^[ \t]+/, "", line); extra[context_of] = extra[context_of] "\n      " line; left--; next }
        { left = 0 }
        END { for (i = 1; i <= n; i++) print "    " order[i] (count[order[i]] > 1 ? "  (x" count[order[i]] ")" : "") extra[order[i]] }
    ' "$1" || true
}

# validation_report <state> [full]
validation_report() {
    local state=$1 full=${2:-1} entry name status seconds detail stage log parent word units counted bad=() blocked=() skipped=() lines
    local total pass cached fail skip blk warn build exec previous word_title ran
    counted=$(validation_counted)
    units=$(validation_units)
    total=$(printf '%s\n' "$counted" | awk 'NF' | wc -l)
    pass=$(validation_count "$counted" passed)
    cached=$(validation_count "$counted" cached)
    fail=$(validation_count "$counted" 'failed crashed timeout interrupted')
    skip=$(validation_count "$counted" 'skipped')
    blk=$(validation_count "$counted" blocked)
    warn=$(validation_fact_value warnings) || warn=$validation_diag_compiler
    word_title=${validation_title^^}
    printf '%s %s\n\nCommand:  %s\n' "$word_title" "$state" "$validation_command"
    for entry in ${validation_meta[@]+"${validation_meta[@]}"}; do printf 'Setup:    %s\n' "$entry"; done
    local cached_text=''
    ((cached == 0)) || cached_text=" | CACHED PASS $cached"
    printf '\nGroups: %d | PASS %d%s | FAIL %d | SKIPPED %d | BLOCKED %d | Compiler warnings: %s\n' "$total" "$pass" "$cached_text" "$fail" "$skip" "$blk" "$warn"
    printf 'Diagnostics: linker warnings %d | benchmark diagnostics %d | runtime diagnostics %d (all kept in the logs)\n' \
        "$validation_diag_linker" "$validation_diag_benchmark" "$validation_diag_runtime"
    build=$(validation_fact_value build_seconds) || build=''
    exec=$(validation_fact_value exec_seconds) || exec=''
    printf 'Time:   %s%stotal %s\n' "${build:+configure+build $(validation_span "${build%.*}") | }" "${exec:+execution $(validation_span "${exec%.*}") | }" "$(validation_span $((SECONDS - validation_began)))"
    previous=$(validation_fact_value previous) && printf 'Previous run: %s\n' "$previous"
    for entry in ${validation_notes[@]+"${validation_notes[@]}"}; do printf '%s\n' "$entry"; done
    while IFS= read -r entry; do
        [[ -n $entry ]] || continue
        IFS='|' read -r name status seconds detail stage log parent <<<"$entry"
        case $status in failed|crashed|timeout|interrupted) bad+=("$entry") ;; blocked) blocked+=("$entry") ;; skipped|'not run') skipped+=("$entry") ;; esac
    done <<<"$units"
    if ((${#bad[@]})); then
        printf '\nFAILED (%d)\n' "${#bad[@]}"
        for entry in "${bad[@]}"; do
            IFS='|' read -r name status seconds detail stage log parent <<<"$entry"
            printf '  %s: %s%s (%ss)\n' "$name" "${status^^}" "${detail:+ - $detail}" "$seconds"
            lines=$(validation_failure_lines "$log")
            if [[ -n $lines ]]; then printf '%s\n' "$lines" | head -n "$((full ? 100 : 8))"
            elif [[ -n $log && -s $log ]]; then printf '    Last output:\n'; grep -av '^@@crackdown-' "$log" | tail -n 6 | awk '{ print "      " $0 }'
            fi
            printf '    Log: %s\n' "${log:-$validation_dir/validation.log}"
        done
    fi
    if ((${#blocked[@]})); then
        printf '\nBLOCKED (%d)\n' "${#blocked[@]}"
        for entry in "${blocked[@]}"; do IFS='|' read -r name status seconds detail stage log parent <<<"$entry"; printf '  %s: %s\n' "$name" "$detail"; done
    fi
    if ((${#skipped[@]})); then
        printf '\nSKIPPED (%d)\n' "${#skipped[@]}"
        for entry in "${skipped[@]}"; do IFS='|' read -r name status seconds detail stage log parent <<<"$entry"; printf '  %s: %s\n' "$name" "$detail"; done
    fi
    ran=$(awk -F'|' 'NF >= 7 && $7 != "" && ($2 == "passed" || $2 == "failed" || $2 == "crashed" || $2 == "timeout") && $3 + 0 > 0' <<<"$counted" | sort -t'|' -k3,3nr | head -n 5)
    if [[ -n $ran ]]; then
        printf '\nSlowest groups\n'
        local rank=1
        while IFS='|' read -r name status seconds rest; do printf '  %d. %-44s %ss\n' "$rank" "$name" "$seconds"; rank=$((rank + 1)); done <<<"$ran"
    fi
    if ((full)); then
        printf '\nALL GROUPS\n'
        while IFS='|' read -r name status seconds detail stage log parent; do
            [[ -n $name ]] || continue
            case $status in passed) word=PASS ;; cached) word='CACHED PASS' ;; failed) word=FAIL ;; *) word=${status^^} ;; esac
            printf '  %-52s %-11s %7ss%s\n' "$name" "$word" "$seconds" "${detail:+ - $detail}"
        done <<<"$counted"
    fi
    printf '\nRun folder: %s (summary.txt, validation.log)\n' "$validation_dir"
    validation_share_lines
}

validation_json_text() {
    local text=${1//\\/\\\\}
    text=${text//\"/\\\"}
    text=${text//$'\t'/\\t}
    printf '"%s"' "$text"
}

validation_write() {
    local entry name status seconds detail stage log parent separator=''
    validation_report "$1" 1 >"$validation_dir/summary.txt"
    {
        printf '{"title":%s,"result":%s,"command":%s,"share":%s,"seconds":%d,"steps":[' "$(validation_json_text "$validation_title")" "$(validation_json_text "$1")" \
            "$(validation_json_text "$validation_command")" "$(validation_json_text "$validation_share")" $((SECONDS - validation_began))
        for entry in ${validation_results[@]+"${validation_results[@]}"}; do
            IFS='|' read -r name status seconds detail stage log parent <<<"$entry"
            printf '%s{"name":%s,"stage":%s,"parent":%s,"status":%s,"seconds":%d,"detail":%s,"log":%s}' "$separator" \
                "$(validation_json_text "$name")" "$(validation_json_text "$stage")" "$(validation_json_text "$parent")" \
                "$(validation_json_text "$status")" "${seconds:-0}" "$(validation_json_text "$detail")" "$(validation_json_text "$log")"
            separator=,
        done
        printf '],"diagnostics":{"compiler":%d,"linker":%d,"benchmark":%d,"runtime":%d}}\n' \
            "$(validation_fact_value warnings || echo "$validation_diag_compiler")" "$validation_diag_linker" "$validation_diag_benchmark" "$validation_diag_runtime"
    } >"$validation_dir/summary.json"
    cp -f -- "$validation_dir/summary.txt" "$validation_dir/summary.json" "$validation_dir/validation.log" "$validation_latest/" 2>/dev/null || true
}

validation_share_blocked=(user_data game .git .claude saves profiles)
validation_artifacts=() validation_skipped=() validation_commands=()
validation_share='' validation_share_state=pending validation_share_error=''

# Why a file never goes into the share file, nothing when it may: game data, saves, profiles and repository internals stay
# out, and only text of the kinds a run writes is shared.
validation_share_problem() {
    local full folder name repo=${validation_repo:-${root:-}}
    [[ -n ${1:-} ]] || { echo 'no path'; return 0; }
    full=$(realpath -m -- "$1" 2>/dev/null) || { echo 'the path cannot be resolved'; return 0; }
    if [[ -n $repo ]]; then
        for name in "${validation_share_blocked[@]}"; do
            folder=$(realpath -m -- "$repo/$name")/
            [[ $full != "$folder"* ]] || { echo "$name is never shared"; return 0; }
        done
    fi
    [[ -f $full ]] || { echo 'the file does not exist'; return 0; }
    case ${full##*.} in csv|md|json|txt|log|xml) ;; *) echo "the extension of ${full##*/} is not shared"; return 0 ;; esac
    (($(stat -c %s -- "$full") <= 67108864)) || echo 'the file is larger than 64 MB'
}

# A line of the final report, for what the run itself concluded (a comparison, for example); the text starts with WARNING: when
# the reader has to act on it.
validation_note() {
  validation_notes+=("$1")
  printf '[note] %s\n' "$1" >>"$validation_dir/validation.log"
}

# A file the run produced besides its own logs, for the share file: the benchmark CSV, the baseline, the comparison.
validation_artifact() {
    local problem full
    problem=$(validation_share_problem "$1")
    if [[ -n $problem ]]; then validation_skipped+=("$1 - $problem"); return 0; fi
    full=$(realpath -- "$1")
    validation_artifacts+=("$full|${2:-${full##*/}}")
}

validation_share_scrub() {
    local home=${HOME:-}
    if [[ ${#home} -ge 4 ]]; then sed -e "s|$(printf '%s' "$home" | sed 's/[][\.*^$|/]/\\&/g')|~|g"; else cat; fi
}

validation_environment_text() {
    local entry cpu='' name
    printf 'Run:          %s\nCommand:      %s\nResult:       %s\n' "$validation_title" "$validation_command" "$1"
    printf 'Commit:       %s\n' "$(git -C "${validation_repo:-${root:-.}}" rev-parse --short=8 HEAD 2>/dev/null || echo unknown)"
    printf 'Seconds:      %d\n' $((SECONDS - validation_began))
    printf 'OS:           %s\n' "$(. /etc/os-release 2>/dev/null && echo "${PRETTY_NAME:-unknown}"), $(uname -srm)"
    [[ -r /proc/cpuinfo ]] && cpu=$(sed -n 's/^model name[[:space:]]*:[[:space:]]*//p' /proc/cpuinfo | head -n 1)
    [[ -z $cpu ]] || printf 'CPU:          %s\n' "$cpu"
    printf 'Logical CPUs: %s\nBash:         %s\n' "$(nproc 2>/dev/null || echo '?')" "$BASH_VERSION"
    for entry in ${validation_meta[@]+"${validation_meta[@]}"}; do printf 'Setup:        %s\n' "$entry"; done
    for entry in ${validation_facts[@]+"${validation_facts[@]}"}; do printf 'Fact:         %s\n' "${entry/=/ = }"; done
    for name in $(compgen -e | sort); do
        [[ $name =~ ^(CRACKDOWN_|CI$|NO_COLOR$|TERM$) ]] && printf 'Environment:  %s=%s\n' "$name" "${!name}"
    done
}

validation_commands_text() {
    local entry
    printf 'Run command: %s\n' "$validation_command"
    for entry in ${validation_commands[@]+"${validation_commands[@]}"}; do printf '%s\n' "$entry"; done
}

# One ZIP per run with everything needed to read it elsewhere: the logs, the summaries, the compiler output, the benchmark
# files and the facts of the environment. Text only, with secrets masked; written for failed, blocked, timed out and
# interrupted runs as well. A problem here never changes the run's result.
validation_make_share() {
    local state=$1 staging=$validation_dir/.share file rel entry source name tool=''
    local temporary=$validation_share.tmp
    validation_share_state=failed validation_share_error=''
    [[ -n $validation_share && -n $validation_dir && $staging == "$validation_dir"/.share ]] || return 0
    if command -v zip >/dev/null 2>&1; then tool=zip
    elif command -v python3 >/dev/null 2>&1; then tool=python3
    else validation_share_error='neither zip nor python3 is installed'; return 0; fi
    rm -rf -- "$staging"
    mkdir -p -- "$staging/artifacts" || { validation_share_error="cannot create $staging"; return 0; }
    while IFS= read -r file; do
        rel=${file#"$validation_dir"/}
        [[ -z $(validation_share_problem "$file") ]] || { validation_skipped+=("$rel - not shared"); continue; }
        [[ $rel != */* ]] || mkdir -p -- "$staging/${rel%/*}"
        validation_share_scrub <"$file" >"$staging/$rel"
    done < <(find "$validation_dir" -maxdepth 2 -type f \( -name '*.log' -o -name '*.txt' -o -name '*.json' -o -name '*.csv' -o -name '*.md' -o -name '*.xml' \) \
        ! -path "$staging/*" ! -name environment.txt | LC_ALL=C sort)
    validation_environment_text "$state" | validation_redact | validation_share_scrub >"$staging/environment.txt"
    validation_commands_text | validation_redact | validation_share_scrub >"$staging/commands.txt"
    for entry in ${validation_artifacts[@]+"${validation_artifacts[@]}"}; do
        source=${entry%%|*} name=${entry#*|}
        [[ ! -e $staging/artifacts/$name ]] || name=$(date +%s%N | tail -c 7)-$name
        validation_redact <"$source" | validation_share_scrub >"$staging/artifacts/$name"
    done
    {
        printf 'Files in this archive:\n'
        (cd "$staging" && find . -type f | LC_ALL=C sort | sed 's|^\./|  |')
        if ((${#validation_skipped[@]})); then printf '\nLeft out:\n'; printf '  %s\n' "${validation_skipped[@]}"; fi
    } >"$staging/manifest.txt"
    rm -f -- "$temporary"
    if [[ $tool == zip ]]; then
        (cd "$staging" && zip -qr -X "$temporary" .) || validation_share_error='zip failed'
    else
        python3 - "$temporary" "$staging" <<'PY' || validation_share_error='python3 zipfile failed'
import os, sys, zipfile
target, base = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(target, 'w', zipfile.ZIP_DEFLATED) as archive:
    for folder, _, names in sorted(os.walk(base)):
        for name in sorted(names):
            path = os.path.join(folder, name)
            archive.write(path, os.path.relpath(path, base).replace(os.sep, '/'))
PY
    fi
    rm -rf -- "$staging"
    if [[ -z $validation_share_error && -f $temporary ]]; then
        mv -f -- "$temporary" "$validation_share" && validation_share_state=ready || validation_share_error="cannot write $validation_share"
    fi
    [[ $validation_share_state == ready ]] || rm -f -- "$temporary"
    return 0
}

validation_share_lines() {
    [[ -n $validation_share ]] || return 0
    if [[ $validation_share_state == failed ]]; then
        printf '\nThe share file could not be created (%s); the logs are in %s\n' "$validation_share_error" "$validation_dir"
    else
        printf '\nShare this file:\n'
        [[ -z ${WSL_DISTRO_NAME:-} ]] || ! command -v wslpath >/dev/null 2>&1 || printf '%s\n' "$(wslpath -w "$validation_share" 2>/dev/null)"
        printf '%s\n' "$validation_share"
    fi
}

# Writes the final report and returns 0 passed, 1 failed or interrupted, 2 blocked or incomplete.
validation_finish() {
    local state code units
    validation_closed=1
    units=$(validation_units)
    if [[ ${1:-} == interrupted ]]; then state=INTERRUPTED code=1
    elif (($(validation_count "$units" 'failed crashed timeout interrupted'))); then state=FAILED code=1
    elif (($(validation_count "$units" blocked))); then state=BLOCKED code=2
    elif (($(validation_completed) < 1)); then state=INCOMPLETE code=2
    else state=PASSED code=0
    fi
    validation_draw
    if validation_is_terminal && ((validation_drawn)); then printf '\033[%dA\r\033[0J' "$validation_drawn" >&3; validation_drawn=0; fi
    validation_write "$state"
    validation_make_share "$state"
    if ((!validation_verbose)); then
        printf '\n' >&3
        validation_report "$state" 0 >&3
    else validation_share_lines >&3; fi
    return "$code"
}

# For the EXIT trap: a run that did not finish (Ctrl+C) stops its own step and keeps a partial report.
validation_abort() {
    [[ -n $validation_dir ]] && ((!validation_closed)) || return 0
    if [[ -n $validation_pid ]]; then
        local name=$validation_current log=$validation_log
        validation_kill_tree "$validation_pid"
        wait "$validation_pid" 2>/dev/null || true
        validation_drain all
        validation_current='' validation_pid=''
        validation_record "$name" interrupted $((SECONDS - validation_step_begin)) 'the run was stopped before it ended' "$log"
    fi
    validation_finish interrupted || true
}
