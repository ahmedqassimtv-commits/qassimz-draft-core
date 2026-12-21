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

# Seeds that cannot be written by hand: the frame codec's blob is produced by the build's own encoder, so the corpus
# always matches the codec the target is linked against. A generator that fails is a failed run, not a quiet skip.
if [ -x "$build/qd-fuzz-seed" ]; then
    "$build/qd-fuzz-seed" fuzz/corpus || { echo "fuzz: the seed generator failed, so framecodec has no seeds"; exit 1; }
fi

run_one() {
    local exe=$1 name=${1##*/fuzz-} work
    work=$(mktemp -d)
    # A target with no seed folder used to run anyway, from an empty directory: it starts from nothing, mutates
    # nothing, and finishes green in sixty seconds having tested nothing. That is a finding, not a pass.
    if ! compgen -G "fuzz/corpus/$name/*" > /dev/null; then
        {
            echo "fuzz-$name: FAILED"
            echo "no seeds in fuzz/corpus/$name: a fuzzer started from an empty folder proves nothing"
        } > "fuzz-out/$name.result"
        rm -rf "$work"
        return
    fi
    cp -r "fuzz/corpus/$name/." "$work/"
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
