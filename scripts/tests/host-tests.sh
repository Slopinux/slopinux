#!/bin/sh
# Run every test suite that executes Slopinux binaries on the build host, against
# binaries that are already built (`make host-tests-build`). `make check` runs this
# after building; on a build host that is not x86_64 Linux it runs inside the test VM
# (scripts/dev-container/vm-run.sh), which has no compiler.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac
export BUILD
PYTHON=${PYTHON:-python3}
failed=""

run() {
    if ! "$@"; then
        failed="$failed
    $*"
    fi
}

run scripts/tests/slophello-test.sh
run scripts/tests/libc-test.sh
run scripts/tests/malloc-debug-test.sh
run scripts/tests/panic-probe-test.sh
run scripts/tests/slopinit-test.sh
run "$PYTHON" scripts/tests/logfwd-test.py
run "$PYTHON" scripts/tests/sloplog-test.py
run scripts/tests/slopbox-test.sh
run "$PYTHON" tests/slopsh/test_slopsh.py
run "$PYTHON" tests/slopsh/fuzz_slopsh.py

if [ -n "$failed" ]; then
    echo "host-tests: FAIL:$failed" >&2
    exit 1
fi
echo "host-tests: PASS (10 suites)"
