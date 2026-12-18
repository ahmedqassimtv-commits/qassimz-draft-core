#!/usr/bin/env bash
# Runs every fuzz target in <build> for <seconds> each, from its seeds in fuzz/corpus/<name>.
# Any crash, out-of-bounds access, undefined behaviour, leak, timeout or out-of-memory fails the run; the input
# that caused it is kept in fuzz-out/ (uploaded by CI) and belongs in tests/test_fuzz_regressions.cpp once fixed.
# Targets run side by side, one per CPU (or <jobs>); each still gets its full <seconds>.
set -u
build=${1:?build directory}
seconds=${2:-60}
jobs=${3:-$(nproc)}
mkdir -p fuzz-out

run_one() {
    local exe=$1 name=${1##*/fuzz-} work
    work=$(mktemp -d)
    cp -r "fuzz/corpus/$name/." "$work/" 2>/dev/null
    if UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$exe" -max_total_time="$seconds" -rss_limit_mb=2560 \
        -timeout=10 -artifact_prefix="fuzz-out/$name-" "$work" > "fuzz-out/$name.log" 2>&1; then
        echo "fuzz-$name: OK ($(grep -oE 'Done [0-9]+ runs' "fuzz-out/$name.log" | tail -1))" > "fuzz-out/$name.result"
    else
        {
            echo "fuzz-$name: FAILED"
            # The whole report (stack included) and the input itself, gzipped, so a failure can be reproduced from
            # the log alone: echo <base64> | base64 -d | gunzip > input
            grep -E 'ERROR|SUMMARY|runtime error|what\(\)|^ +#[0-9]+ .* in (qd|LLVMFuzzer)' "fuzz-out/$name.log" | head -20
            for input in fuzz-out/"$name"-crash-* fuzz-out/"$name"-oom-* fuzz-out/"$name"-timeout-*; do
                [ -f "$input" ] || continue
                echo "input $(basename "$input") ($(wc -c < "$input") bytes), gzip+base64:"
                gzip -9c "$input" | base64 -w0
                echo
            done
        } > "fuzz-out/$name.result"
    fi
    rm -rf "$work"
}

targets=("$build"/fuzz-*)
running=0
for exe in "${targets[@]}"; do
    run_one "$exe" &
    running=$((running + 1))
    if [ "$running" -ge "$jobs" ]; then
        wait -n
        running=$((running - 1))
    fi
done
wait

failed=0
for exe in "${targets[@]}"; do
    name=${exe##*/fuzz-}
    cat "fuzz-out/$name.result"
    grep -q ': FAILED$' "fuzz-out/$name.result" && failed=1
done
exit $failed
