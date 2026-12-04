#!/bin/sh
# The whole test run for a machine that is not x86_64 Linux (D-045): the build and the
# build-side checks in the development container, the host suites in the test VM (a
# real x86_64 kernel), then the QEMU boot tests in the container. Stops at the first
# failing step. TIMEOUT, KERNEL and SOURCE_DATE_EPOCH are passed through (run.sh).
#
# Usage: scripts/dev-container/check.sh

set -u

here=$(cd "$(dirname "$0")" && pwd)

step() {
    name=$1
    shift
    echo "check: running $name"
    if ! "$@"; then
        echo "check: FAIL at $name" >&2
        exit 1
    fi
}

step "make check-build (container)" "$here/run.sh" make check-build
# The guest is emulated without KVM: the generated Slopsh corpus gets more than the
# 90 seconds it has on a native host (tests/slopsh/fuzz_slopsh.py).
step "make host-tests (test VM)" "$here/vm-run.sh" 'SLOPSH_FUZZ_SECONDS=300 make host-tests'
step "make run-tests (container)" "$here/run.sh" make run-tests
echo "check: PASS (check-build in the container, host-tests in the test VM, run-tests in the container)"
