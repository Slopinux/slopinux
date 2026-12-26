# slopcrypto status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### slopcrypto

- **State:** UNIT-TESTED
- **Implemented:** SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256, `getrandom`, constant-time comparison (Stage 6 #5a), public streaming SHA-256 (D-096); SHA-512 and Ed25519 key derivation, signing and strict verification (Stage 8 #2, D-066: cofactorless, rejects S >= L, non-canonical encodings and small-order keys and R); TLS 1.3 primitives (Stage 8 #13 part 1, D-094): SHA-384, HKDF-SHA256, ChaCha20-Poly1305 and AES-128-GCM seal/open (tag checked before decryption, zeroed output on failure), X25519 refusing all-zero secrets (EBADMSG); public-key primitives (Stage 8 #13 part 2, D-110): P-256 key pairs and ECDH (EBADMSG for bad peer keys, zeroed output), ECDSA P-256/SHA-256 and P-384/SHA-384 verification, RSA PKCS#1 v1.5 and PSS verification (2,048–4,096 bits, e = 65537) on a bounded Montgomery bignum; the declarations for Rust, the crate `slopcrypto` in `slopcrypto/rust/` (D-263); `slopcrypto-test`, its UBSan-trap build and `slopcrypto-rust-test` pass the ELF audit
- **Missing:** P-384 ECDH, signing, RSA outside the D-110 policy (by design)
- **Builds:** ok 2026-12-06 (ELF audits)
- **Tests:** `slopcrypto-rust-test`: the layout of `Sha256Ctx` in C and Rust, and SHA-256 of "abc" through the crate (D-263); `slopcrypto-test` vectors: FIPS 180-4 SHA-256 (empty, abc, two-block, one-million-a), RFC 4231 HMAC cases 1-4/6 with the official case 4 message, RFC 7914 §11 PBKDF2-HMAC-SHA256 (c=1 and c=80000, dkLen=64), hashlib-computed PBKDF2 c=1/2/4096 and empty-salt, 40-byte and embedded-NUL outputs, error paths, getrandom and constant-time compare; FIPS 180-4 SHA-512 examples and padding boundaries; RFC 8032 §7.1 Ed25519 vectors (TEST 1, 2, 3, 1024, SHA(abc)), 64 OpenSSL cross-check vectors and the rejection cases of D-066; streaming SHA-512 in 1-, 63-, 127-, 129- and 1000-byte chunks; the curve constants against their definitions; signing into an overlapping buffer; the abort on an over-long reduction input; a disassembly check that the field select is branch-free and the scalar multiplication branches only on its loop; normal and UBSan-trap builds (0.16 s / 0.28 s); `make analyze` clean; report in `build/reports/slopcrypto-*.txt`; TLS primitives (D-094): the published vectors of FIPS 180-4, RFC 5869, RFC 8439, FIPS 197, the GCM specification and RFC 7748 (5.2 to 1,000 iterations, 6.1), OpenSSL/hashlib cross-checks (`tls-cases.h`, HKDF from OpenSSL's own HKDF), AEAD single-bit rejections, small-order X25519 values, streaming/round-trip/limit/overlap checks, untouched buffers after EINVAL, branch and call checks of 25 functions (ladder, scalar multiplication, field functions, S-box and helpers, AES encryption, GHASH, Poly1305 final, D-094); informational AEAD throughput lines; public-key primitives (D-110): RFC 5903 8.1/8.2 and RFC 6979 A.2.5/A.2.6 vectors, OpenSSL and exact-integer-model cross-checks (`pubkey-cases.h`) with the failure reason of every negative case, single-bit changes of signatures, messages and keys, the group law, and the ECDH path in the branch table; local VM run only so far, `make check` in CI
- **Known problems:** not independently reviewed; PBKDF2 reuses the HMAC key state (D-060: 600,000 iterations 0.23 s on the host) and `slop_wipe` clears key material; Ed25519 and TLS-primitive timing independence is by construction (no secret-dependent branch or index) and branch-checked in the disassembly for the listed functions only, not measured (D-094 "Not guaranteed"); table-free AES-128-GCM is slow (about 6 MB/s, D-094); the P-256 ECDH path is constant time by construction only (D-110), ECDSA/RSA verification are not constant time (public data); the generic limb loops are slow (about 8 ms per P-384 verification under TCG)

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. Independent review (none so far).
2. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-263).
   What has to change before the files are removed here is
   [listed](../DECENTRALIZATION.md#what-still-ties-slopcrypto).
