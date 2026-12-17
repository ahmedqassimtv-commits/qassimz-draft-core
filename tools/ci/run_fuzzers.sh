#!/usr/bin/env bash
# Runs every fuzz target in <build> for <seconds> each, from its seeds in fuzz/corpus/<name>.
# Any crash, out-of-bounds access, undefined behaviour, leak, timeout or out-of-memory fails the run; the input
# that caused it is kept in fuzz-out/ (uploaded by CI) and belongs in tests/test_fuzz_regressions.cpp once fixed.
set -u
build=${1:?build directory}
seconds=${2:-60}
mkdir -p fuzz-out
failed=0
for exe in "$build"/fuzz-*; do
    name=${exe##*/fuzz-}
    work=$(mktemp -d)
    cp -r "fuzz/corpus/$name/." "$work/"
    if UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$exe" -max_total_time="$seconds" -rss_limit_mb=2560 \
        -timeout=10 -artifact_prefix="fuzz-out/$name-" "$work" > "fuzz-out/$name.log" 2>&1; then
        echo "fuzz-$name: OK ($(grep -oE 'Done [0-9]+ runs' "fuzz-out/$name.log" | tail -1))"
    else
        echo "fuzz-$name: FAILED"
        # The whole report (stack included) and the input itself, so a failure can be reproduced from the log alone.
        grep -E 'ERROR|SUMMARY|runtime error|what\(\)|^ +#[0-9]+ .* in (qd|LLVMFuzzer)' "fuzz-out/$name.log" | head -20
        for input in fuzz-out/"$name"-crash-* fuzz-out/"$name"-oom-* fuzz-out/"$name"-timeout-*; do
            [ -f "$input" ] && echo "input $(basename "$input") ($(wc -c < "$input") bytes), base64:" && base64 -w0 "$input" | head -c 8192 && echo
        done
        failed=1
    fi
    rm -rf "$work"
done
exit $failed
