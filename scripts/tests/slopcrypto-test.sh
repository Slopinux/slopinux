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

# SLOPCRYPTO_TEST_BINS and SLOPCRYPTO_TEST_ARCHIVES name the builds under $BUILD/bin and
# $BUILD/lib to check (the slopcc build checks each separately: Stage 8 #14j, D-149; its
# UBSan builds since 14k, D-150).
bins=${SLOPCRYPTO_TEST_BINS:-slopcrypto-test slopcrypto-test-ubsan}
archives=${SLOPCRYPTO_TEST_ARCHIVES:-libslopcrypto.a libslopcrypto-ubsan.a}
for name in $bins; do
    bin=$BUILD/bin/$name
    if [ ! -x "$bin" ]; then
        fail "missing binary: $bin"
        continue
    fi
    if timeout 120 "$bin" >"$log.run" 2>>"$log"; then
        if ! grep -qx 'slopcrypto-test: PASS' "$log.run"; then
            fail "$(basename "$bin") did not print the PASS line"
        fi
        # The informational throughput lines (D-094): shown, never judged.
        grep '^slopcrypto-test: info:' "$log.run" | sed "s/^slopcrypto-test:/$(basename "$bin"):/" |
            tee -a "$log"
    else
        status=$?
        fail "$(basename "$bin") exited $status"
    fi
done

# Constant time (review of #76; Stage 8 #13, D-094): the compiled code of the functions
# whose branch-freedom is claimed. Each function of the table below must have exactly
# the number of conditional branches given (the non-zero numbers are loops over public
# counts, read from the disassembly when the table was written), and every call or jump
# that leaves it must go to another function of the table, which is checked the same
# way, or to a function named in its last column. So a static helper the compiler keeps
# out of line is inspected too, and an unlisted callee, an indirect call or a missing
# function fails. A "helper" may be absent: then it is inlined and its branches are
# counted in its callers. What this does not prove: which branch is which (a loop
# branch replaced by a secret-dependent one keeps the count), memory indexing, and the
# timing of the instructions themselves (D-094, "Not guaranteed").
#   object       function              branches  kind    callees allowed besides the table
branch_table='
    fe25519.o    fe25519_cmov          0         main    -
    fe25519.o    fe25519_from_int      0         main    -
    fe25519.o    fe25519_add           0         main    -
    fe25519.o    fe25519_sub           0         main    -
    fe25519.o    fe25519_mul           0         main    -
    fe25519.o    fe25519_square        0         main    -
    fe25519.o    carry                 0         helper  -
    ge25519.o    ge25519_scalarmult    1         main    slop_wipe
    ge25519.o    ge25519_add           0         main    -
    ge25519.o    ge25519_double        0         main    -
    x25519.o     x25519_ladder         1         main    slop_wipe
    x25519.o     cswap                 0         helper  -
    aes128.o     slop_aes_sub_bytes64  0         main    -
    aes128.o     gf256_mul64           0         helper  -
    aes128.o     xtime64               0         helper  -
    aes128.o     rotl8x8               0         helper  -
    aes128.o     slop_aes128_encrypt   2         main    slop_wipe
    aes128.o     sub_bytes             4         helper  -
    aes128.o     shift_rows            0         helper  -
    aes128.o     xtime                 0         helper  -
    aes128gcm.o  slop_gf128_mul        1         main    -
    poly1305.o   slop_poly1305_final   1         main    memset,slop_wipe
    poly1305.o   block                 0         helper  -
    poly1305.o   carry_all             0         helper  -
    poly1305.o   store_le32            0         helper  -
    errno.o      __errno_location      0         main    -
    p256.o       slop_p256_public_key  5         root    ec_curve_init,memcpy,memset,slop_wipe
    p256.o       slop_p256_ecdh        6         root    ec_curve_init,ec_point_decode,memcpy,memset,slop_wipe
    p256.o       check_private_key     0         main    slop_wipe
    ecp.o        ec_scalarmult         2         main    slop_wipe
    ecp.o        ec_point_add          0         main    slop_wipe
    ecp.o        ec_point_double       0         main    slop_wipe
    ecp.o        ec_point_select       0         main    -
    ecp.o        ec_point_infinity     8         main    -
    ecp.o        ec_point_affine       2         main    slop_wipe
    ecp.o        fmul                  0         helper  -
    ecp.o        fadd                  0         helper  -
    ecp.o        fsub                  0         helper  -
    ecp.o        fcopy                 0         helper  -
    ecp.o        ec_point_is_infinity  0         helper  -
    bignum.o     bn_from_bytes         8         main    -
    bignum.o     bn_to_bytes           3         main    -
    bignum.o     bn_less_than          2         main    -
    bignum.o     bn_is_zero            4         main    -
    bignum.o     bn_select             2         main    -
    bignum.o     bn_add                2         main    -
    bignum.o     bn_sub                2         main    -
    bignum.o     bn_mod_add            2         main    -
    bignum.o     bn_mod_sub            5         main    -
    bignum.o     bn_mont_mul           10        main    -
    bignum.o     bn_mont_from          4         main    -
    bignum.o     bn_mont_invert_prime  8         main    -
    bignum.o     bn_mont_pow_public    10        main    -
    bignum.o     reduce_once           3         helper  -
'
# The ladder's branch is its loop over the 255 bits, scalarmult's the loop over 256,
# GHASH's the loop over 128; slop_poly1305_final branches only on the public length of
# the last block. slop_aes128_encrypt's two are the round loop and the column loop of
# mix_columns (inlined, with xtime); sub_bytes's four are the byte loops of loading and
# storing its two 64-bit words.
# P-256 ECDH (Stage 8 #13 part 2, D-110): everything the private key or a value derived
# from it reaches, from the two public functions down. Their own branches test NULL
# arguments and public outcomes (key in range or not, peer key valid or not, result at
# infinity or not); ec_curve_init (public constants) and ec_point_decode (the peer's
# public key, validated in variable time) are allowed callees, not checked.
# check_private_key, the point addition, doubling and select have none;
# ec_scalarmult's two are its loop over the scalar bits (entry test, back edge);
# ec_point_affine's test whether the caller wants x and y. Every bignum count is loops
# over the public limb or byte count (bn_from_bytes also tests whether a byte index is
# beyond the limbs), except bn_mont_pow_public, which also branches on each bit of its
# exponent: here only the public p - 2 of the inversion (bn_mont_invert_prime). ECDSA
# and RSA verification handle only public data and are deliberately not in this table.
# The two public functions are of kind "root": every function reachable from a root
# through the calls and jumps of the objects (relocation symbols and call targets, not
# descending into a caller's allowed callees) must be in the table, or the check fails,
# so the table cannot silently miss an out-of-line function. An inlined call is not
# visible in the object; its code is counted in its caller, and the inlined functions
# of this path are listed as helpers (fmul, fadd, fsub, fcopy, ec_point_is_infinity,
# reduce_once) from reading the source.

# Lines "F object function branches" and "E object function callee" ("*": indirect)
# from objdump -dr of one object: a call or jump leaves the function when its target,
# or the symbol of its relocation, is another function.
branch_scan='
function flush() {
    if (pending != "") { if (pending != cur) print "E", obj, cur, pending; pending = "" }
}
/^[0-9a-f]+ <[^>]+>:$/ {
    flush()
    if (cur != "") print "F", obj, cur, n + 0
    cur = $2; sub(/^</, "", cur); sub(/>:$/, "", cur); n = 0; next
}
cur == "" { next }
/^\t+[0-9a-f]+: R_X86_64_/ {
    if (pending != "") { sym = $3; sub(/[-+]0x[0-9a-f]+$/, "", sym); pending = sym; flush() }
    next
}
/^ +[0-9a-f]+:\t/ {
    flush()
    split($0, part, "\t"); split(part[2], word, " "); op = word[1]
    if (op ~ /^(j|loop)/ && op != "jmp") n++
    if (op ~ /^(j|loop|call)/) {
        if (word[2] ~ /^\*/) { print "E", obj, cur, "*"; next }
        target = $0
        if (!sub(/.*</, "", target)) { print "E", obj, cur, "*"; next }
        sub(/>.*/, "", target); sub(/\+0x[0-9a-f]+$/, "", target); pending = target
    }
}
END { flush(); if (cur != "") print "F", obj, cur, n + 0 }
'

# Reads the table, then the scan lines; prints one line per problem.
branch_judge='
FNR == NR { if (NF == 5) { want[$2] = $3; kind[$2] = $4; home[$2] = $1; allow[$2] = "," $5 "," } next }
$1 == "E" { out[$3] = out[$3] SUBSEP $4 }
$1 == "F" {
    if (($3 in found) && found[$3] != $2) dup[$3] = 1
    found[$3] = $2; count[$3] = $4; next
}
$1 == "E" { edges[++m] = $3 SUBSEP $4; next }
END {
    for (f in want) {
        if (f in dup) { print f ": defined in more than one checked object"; continue }
        if (!(f in found)) {
            if (kind[f] != "helper") print f ": not found in " home[f]
            continue
        }
        if (found[f] != home[f]) print f ": found in " found[f] ", expected in " home[f]
        else if (count[f] != want[f])
            print f " has " count[f] " conditional branch(es), expected " want[f]
    }
    for (i = 1; i <= m; i++) {
        split(edges[i], e, SUBSEP)
        if (!(e[1] in want)) continue
        if (e[2] == "*") print e[1] ": indirect call or jump"
        else if (!(e[2] in want) && index(allow[e[1]], "," e[2] ",") == 0)
            print e[1] " calls " e[2] ", which is neither checked nor allowed"
    }
    # Reachability from the roots, derived from the scanned calls and jumps.
    sp = 0
    for (f in want) if (kind[f] == "root") { reach[f] = 1; stack[++sp] = f }
    while (sp > 0) {
        f = stack[sp--]
        k = split(out[f], callee, SUBSEP)
        for (j = 2; j <= k; j++) {
            g = callee[j]
            if (g == "*" || index(allow[f], "," g ",") != 0 || (g in reach)) continue
            reach[g] = 1; stack[++sp] = g
        }
    }
    for (g in reach) {
        if (!(g in want)) print g ": reachable from a root but missing from the table"
        else print "REACHED " g
    }
}
'

scan=$LOGS/slopcrypto-branches-$stamp.txt
: >"$scan"
for object in $(printf '%s\n' "$branch_table" | awk 'NF == 5 { print $1 }' | sort -u); do
    # D-155: the P-256 error paths call the actual sloplibc TLS accessor.
    case "$object" in
        errno.o) obj=$BUILD/obj/sloplibc/src ;;
        *)       obj=$BUILD/obj/slopcrypto/src ;;
    esac
    if [ ! -f "$obj/$object" ]; then
        fail "missing object $obj/$object"
        continue
    fi
    if ! objdump -dr --no-show-raw-insn "$obj/$object" 2>>"$log" >"$scan.dis"; then
        fail "objdump failed on $object"
        continue
    fi
    awk -v obj="$object" "$branch_scan" "$scan.dis" >>"$scan"
done
rm -f "$scan.dis"
printf '%s\n' "$branch_table" | awk 'NF == 5 { print $2 }' | while read -r f; do
    awk -v f="$f" '$1 == "F" && $3 == f { print f ": " $4 " conditional branch(es)" }' \
        "$scan"
done >>"$log"
judged=$(printf '%s\n' "$branch_table" | awk "$branch_judge" - "$scan" | sort -u)
reached=$(printf '%s\n' "$judged" | grep -c '^REACHED ')
echo "functions reachable from the roots (all in the table): $reached" >>"$log"
problems=$(printf '%s\n' "$judged" | grep -v '^REACHED ')
if [ -n "$problems" ]; then
    printf '%s\n' "$problems" | while read -r line; do
        echo "slopcrypto-test: FAIL: $line" >&2
        echo "FAIL: $line" >>"$log"
    done
    failures=$((failures + $(printf '%s\n' "$problems" | wc -l)))
fi
rm -f "$scan"

# D-110 (the owners' answer 1): the test-only RSA entry with the 1024-bit minimum is
# linked into the test binaries only. The production archives must not define or
# reference it, and the public header must not declare it.
for name in $archives; do
    archive=$BUILD/lib/$name
    if [ ! -f "$archive" ]; then
        fail "missing archive $archive"
    elif ! symbols=$(nm "$archive" 2>>"$log"); then
        fail "nm failed on $archive"
    elif printf '%s\n' "$symbols" | grep -q 'rsa_verify_test_entry'; then
        fail "$(basename "$archive") contains the test-only RSA entry"
    elif ! printf '%s\n' "$symbols" | grep -q ' T rsa_verify$'; then
        fail "$(basename "$archive"): no rsa_verify, so the symbol check above proves nothing"
    fi
done
if grep -q 'rsa_verify_test_entry\|SLOPCRYPTO_RSA_TEST_ENTRY' slopcrypto/include/slopcrypto.h; then
    fail "the public header mentions the test-only RSA entry"
fi
echo "test-only RSA entry absent from both archives and the public header" >>"$log"

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: slopcrypto vectors (SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256, SHA-512, Ed25519, SHA-384, HKDF-SHA256, ChaCha20-Poly1305, AES-128-GCM, X25519, P-256 ECDH, ECDSA P-256/P-384 and RSA PKCS#1 v1.5/PSS verification) and branch checks"
    echo "when: $stamp"
    echo "binaries: $bins"
    echo "archives: $archives"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopcrypto-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slopcrypto-test: PASS; report: $report"
exit 0
