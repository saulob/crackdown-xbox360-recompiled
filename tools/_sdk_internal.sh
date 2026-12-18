#!/usr/bin/env bash
# The configure, build and run of one SDK-internal test, sourced by tools/run-sdk-internal-test.sh and
# tests/sdk_internal_runner_tests.sh. SDK_INTERNAL_CMAKE is the cmake command (with leading arguments), so a test can stand in.
SDK_INTERNAL_CMAKE=(cmake)
sdk_internal_exit=0

sdk_internal_has_word() { [[ ${1,,} =~ (^|[^[:alnum:]_])($2)([^[:alnum:]_]|$) ]]; }

# Runs a command and passes each output line to the callback, which runs in a subshell: it reports through files.
# The exit code is left in sdk_internal_exit.
sdk_internal_command() {
  local callback=$1 line restore=$-
  shift
  set +e
  "$@" 2>&1 | while IFS= read -r line; do "$callback" "$line"; done
  sdk_internal_exit=${PIPESTATUS[0]}
  [[ $restore != *e* ]] || set -e
  return 0
}

sdk_internal_on_build() {
  local line=$1
  if sdk_internal_has_word "$line" warning; then
    printf '%s\n' "$line" >>"$sdk_internal_warnings"
    ((sdk_internal_reported)) && printf '%s\n' "$line"
  elif ((sdk_internal_reported)) || sdk_internal_has_word "$line" 'error|fatal error' || [[ $line == 'ninja: build stopped'* || $line == 'CMake Error'* ]]; then
    printf '%s\n' "$line"
  fi
  return 0
}

sdk_internal_on_run() {
  local line=$1
  if [[ $line =~ ([0-9]+)\ checks?,\ ([0-9]+)\ fail ]]; then printf '%s checks, %s failures' "${BASH_REMATCH[1]}" "${BASH_REMATCH[2]}" >"$sdk_internal_checks"; fi
  printf '%s\n' "$line"
}

sdk_internal_complete() {
  local code=$1 detail=$2 checks=''
  [[ ! -s $sdk_internal_checks ]] || checks=$(<"$sdk_internal_checks")
  if ((sdk_internal_reported)); then
    [[ -z $checks ]] || printf '@@crackdown-meta|%s: %s\n' "$sdk_internal_name" "$checks"
    printf '@@crackdown-result|linux|%s|%d|%s||%s\n' "$( ((code)) && echo failed || echo passed)" $((SECONDS - sdk_internal_began)) "$sdk_internal_name" "$detail"
  fi
  sdk_internal_exit=$code
}

# sdk_internal_run <name> <config> <source> <tree> <include> <parallel> <reported 0|1> <workdir> <exe> [arguments]
sdk_internal_run() {
  sdk_internal_warnings=$(mktemp) sdk_internal_checks=$(mktemp)
  sdk_internal_body "$@"
  rm -f -- "$sdk_internal_warnings" "$sdk_internal_checks"
}

# reported: the run belongs to a compact run, which files every line in its log and shows only the progress, so the lines are
# printed whole and the markers tell it the phase. Otherwise only errors, warnings and the test's own output are printed.
# The exit code is left in sdk_internal_exit: 1 for a configure or build failure or any warning, the test's own otherwise.
sdk_internal_body() {
  local name=$1 config=$2 source=$3 tree=$4 include=$5 parallel=$6 workdir=$8 detail='' code count
  local -a exe=("${@:9}")
  sdk_internal_name=$name sdk_internal_reported=$7 sdk_internal_began=$SECONDS

  ((!sdk_internal_reported)) || printf '==> Configuring %s against the patched SDK objects\n' "$name"
  sdk_internal_command sdk_internal_on_build "${SDK_INTERNAL_CMAKE[@]}" -S "$source" -B "$tree" "-DCMAKE_PROJECT_INCLUDE=$include"
  code=$sdk_internal_exit
  if ((code)); then detail="ReXGlue configure failed ($code)"
  else
    ((!sdk_internal_reported)) || printf '==> Building %s (%s, -j %s)\n' "$name" "$config" "$parallel"
    sdk_internal_command sdk_internal_on_build "${SDK_INTERNAL_CMAKE[@]}" --build "$tree" --config "$config" --target "$name" --parallel "$parallel"
    code=$sdk_internal_exit
    ((!code)) || detail="Build of $name failed ($code)"
  fi
  sdk_internal_command sdk_internal_on_build "${SDK_INTERNAL_CMAKE[@]}" -S "$source" -B "$tree" -UCMAKE_PROJECT_INCLUDE

  count=$(wc -l <"$sdk_internal_warnings")
  if [[ -z $detail ]] && ((count > 0)); then
    ((sdk_internal_reported)) || head -n 20 "$sdk_internal_warnings"
    detail="$count compiler or linker warning(s) building $name"
  fi
  if [[ -n $detail ]]; then
    printf 'FAIL: %s\n' "$detail"
    sdk_internal_complete 1 "$detail"
    return 0
  fi
  printf 'Built %s (%s) against the patched SDK objects, without warnings\n' "$name" "$config"
  if [[ ! -x ${exe[0]} ]] && ! command -v "${exe[0]}" >/dev/null 2>&1; then
    printf 'FAIL: %s was not produced\n' "${exe[0]}"
    sdk_internal_complete 1 "${exe[0]} was not produced"
    return 0
  fi
  if ((sdk_internal_reported)); then printf '@@crackdown-plan|1\n==> Running %s\n@@crackdown-running|%s\n' "$name" "$name"; fi
  sdk_internal_command sdk_internal_on_run bash -c 'cd "$1" && shift && exec "$@"' _ "$workdir" "${exe[@]}"
  code=$sdk_internal_exit
  sdk_internal_complete "$code" "$( ((code)) && echo "exit code $code")"
}
