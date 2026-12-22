#!/bin/sh
# The per-run limits of scripts/tests/libc-test.sh (D-191, D-145): every run of every
# build tag must get the recorded limit, and RUN_TIMEOUT must override all of them.
# A `timeout` that only writes down the limit it is given stands in for the real one,
# so no test binary runs.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

WORK=$BUILD/test/libc-limits
failures=0
checks=0

rm -rf "$WORK" && mkdir -p "$WORK/bin" || exit 1
cat >"$WORK/bin/timeout" <<'EOF' || exit 1
#!/bin/sh
echo "$1" >>"$LIMITS_SEEN"
EOF
printf '#!/bin/sh\nexit 0\n' >"$WORK/stub" || exit 1
chmod 755 "$WORK/bin/timeout" "$WORK/stub" || exit 1

# libc-test.sh starts 13 timed runs per build, one of them under `ulimit -v 32768`, where
# an emulator of x86-64 programs (Rosetta) cannot start any program.
runs=13
if ! { (ulimit -v 32768 && "$WORK/stub"); } 2>/dev/null; then
    runs=12
    echo "libc-test-limits: SKIP: the limited run's limit (no program starts under ulimit -v here)"
fi

# check TAG LIMIT [RUN_TIMEOUT]
check() {
    checks=$((checks + 1))
    seen=$WORK/$1${3:+-override}.seen
    : >"$seen"
    # The stand-in runs nothing, so libc-test.sh reports failures; only the limits count.
    env PATH="$WORK/bin:$PATH" LIMITS_SEEN="$seen" BUILD="$WORK/build" \
        RUN_TIMEOUT="${3:-}" LIBC_TEST_SUITES="$1=$WORK/stub" \
        scripts/tests/libc-test.sh >"$seen.log" 2>&1
    count=$(grep -cx -- "$2" "$seen")
    total=$(wc -l <"$seen")
    if [ "$count" -ne "$runs" ] || [ "$total" -ne "$runs" ]; then
        echo "libc-test-limits: FAIL: $1${3:+ with RUN_TIMEOUT=$3}: expected $runs runs with ${2}s, got: $(sort "$seen" | uniq -c | tr '\n' ' ')" >&2
        failures=$((failures + 1))
    fi
    if ! grep -qx "$1 per-run timeout: ${2}s" "$WORK"/build/logs/libc-test-*.log; then
        echo "libc-test-limits: FAIL: $1: the log does not record ${2}s" >&2
        failures=$((failures + 1))
    fi
    rm -rf "$WORK/build"
}

for pair in normal=60 debug=360 ubsan=60 ubsan-debug=870 slopcc=120 slopcc-debug=2670 \
        slopcc-ubsan=120 slopcc-ubsan-debug=1980; do
    check "${pair%%=*}" "${pair#*=}"
    check "${pair%%=*}" 77 77
done

for bad in abc 0 -5 1.5; do
    checks=$((checks + 1))
    BUILD="$WORK/build" RUN_TIMEOUT=$bad LIBC_TEST_SUITES="normal=$WORK/stub" \
        scripts/tests/libc-test.sh >"$WORK/bad.log" 2>&1
    status=$?
    if [ "$status" -ne 2 ]; then
        echo "libc-test-limits: FAIL: RUN_TIMEOUT=$bad: status $status, expected 2" >&2
        failures=$((failures + 1))
    fi
done

# A custom selection that names no suites (empty or whitespace only) must fail
# instead of reporting PASS (#391).
for empty in "   " ""; do
    checks=$((checks + 1))
    BUILD="$WORK/build" LIBC_TEST_SUITES="$empty" \
        scripts/tests/libc-test.sh >"$WORK/empty.log" 2>&1
    status=$?
    if [ "$status" -eq 0 ]; then
        echo "libc-test-limits: FAIL: LIBC_TEST_SUITES='$empty': status 0, expected nonzero" >&2
        failures=$((failures + 1))
    fi
    if ! grep -Fq 'LIBC_TEST_SUITES is set but names no TAG=PATH suites' "$WORK/empty.log"; then
        echo "libc-test-limits: FAIL: missing empty-selection diagnostic" >&2
        cat "$WORK/empty.log" >&2
        failures=$((failures + 1))
    fi
    if grep -q '^libc-test: PASS' "$WORK/empty.log"; then
        echo "libc-test-limits: FAIL: LIBC_TEST_SUITES='$empty': printed a PASS line" >&2
        failures=$((failures + 1))
    fi
    rm -rf "$WORK/build"
done

if [ "$failures" -ne 0 ]; then
    echo "libc-test-limits: FAIL ($failures problem(s) in $checks checks)" >&2
    exit 1
fi
echo "libc-test-limits: PASS ($checks checks: 8 build tags, $runs runs each, with and without RUN_TIMEOUT; 4 refused values, 2 refused selections)"
