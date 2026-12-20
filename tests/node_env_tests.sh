#!/usr/bin/env bash
# The Node.js the Worker integration test of the bug report client needs (tools/rexglue-stack.sh rexglue_node_dir) and the way
# tools/test.sh reports a test that could not run (a ctest skip, exit code 78) as BLOCKED. Fake node programs and a fake
# ctest in a temporary folder; nothing is installed, nothing of the machine is changed.
set -uo pipefail
root=$(cd -- "${1:-$(dirname -- "$0")/..}" && pwd)

checks=0 failures=0
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failures=$((failures + 1)); echo "FAIL $2"; fi
}

work=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-node-env-XXXXXX")
trap 'case $work in "${TMPDIR:-/tmp}"/crackdown-node-env-?*) rm -rf -- "$work" ;; esac' EXIT
[[ -d $work && $work != / && $work != "$root"* ]] || exit 1

# shellcheck source=../tools/rexglue-stack.sh
. "$root/tools/rexglue-stack.sh"

fake_node() {  # DIR VERSION [MODE]
    mkdir -p "$1"
    printf '#!/usr/bin/env bash\necho %s\n' "$2" >"$1/node"
    chmod "${3:-755}" "$1/node"
    chmod 755 "$1"
}

check 'rexglue_node_version_ok v22.13.0 && rexglue_node_version_ok v22.23.5 && rexglue_node_version_ok v24.0.1' 'Node.js 22.13 and newer are accepted'
check '! rexglue_node_version_ok v22.12.9 && ! rexglue_node_version_ok v20.18.0 && ! rexglue_node_version_ok v18.0.0' 'older ones are refused'
check '! rexglue_node_version_ok "" && ! rexglue_node_version_ok garbage && ! rexglue_node_version_ok 22.13.0' 'no version, text and a version without the v are refused'

good="$work/good/bin"
fake_node "$good" v22.23.5
check 'rexglue_tool_dir_trusted "$good"' 'an absolute folder of the current user with an executable node is trusted'
check '! rexglue_tool_dir_trusted bin' 'a relative folder is not trusted'
check '! rexglue_tool_dir_trusted "$work/missing"' 'a missing folder is not trusted'
writable="$work/writable/bin"
fake_node "$writable" v22.23.5
chmod 777 "$writable"
check '! rexglue_tool_dir_trusted "$writable"' 'a folder everyone can write to is not trusted'
loose="$work/loose/bin"
fake_node "$loose" v22.23.5 777
check '! rexglue_tool_dir_trusted "$loose"' 'a node everyone can write to is not trusted'
fake_node "$work/linked-target" v22.23.5
if ln -s "$work/linked-target" "$work/linked" 2>/dev/null && [[ -L $work/linked ]]; then
    check '! rexglue_tool_dir_trusted "$work/linked"' 'a folder behind a link is not trusted'
    mkdir -p "$work/node-link"
    ln -s "$work/linked-target/node" "$work/node-link/node"
    check '! rexglue_tool_dir_trusted "$work/node-link"' 'a node that is a link is not trusted'
fi
if [[ $(id -u) == 0 ]] && getent passwd nobody >/dev/null 2>&1; then
    stranger="$work/stranger/bin"
    fake_node "$stranger" v22.23.5
    chown nobody "$stranger/node"
    check '! rexglue_tool_dir_trusted "$stranger"' 'a node owned by another account is not trusted'
    chown 424242 "$stranger/node"
    check 'rexglue_tool_dir_trusted "$stranger"' 'a node owned by a number no account has is trusted: it keeps the tarball'"'"'s owner'
fi
mkdir -p "$work/empty"
check '! rexglue_tool_dir_trusted "$work/empty"' 'a folder without node is not trusted'

old="$work/old/bin"
fake_node "$old" v20.18.0
bare="$work/path-without-node"
mkdir -p "$bare"
for tool in bash sed cat realpath stat id dirname env; do
    resolved=$(command -v "$tool") && ln -sf "$resolved" "$bare/$tool" 2>/dev/null
done
node_dir() { env -u CRACKDOWN_NODE_DIR PATH="$bare" REXGLUE_NODE_SHARED_DIRS="${shared:-}" CRACKDOWN_NODE_DIR="${explicit:-}" bash -c ". '$root/tools/rexglue-stack.sh'; rexglue_node_dir"; }

shared='' explicit=''
check '[[ -z $(node_dir) ]] && ! node_dir >/dev/null' 'with no Node.js anywhere there is no folder and the group is blocked'
explicit=$good
check '[[ $(node_dir) == "$good" ]]' 'CRACKDOWN_NODE_DIR names a trusted Node.js'
explicit=$old
check '! node_dir >/dev/null' 'a Node.js that is too old is refused'
explicit=$writable
check '! node_dir >/dev/null' 'a Node.js in an unsafe folder is refused, even when asked for'
explicit='' shared=$good
check '[[ $(node_dir) == "$good" ]]' 'the Node.js UbuntuBuild keeps for another project is used'
shared="$old $good"
check '[[ $(node_dir) == "$good" ]]' 'a shared Node.js that is too old is skipped for the next one'
shared="$writable"
check '! node_dir >/dev/null' 'an unsafe shared folder is never used'
explicit=$good shared=$old
check '[[ $(node_dir) == "$good" ]]' 'the explicit folder comes before the shared ones'
ln -sf "$good/node" "$bare/node"
check '[[ $(env PATH="$bare" bash -c ". \"$root/tools/rexglue-stack.sh\"; rexglue_node_dir") == - ]]' 'a new enough node on PATH needs no folder'
rm -f "$bare/node"
ln -sf "$old/node" "$bare/node"
check '[[ $(CRACKDOWN_NODE_DIR="$good" env PATH="$bare" bash -c ". \"$root/tools/rexglue-stack.sh\"; rexglue_node_dir") == "$good" ]]' 'an old node on PATH gives way to a trusted newer one'

# --- a skipped test is BLOCKED, a failed one FAILED, a passing one PASS
BUILD=$work/build
ROOT_TESTS=$root/tests
mkdir -p "$BUILD" "$work/bin" "$work/suites"
cat >"$work/bin/ctest" <<'EOF'
#!/usr/bin/env bash
name=${@: -1}
name=${name#^}
name=${name%\$}
verbose=0
for argument in "$@"; do [ "$argument" = -V ] && verbose=1; done
printf 'Test project /somewhere\n'
case $name in
  syn_skipped)
    [ "$verbose" = 0 ] || printf 'BLOCKED: Node.js is unavailable (synthetic)\n116 checks, 0 failures\n'
    printf '1/1 Test #1: %s ....***Skipped   0.02 sec\n\n100%% tests passed, 0 tests failed out of 1\n\nThe following tests did not run:\n\t  1 - %s (Skipped)\n' "$name" "$name"
    exit 0 ;;
  syn_wrapper_skipped)
    [ "$verbose" = 0 ] || printf 'NOT RUN: node not found (synthetic)\n'
    printf '1/1 Test #1: %s ....***Skipped   0.01 sec\n\nThe following tests did not run:\n\t  1 - %s (Skipped)\n' "$name" "$name"
    exit 0 ;;
  syn_silent_skip)
    printf '1/1 Test #1: %s ....***Skipped   0.01 sec\n\nThe following tests did not run:\n\t  1 - %s (Skipped)\n' "$name" "$name"
    exit 0 ;;
  syn_failed) printf '1/1 Test #1: %s ....***Failed\n\n0%% tests passed, 1 tests failed out of 1\n' "$name"; exit 8 ;;
  *) printf '1/1 Test #1: %s ....   Passed\n\n100%% tests passed, 0 tests failed out of 1\n' "$name"; exit 0 ;;
esac
EOF
chmod +x "$work/bin/ctest"
export PATH="$work/bin:$PATH"

load_cache() {
    unset CRACKDOWN_TEST_CACHE_MODE CRACKDOWN_TEST_WORKERS
    export CRACKDOWN_TEST_CACHE=$work/cache
    suites=$work/suites limit=60
    failed=() blocked_groups=() passed=0 cached_count=0
    declare -gA cache_keys=()
    now_ms() { date +%s%3N; }
    : >"$work/markers"
    marker() { printf '%s\n' "$1" >>"$work/markers"; }
    # shellcheck source=../tools/_test_cache.sh
    . "$root/tools/_test_cache.sh"
    cache_dir=$work/cache
}
load_cache
run_group syn_passed ctest --test-dir "$BUILD" --output-on-failure -R '^syn_passed$' >"$work/out-passed"
run_group syn_failed ctest --test-dir "$BUILD" --output-on-failure -R '^syn_failed$' >"$work/out-failed"
run_group syn_skipped ctest --test-dir "$BUILD" --output-on-failure -R '^syn_skipped$' >"$work/out-skipped"
check '[[ $passed == 1 && ${#failed[@]} == 1 && ${#blocked_groups[@]} == 1 ]]' 'one pass, one failure and one blocked group are counted apart'
check '[[ ${failed[0]} == syn_failed && ${blocked_groups[0]} == "syn_skipped|Node.js is unavailable (synthetic)" ]]' 'the failure and the blocked group are the right ones, with the test'"'"'s own reason'
check 'grep -q "@@crackdown-result|linux|blocked|.*|syn_skipped|.*|Node.js is unavailable (synthetic)" "$work/markers"' 'the blocked group is reported as blocked with its reason'
check 'grep -q "@@crackdown-result|linux|failed|.*|syn_failed|" "$work/markers" && grep -q "@@crackdown-result|linux|passed|.*|syn_passed|" "$work/markers"' 'the others keep their own states'
check '! grep -q "linux|passed|.*|syn_skipped" "$work/markers"' 'a blocked group is never a pass'
check 'grep -q "^BLOCKED syn_skipped" "$work/out-skipped"' 'the terminal says BLOCKED'
check '[[ ! -e $work/cache/syn_skipped.rec ]] && ! ls "$work/cache" 2>/dev/null | grep -q syn_skipped' 'a blocked group is not recorded as passed in the result cache'

# --- the server-less online binaries run through the tests that start their server
check '[[ $(group_ctest_name online_integration_tests) == online_integration_loopback && $(group_ctest_name online_websocket_tls_tests) == online_websocket_tls_front && $(group_ctest_name online_protocol_tests) == online_protocol_tests ]]' 'the two online binaries that skip alone are run by their loopback and TLS front tests'
run_group syn_wrapper_skipped ctest --test-dir "$BUILD" --output-on-failure -R '^syn_wrapper_skipped$' >"$work/out-wrapper"
run_group syn_silent_skip ctest --test-dir "$BUILD" --output-on-failure -R '^syn_silent_skip$' >"$work/out-silent"
check 'printf "%s\n" "${blocked_groups[@]}" | grep -qx "syn_wrapper_skipped|node not found (synthetic)"' 'a NOT RUN line of exit 77 is the reason of the blocked group'
check 'printf "%s\n" "${blocked_groups[@]}" | grep -q "^syn_silent_skip|the test skipped itself without saying why"' 'a skip with no message is named as such'
check 'grep -q "NOT RUN" "$ROOT_TESTS/online_integration_loopback.sh" && grep -q "NOT RUN" "$ROOT_TESTS/online_websocket_tls_run.sh"' 'both server wrappers print why they skip'

# --- what the scripts are wired to
check 'grep -q "SKIP_RETURN_CODE 78" "$root/tests/CMakeLists.txt"' 'every registered test maps exit code 78 to a ctest skip'
check '! grep -q "sscanf" "$root/tests/lote14_bug_report_client_tests.cpp"' 'the Node.js version is parsed without the deprecated sscanf'
check 'grep -q "rexglue_node_dir" "$root/tools/test.sh"' 'tools/test.sh looks for Node.js before it runs the groups'
check '! grep -qE "apt|pip install|curl|wget" <(sed -n "/rexglue_node_version_ok()/,/^# glslang/p" "$root/tools/rexglue-stack.sh")' 'finding Node.js installs nothing'

echo "$checks checks, $failures failed"
[[ $failures -eq 0 ]]
