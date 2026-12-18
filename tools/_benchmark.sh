#!/usr/bin/env bash
# The CSV check of tools/run-sdk-benchmarks.sh, sourced by it and by tests/sdk_benchmark_runner_tests.sh.

# benchmark_csv_problems CSV VERSION COMMIT SINCE: a new CSV is accepted when it exists, has rows, every result is a
# positive number inside its interval, the build is Release, the SDK version and commit are the stack's and the rows were
# written during this run. Prints the problems.
benchmark_csv_problems() {
  local csv=$1 version=$2 commit=$3 since=$4
  [ -f "$csv" ] || { echo "the CSV $csv does not exist"; return; }
  [ -s "$csv" ] || { echo "the CSV $csv is empty"; return; }
  sed -E 's/"([^"]|"")*"/Q/g' "$csv" | tr -d '\r' | awk -F, -v version="$version" -v commit="$commit" -v since="$since" '
    NR == 1 { for (i = 1; i <= NF; i++) column[$i] = i
              split("schema samples mean_ns mean_low_ns mean_high_ns config commit sdk_version run_utc", need, " ")
              for (n in need) if (!(need[n] in column)) { print "the CSV has no " need[n] " column"; bad = 1 }
              next }
    bad { next }
    { rows++
      if ($column["schema"] != 1 && $column["schema"] != 2) print "row " NR " has schema " $column["schema"]
      mean = $column["mean_ns"] + 0; low = $column["mean_low_ns"] + 0; high = $column["mean_high_ns"] + 0
      if ($column["mean_ns"] !~ /^[0-9.eE+-]+$/ || mean <= 0 || low <= 0 || high <= 0) print "row " NR " has no positive result"
      else if (low > mean || mean > high) print "row " NR " has a mean outside its interval"
      if ($column["samples"] + 0 <= 0) print "row " NR " has no samples"
      if ($column["config"] != "Release") print "row " NR " was measured as " $column["config"] ", not Release"
      if ($column["sdk_version"] != version) print "row " NR " is from SDK " $column["sdk_version"] ", expected " version
      if ($column["commit"] != "" && index(commit, $column["commit"]) != 1) print "row " NR " is from commit " $column["commit"]
      when = $column["run_utc"]; gsub(/[-:TZ]/, "", when)
      if (when + 0 < since + 0) print "row " NR " was written at " $column["run_utc"] ", before this run started" }
    END { if (!rows && !bad) print "the CSV has no benchmark rows" }' | head -n 10
}
