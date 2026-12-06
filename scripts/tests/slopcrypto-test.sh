#!/bin/sh
# Stage 6 #5a: run the slopcrypto vector suite in the normal and UBSan-trap builds.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slopcrypto-$stamp.txt"
log="$LOGS/slopcrypto-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "slopcrypto-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

for bin in "$BUILD/bin/slopcrypto-test" "$BUILD/bin/slopcrypto-test-ubsan"; do
    if [ ! -x "$bin" ]; then
        fail "missing binary: $bin"
        continue
    fi
    if timeout 120 "$bin" >"$log.run" 2>>"$log"; then
        if ! grep -qx 'slopcrypto-test: PASS' "$log.run"; then
            fail "$(basename "$bin") did not print the PASS line"
        fi
    else
        status=$?
        fail "$(basename "$bin") exited $status"
    fi
done

# Constant time (review of #76): in the production objects, the field select has no
# conditional branch at all, and the scalar multiplication has exactly one (its loop
# over the 256 scalar bits). A compiler that turned the masked select back into a
# branch, or a change that branches on a scalar bit, fails here.
# Stage 8 #13 (D-094) adds: the X25519 ladder has one (its loop over the 255 bits),
# the computed AES S-box none, and the GHASH multiplication one (its loop over the
# 128 bits).
# Stage 8 #13 part 2 (D-098) adds the P-256/P-384 code: the point addition and doubling
# have none, the scalar multiplication two (its loop's entry test and back edge, on the
# public scalar length). The bignum functions under them loop over the public limb
# count only; their counts below were read off the disassembly (every branch compares
# a loop counter or pointer) and pin that shape: a new branch fails here.
obj=$BUILD/obj/slopcrypto/src
for check in "fe25519.o fe25519_cmov 0" "ge25519.o ge25519_scalarmult 1" \
             "x25519.o x25519_ladder 1" "aes128.o slop_aes_sub_bytes64 0" \
             "aes128gcm.o slop_gf128_mul 1" "ecp.o ec_point_add 0" \
             "ecp.o ec_point_double 0" "ecp.o ec_scalarmult 2" \
             "p256.o check_private_key 0" "bignum.o bn_select 2" \
             "bignum.o reduce_once 3" "bignum.o bn_mod_add 2" "bignum.o bn_mod_sub 5" \
             "bignum.o bn_is_zero 4" "bignum.o bn_mont_mul 10"; do
    set -- $check
    if [ ! -f "$obj/$1" ]; then
        fail "missing object $obj/$1"
        continue
    fi
    count=$(objdump -d --no-show-raw-insn "$obj/$1" 2>>"$log" |
        awk -v f="<$2>:" '$2 == f { inside = 1; next } inside && /^$/ { exit } inside' |
        grep -E '[[:space:]]j[a-z]+[[:space:]]' | grep -vc '[[:space:]]jmp[[:space:]]')
    echo "$2: $count conditional branch(es)" >>"$log"
    if [ "$count" -ne "$3" ]; then
        fail "$2 has $count conditional branch(es), expected $3"
    fi
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: slopcrypto vectors (SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256, SHA-512, Ed25519, SHA-384, HKDF-SHA256, ChaCha20-Poly1305, AES-128-GCM, X25519, P-256 ECDH, ECDSA P-256/P-384, RSA PKCS#1 v1.5/PSS verification) and branch checks"
    echo "when: $stamp"
    echo "binaries: slopcrypto-test, slopcrypto-test-ubsan"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopcrypto-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slopcrypto-test: PASS; report: $report"
exit 0
