# slopcrypto decisions

Decisions that apply only to slopcrypto. Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-060 — PBKDF2 precomputes the HMAC key state; slopcrypto wipes secrets

- **Date:** 2026-12-05 · **Status:** accepted.
- **Problem:** `slop_pbkdf2_sha256` called `slop_hmac_sha256(password, …)` for each of
  the 600,000 rounds, redoing the ipad/opad key setup each time (four SHA-256
  compressions per round instead of two, and a password over 64 bytes hashed again every
  round). That makes every login slower for the defender and costs an attacker nothing.
  The PBKDF2 vectors were not from an official source (AGENTS.md §8a), and key material
  stayed on the stack.
- **Choice:** an internal `slop_hmac_sha256_key` holds the SHA-256 states after the key
  XOR ipad/opad blocks (`slopcrypto/src/hmac.h`); PBKDF2 builds it once and copies it
  per round. New public `slop_wipe()` zeroes through volatile stores; HMAC and PBKDF2
  wipe their key blocks, states and intermediates. `slopcrypto-test` adds the RFC 7914
  §11 PBKDF2-HMAC-SHA256 vectors (`passwd`/`salt` c=1 and `Password`/`NaCl` c=80000,
  dkLen=64) and a wipe test.
- **Why:** same output (all vectors unchanged), half the work: 600,000 iterations went
  from 0.41 s to 0.23 s on the x86_64 host.
- **Consequences:** the hash format and stored hashes are unchanged.

## D-066 — SHA-512 and Ed25519 go into C slopcrypto

- **Date:** 2026-12-05 · **Status:** accepted (owner, 2026-12-05).
- **Problem:** SPAM needs Ed25519 signatures (RFC 8032), which need SHA-512. slopcrypto
  is C and already has SHA-256, HMAC, PBKDF2 and `getrandom`, used by `login` and
  `passwd`. D-003 suggests Rust for crypto.
- **Options:** add them to C slopcrypto; write them in Rust inside SPAM or a Rust
  crypto crate.
- **Choice:** C slopcrypto, with the same gates as its existing code: official test
  vectors (FIPS 180-4 for SHA-512, RFC 8032 §7.1 for Ed25519, including rejection of
  non-canonical encodings and small-order points), the UBSan trap build, `make analyze`
  and constant-time handling of secret data in signing.
- **Why:** one crypto library for every component, C or Rust, with one test suite;
  SPAM calls it through FFI (D-065).
- **Implementation (Stage 8 #2, 2026-12-05):** `sha512.c`, `fe25519.c` (five 51-bit
  limbs, products in `unsigned __int128`, which GCC compiles to `mul` with no helper),
  `ge25519.c` (RFC 8032 §5.1.4 extended-coordinate formulas, §5.1.2/§5.1.3 encoding
  and decoding), `sc25519.c` (bit-serial reduction mod L with masked subtraction) and
  `ed25519.c`. Constants are computed, not typed: the SHA-512 round constants and
  initial values from the prime roots with exact integers, L's bytes from its decimal
  value, and `d`, `2d`, `sqrt(-1)` and the base point B as 51-bit limbs with exact
  integers (B's x checked against the decimal value in RFC 8032 §5.1). They are
  `const` data; `slopcrypto-test` recomputes each from its definition and decodes B's
  encoding (review of #76: the first version computed them at run time into a lazy
  cache and fell back to the identity if B failed to decode).
  - API: `slop_ed25519_public_key(seed, pk)`, `slop_ed25519_sign(seed, msg, len, sig)`
    and `slop_ed25519_verify(pk, msg, len, sig)` returning 1 or 0. Signing derives the
    public key itself instead of taking it from the caller, because signing with a
    mismatched public key reveals the private key.
  - Verification is cofactorless ([S]B = R + [k]A, compared as encodings) and strict:
    S must be below L (RFC 8032), and the public key and R must be canonical, on the
    curve and not of small order. Without the small-order check a signature with
    R = B and S = 1 verifies for every message under the identity key; the test
    suite has that forgery as a case. A key of mixed order (small-order component
    plus a prime-order one) is not rejected: key generation never produces one, and
    signing under such a key still needs the discrete logarithm of its prime-order
    part, so accepting it gives nobody more than the key's owner already has.
  - Secret data (the clamped scalar, the nonce, intermediate points) never decides a
    branch or a memory index: the scalar multiplication always doubles and adds and
    keeps the sum through a mask, and the reduction mod L always subtracts and keeps
    the result through a mask. This is by construction; timing has not been measured.
    `slopcrypto-test.sh` checks the compiled code: the field select has no
    conditional branch and the scalar multiplication exactly one (its loop), so a
    compiler turning the mask back into a branch fails the test. What counts as secret
    is listed in `ed25519-internal.h`; secrets and the intermediate points of a scalar
    multiplication are wiped with `slop_wipe` after use.
  - Review of #76 also made `sc25519_reduce` abort on an input over 68 bytes (it used
    to reduce a prefix silently) and made signing safe when the signature buffer
    overlaps the message (it is built locally and copied out at the end); both have
    regression tests that failed before the change.
  - Vectors: the RFC 8032 §7.1 set is extracted from the RFC text by a script, and 64
    more keys and signatures come from OpenSSL (through Python `cryptography`), an
    independent implementation; both generated headers are committed and `make check`
    needs neither tool.
- **Consequences:** like the rest of slopcrypto, it has had no independent review and
  is never described as secure or production-ready (AGENTS.md §8a).

## D-094 — HTTPS: TLS 1.3 scope, and its primitives in C slopcrypto

- **Date:** 2026-12-06 · **Status:** decisions 1–6 accepted (owner, 2026-12-06); the
  implementation choices of part 1 below are the agent's, inside those decisions.
  Revised the same day after the review of pull request #107 (argument checks, the
  X25519 errno, aliasing rules, the branch check, the HKDF cross-checks, open
  questions).
- **Problem:** Stage 8 #13 needs an original TLS 1.3 client with certificate
  validation (ROADMAP.md criterion 11). Which cipher suites, key exchanges and
  certificate signatures it supports, where trust comes from, and where the code lives
  are the owners' decisions.
- **Owner decisions (2026-12-06):**
  1. Cipher suites TLS_AES_128_GCM_SHA256 and TLS_CHACHA20_POLY1305_SHA256.
  2. Key exchange X25519 and P-256 (secp256r1).
  3. Certificate signatures RSA and ECDSA P-256/P-384, in addition to Ed25519.
  4. No certificate authorities are shipped: an administrator or user adds CA files,
     plus a per-repository `--ca FILE`.
  5. No revocation checking.
  6. The primitives live in C slopcrypto; the TLS protocol and X.509 parsing are a
     separate Rust library `sloptls/`, used by `spam`.
  Agreed assumptions: TLS 1.3 only; no session resumption, 0-RTT or client
  certificates.
- **Parts:** (1, this entry's implementation) SHA-384, HKDF-SHA256, ChaCha20-Poly1305,
  AES-128-GCM and X25519 in slopcrypto; (2) P-256 ECDH, ECDSA P-256/P-384 and RSA
  verification; (3) `sloptls/`: X.509, the handshake (RFC 8448 traces) and records.
- **Implementation of part 1 (agent's choices):**
  - Public interface, all in `slopcrypto.h`: `slop_sha384`;
    `slop_hkdf_sha256_extract`/`_expand`; `slop_chacha20_poly1305_seal`/`_open`;
    `slop_aes128_gcm_seal`/`_open`; `slop_x25519` and `slop_x25519_public_key`. Every
    one but `slop_sha384` returns `int` and checks its arguments.
    ChaCha20, Poly1305, the AES block function and GHASH stay internal (their
    headers in `slopcrypto/src/`, used white-box by the tests): the TLS library needs
    only the AEADs, and a smaller surface leaves less to misuse. The AEAD calls take the
    raw key and do the key setup per call (one TLS record), so callers hold no expanded
    key state to wipe. HKDF-Expand-Label is TLS framing and goes to `sloptls/`.
  - Conventions as in the rest of slopcrypto: `int` functions return 0 or -1 with
    errno. EINVAL is a caller's error: a NULL pointer (with a length, where a length
    goes with it), an out-of-range length or counter overflow; nothing is written
    then. EBADMSG is bad data from the peer: an AEAD tag that does not match (the
    output buffer is then zeroed), and an all-zero X25519 shared secret (a peer value of
    small order, which RFC 8446 section 7.4.2 requires the handshake to refuse with an
    alert; `out` is then all zero). Using EBADMSG for both keeps the existing meaning
    "the peer's data is invalid" and lets the TLS layer tell the alert case from a
    programming error.
  - Aliasing, stated per function in `slopcrypto.h`: AEAD text output may be exactly
    the text input (in place) and must not overlap it otherwise, nor `key`, `nonce`,
    `aad` or `tag`; seal's `tag` must not overlap any other argument (seal writes the
    ciphertext before it reads `aad`, so AAD inside the output would be authenticated
    after being overwritten). HKDF-Extract output may overlap the salt and the IKM;
    HKDF-Expand output may overlap the PRK but not `info`; X25519 output and SHA-384
    output may overlap their inputs. Each permitted overlap is tested.
  - Limits, each refused before any memory is touched: ChaCha20-Poly1305 texts of
    at most (2^32 − 1) × 64 bytes (RFC 8439: the 32-bit block counter starts at 1 and
    never wraps); AES-128-GCM texts of at most 2^36 − 32 bytes and AAD of at most
    2^61 − 1 bytes (SP 800-38D section 5.2.1.1); HKDF output 1 to 255 × 32 bytes and a
    PRK of at least 32 bytes (RFC 5869). Only 96-bit nonces and 128-bit tags.
  - SHA-384 shares the SHA-512 core (`sha512.c`): its own initial value, computed
    from the definition with exact integer square roots, and output truncated to six
    words. HMAC-SHA-384/HKDF-SHA-384 are not added: the existing HMAC is SHA-256-only,
    and neither chosen suite needs them; SHA-384 is for certificate signatures.
  - X25519 reuses the Ed25519 field arithmetic `fe25519.c` (the field is the same,
    RFC 7748 section 4.1) and adds the RFC's Montgomery ladder with a masked swap.
    Non-canonical u values and bit 255 are handled as RFC 7748 requires (reduced,
    ignored).
  - **Secret-independent timing, by construction, not measured.** No branch or
    memory index depends on keys, plaintext-derived secrets or shared secrets:
    - AES: no lookup tables. SubBytes is computed from its definition (inverse in
      GF(2^8) as x^254 by an addition chain of eleven multiplications, then the affine
      map) on all eight byte lanes of a 64-bit word at once with shifts, ANDs, XORs and
      multiplications by constants; MixColumns uses a masked xtime. This is our own
      arithmetic construction from FIPS 197 section 5.1.1, not a published bitsliced
      circuit. The cost: about 6 MB/s for AES-128-GCM against about 409 MB/s for
      ChaCha20-Poly1305 — but those two figures were measured natively on the arm64
      development host with clang -O2, not on the x86_64 GCC build Slopinux ships.
      `slopcrypto-test` therefore prints one informational line per AEAD (seal of
      1 MiB on the monotonic clock, never a pass/fail condition), so the CI log on
      real x86_64 hardware gives the shipped figure. A number from an emulator (QEMU
      TCG, Rosetta) says nothing about real hardware and is not recorded.
    - GHASH: the bit-serial multiplication of SP 800-38D section 6.3 (Algorithm 1)
      with the conditional XOR and reduction done through masks; no tables of
      multiples of H.
    - ChaCha20 and Poly1305 are add/rotate/XOR and 26-bit-limb arithmetic; the
      Poly1305 final reduction computes h − p and selects with a mask, written out
      without loops.
    - X25519: 255 ladder steps, masked swaps.
    - AEAD decryption computes the tag first, compares it with
      `slop_constant_time_equal`, and decrypts only when it matches.
    - Secrets (key schedules, keystream blocks, one-time keys, H, the GHASH and
      Poly1305 state, ladder values) are wiped with `slop_wipe` after use.
  - **What the disassembly check proves** (`scripts/tests/slopcrypto-test.sh`, run by
    `make slopcrypto-test-run`, on the objects GCC built for this host): for a table
    of 25 functions — the ones whose branch-freedom this entry and D-066 claim, plus
    their out-of-line helpers (`fe25519_cmov`, `_from_int`, `_add`, `_sub`, `_mul`,
    `_square` and `carry`; `ge25519_scalarmult`, `_add`, `_double`; `x25519_ladder`
    and `cswap`; `slop_aes_sub_bytes64`, `gf256_mul64`, `xtime64`, `rotl8x8`,
    `slop_aes128_encrypt`, `sub_bytes`, `shift_rows`, `xtime`; `slop_gf128_mul`;
    `slop_poly1305_final`, `block`, `carry_all`, `store_le32`) — each has exactly the
    expected number of conditional branches, and every call or jump that leaves it
    goes to another function of the table (checked the same way) or to `slop_wipe` or
    `memset`, named per function. An indirect call, an unlisted callee (including a
    compiler clone such as `gf256_mul64.part.0`) or a missing function fails, so a
    helper the compiler keeps out of line is always inspected. The expected numbers
    are: zero for the field functions, `cswap`, the S-box and its helpers; one for the
    ladder (its loop over 255 bits), the scalar multiplication (256 bits), GHASH
    (128 bits) and `slop_poly1305_final` (the public test for a partial last block);
    two for `slop_aes128_encrypt` (the round loop and MixColumns' column loop, with
    `mix_columns` and `xtime` inlined); four for `sub_bytes` (the byte loops loading
    and storing its two words). Mutants outside the repository (not committed): a
    branch in a helper forced out of line (`xtime64`), a branch in the Poly1305 select
    and a branch in `cswap` each pass the earlier check (which counted branches only
    inside five named functions) and fail this one; an early return in `gf256_mul64`
    fails both.
  - **Not guaranteed:**
    - Which branch is which: a loop branch replaced by a secret-dependent one keeps
      the count and passes. The non-zero counts were attributed by reading the
      disassembly when the table was written.
    - Memory indexing is not checked at all; the absence of secret-indexed loads
      rests on the source (no tables) only.
    - Functions outside the table are not checked: among them the AES key schedule
      (`slop_aes128_init`), ChaCha20 (`slop_chacha20_block`, `_xor`), the Poly1305
      block loop (`slop_poly1305_update`), the GCM and AEAD glue (`ctr`,
      `ghash_absorb`, `compute_tag`), the field inversion (`power`) and encoding
      (`fe25519_to_bytes`). Their branches are, by the source, on public lengths and
      loop counters. `slop_wipe` and `memset` loop over public lengths.
    - The expected counts hold for the GCC of the build host (D-009, DEPENDENCIES.md);
      another compiler or version may change them and makes the check fail until a
      person re-reads the disassembly.
    - That multiplications by constants and the 64×64 multiply take data-independent
      time on every x86_64 CPU (true of the implementations known to us, not
      measured); timing has not been measured at all.
    - Register and stack spills are not wiped. In particular `gf256_mul64`'s array
      `a_x[8]`, which holds S-box intermediates of the key and the state, is not
      wiped: in the current build it lives only in registers (no stack slot), and
      wiping it with `slop_wipe` would force it into memory and add a call to the
      branch-checked S-box. The callee-saved registers it pushes hold its callers'
      values.
    - No hardware AES instructions are used.
  - Vectors are typed in from the documents, the source named beside each: FIPS 180-4
    examples (SHA-384), RFC 5869 A.1–A.3, RFC 8439 2.1.1–2.8.2 and A.1–A.5, FIPS 197
    appendices A.1 (key expansion words), B and C.1, the GCM specification's test cases
    1–4 with their intermediate H, X and GHASH values, RFC 7748 sections 5.2 (1 and
    1,000 iterations) and 6.1. RFC 8439's hex dumps were converted to C strings
    mechanically (`tests/slopcrypto/gen/extract-rfc8439.py` lists them from the RFC
    text); everything else was typed. The 1,000,000-iteration X25519 value takes about
    36 s natively, so it was checked once on the host (matching) and is not in the
    suite. More cases from independent implementations are generated by
    `tests/slopcrypto/gen/gen-tls-cases.py` into the committed `tls-cases.h`: both
    AEADs over every combination of 12 text and 6 AAD lengths (AAD only, empty, and
    non-block lengths) and 16 X25519 key pairs from OpenSSL's libcrypto through Python
    ctypes; 8 HKDF cases (PRK and output) and 6 HKDF-Expand cases with PRKs of 33 to
    200 bytes from OpenSSL's own HKDF (the `openssl kdf` command), each also
    recomputed in the generator from RFC 5869 with Python's `hmac`, which must agree;
    and 11 SHA-384 lengths from Python `hashlib`. The tests are split by primitive
    into `tests/slopcrypto/slopcrypto-test-tls*.c`.
- **Answered by the owner on 2026-12-06** (asked as follow-up questions after the
  review of PR #107; each answer keeps the behaviour as implemented, and no open
  question remains for part 1):
  1. **AES-128-GCM speed: accepted.** The table-free software AES above stays (about
     6 MB/s on the arm64 host; the x86_64 figure comes from the CI log), and the TLS
     client is to prefer ChaCha20-Poly1305. The CPU's AES instructions and a faster
     table-free software AES were the alternatives.
  2. **Reachability of the raw internals: left as it is.** `slop_chacha20_*`,
     `slop_poly1305_*`, `slop_aes*`, `slop_gf128_mul` and `x25519_ladder` keep external
     linkage (the white-box tests call them) and stay out of the public header, like
     the existing `fe25519_*`/`ge25519_*`. No visibility rule or link-time check.
  3. **HKDF-Expand with an output length of 0 stays refused** with EINVAL.
- **Consequences:** like the rest of slopcrypto this code has had no independent
  review and is never described as secure or production-ready (AGENTS.md §8a).
  AES-128-GCM is slow (accepted by the owner, answer 1). Validation of part 1 is recorded in
  STATUS.md.

## D-110 — Public-key primitives in slopcrypto: P-256 ECDH, ECDSA and RSA verification

- **Date:** 2026-12-07 · **Status:** implementation choices are the agent's, inside the
  owners' decisions of D-094; what is accepted (key sizes, exponent, hash pairs,
  encodings) is the owners' decision of 2026-12-07, recorded under *Owner answers*.
  (The number: D-098 to D-101 are taken on `main`, so this entry is D-110.)
- **Problem:** D-094 part 2: the TLS 1.3 client needs P-256 key exchange (RFC 8446
  sections 4.2.7, 4.2.8.2, 7.4.2) and, for CertificateVerify and X.509, ECDSA over
  P-256/P-384 and RSA signature verification.
- **Implementation (agent's choices):**
  - Public interface, in `slopcrypto.h`: `slop_p256_public_key`, `slop_p256_ecdh`,
    `slop_ecdsa_p256_sha256_verify`, `slop_ecdsa_p384_sha384_verify`,
    `slop_rsa_pkcs1_v15_verify` and `slop_rsa_pss_verify`. Verification only: no
    signing, no RSA private-key operation, no encryption. The internals (`bignum.h`,
    `ecp.h`, `rsa.h` in `slopcrypto/src/`) keep external linkage for the white-box
    tests and stay out of the public header, as D-094 settled for part 1.
  - Errors, following part 1's convention (0 or -1 with errno): `slop_p256_ecdh` gives
    EBADMSG for bad data from the peer (a key not in uncompressed form, a coordinate
    >= p, a point off the curve, a result at infinity: RFC 8446 requires an
    illegal_parameter alert, as for X25519's low-order values) and EINVAL for the
    caller's errors (NULL, a private key outside [1, n − 1]); the output is zeroed on
    every error with valid pointers. The verification functions give EBADMSG when the
    signature does not verify (r or s out of range, wrong RSA signature length,
    signature >= modulus, bad encoding, mismatch) and EINVAL when the key cannot be
    used (malformed or off-curve EC key; RSA modulus or exponent outside the policy;
    unknown hash; NULL): the key comes from a certificate, so EINVAL there means "this
    key is unusable", which the X.509 layer reports differently from a bad signature.
    Internally `ecdsa_verify_digest` and `rsa_verify` return a distinct reason for each
    failure, so the tests check why an input is refused, not only that it is.
  - Aliasing (stated in `slopcrypto.h`): the ECDH outputs may overlap any input (they
    are written last); verification only reads, so its inputs may overlap freely.
  - Files: `bignum.c` (bounded integers), `ecp.c` (P-256/P-384 points), `p256.c`
    (key pairs, ECDH), `ecdsa.c`, `rsa.c`.
  - Numbers: arrays of 64-bit limbs, at most 64 (4,096 bits), the limb count passed
    explicitly. Products in `unsigned __int128` (the x86_64 `mul`, no helper), no
    division anywhere. Modular multiplication is Montgomery's, interleaved limb by
    limb; one implementation serves the P-256 and P-384 fields and orders and every RSA
    modulus. R mod m comes from doubling 2^(bits−1), R² mod m from 64 more doublings and
    a short Montgomery power, so no division or precomputed table is needed. The curve
    constants p, n, b, G are converted from RFC 5903 section 3 by the committed
    `tests/slopcrypto/gen/extract-rfc-pubkey.py` (the test recomputes p from its
    formula, checks G on the curve and n G = O); the Montgomery constants are computed
    from them on every call (no cache).
  - Curves: Jacobian coordinates with formulas derived in `ecp.c` from the affine group
    law of SEC 1 2.2.1 (a = −3). `ec_point_add` always computes the sum and the doubling
    and selects among sum, 2p, p and q with masks, so it is correct for p = q, p = −q
    and the point at infinity without a branch. Public keys are accepted only in the
    uncompressed form 0x04 ‖ X ‖ Y (TLS 1.3 requires it); validation is SEC 1 3.2.2.1
    (coordinates below p, on the curve; cofactor 1 makes that sufficient).
  - P-256 private keys: 32 big-endian bytes from the caller (from `slop_getrandom`,
    like X25519's scalar), which must be in [1, n − 1]; otherwise EINVAL and the caller
    draws new bytes (probability below 2^−32): the rejection method of FIPS 186-5 A.2.2
    / SEC 1 3.2.1, with no reduction of a secret.
  - ECDSA (FIPS 186-5 6.4.2, SEC 1 4.1.4): r and s are fixed-width big-endian (DER is
    the X.509 layer's job), each in [1, n − 1]; the digest is truncated to the bit
    length of n and reduced once; u1 G + u2 Q at infinity fails; x is reduced mod n
    before the comparison. The double scalar multiplication interleaves the bits of u1
    and u2 (variable time: all inputs are public) on the same masked addition.
  - RSA (RFC 8017): the policy is one block in `slopcrypto.h`
    (`SLOP_RSA_MIN_MODULUS_BITS` 2048, `SLOP_RSA_MAX_MODULUS_BITS` 4096,
    `SLOP_RSA_PUBLIC_EXPONENT` 65537, hashes SHA-256/384/512) and is checked before any
    arithmetic: modulus minimally encoded (no leading zero byte), odd, of an accepted
    bit length (any length in the range); exponent exactly 01 00 01; signature exactly k
    bytes and below n. PKCS#1 v1.5 builds the entire expected block
    00 01 FF…FF 00 ‖ DigestInfo ‖ H (DER with NULL parameters, the RFC 8017 9.2
    prefixes) and compares all k bytes, so trailing data, short padding, other
    DigestInfo encodings and garbage are refused. PSS uses MGF1 with the message hash
    and a salt as long as the hash (RFC 8446 4.2.3), with every check of
    EMSA-PSS-VERIFY including emLen = k − 1 when the modulus bit length is 1 mod 8. The
    same functions serve `rsa_pss_rsae_*` and `rsa_pss_pss_*`; which X.509 key types map
    to them is the X.509 layer's decision.
  - **Which code is secret-dependent.** Only P-256 key generation and ECDH handle a
    secret (the private key and everything derived from it). That path is constant time
    by construction, not measured: the range check uses masks, `ec_scalarmult` runs 256
    double/add/masked-select steps for every scalar, the bignum functions branch only on
    the public limb count, and the inversion to affine coordinates is Fermat's with the
    public exponent p − 2. It is in the branch table of `slopcrypto-test.sh` (part 1's
    table, D-094): from `slop_p256_public_key` and `slop_p256_ecdh` down to every bignum
    function they reach, each with its exact count of conditional branches and its
    allowed callees (`ec_curve_init` on public constants and `ec_point_decode` on the
    peer's public key are allowed, not checked). This table is for GCC's output; the
    build by slopcc's tools has a list of its own since 2026-12-19 (owners' decision,
    D-149 choice 4). The two public functions are marked
    as roots: the check derives the set of functions reachable from them from the
    objects' calls, jumps and relocations (not descending into allowed callees) and
    fails when a reachable function is missing from the table (20 reachable today), so
    the claim "every function the secret reaches is in the table" holds by construction
    for out-of-line code; inlined functions are counted in their callers and listed as
    helpers from the source (`ec_point_is_infinity`, `fmul`, `fadd`, `fsub`, `fcopy`,
    `reduce_once`). Mutants in a scratch copy: a branch on the scalar bit in
    `ec_scalarmult` and a short-circuit range check in `check_private_key` each made
    the table fail ("ec_scalarmult has 3 conditional branch(es), expected 2";
    "check_private_key has 2 … expected 0"); deleting the `bn_mont_from` row made it
    fail twice ("bn_mont_from: reachable from a root but missing from the table" and
    "ec_point_affine calls bn_mont_from, which is neither checked nor allowed").
    Wiping, for parity with `x25519.c`'s ladder: `ec_scalarmult` (its copy of the
    point, the accumulator and the sum), `ec_point_add` and `ec_point_double` (every
    coordinate temporary and intermediate point), `ec_point_affine` (the inverses) and
    `check_private_key` (the scalar) wipe with `slop_wipe` (volatile stores the compiler
    keeps). Not wiped: the limb buffers inside the bignum functions (`bn_mont_mul`'s
    accumulator, `reduce_once`'s difference, `bn_mont_pow_public`'s power), as
    `fe25519.c`'s field functions are not wiped either; wiping there would double the
    cost of every multiplication. Registers and stack spills are not wiped. **ECDSA and RSA
    verification handle only public data, are not constant time and are deliberately
    not in the table** (the ECDSA double scalar multiplication branches on u1 and u2;
    `ec_point_decode` returns early). Not guaranteed: what other compilers emit, and
    data-independent timing of `mul` on every CPU; timing has not been measured.
  - Not done: P-384 ECDH, compressed points, signing of any kind, RSA keys outside the
    policy. Performance is modest (generic limb loops): under the emulated test VM one
    P-384 verification takes about 8 ms; native x86_64 is several times faster.
  - Vectors: RFC 5903 8.1 (P-256 ECDH) and 8.2 (P-384 i G, r G, r i G through the
    internal multiplication); RFC 6979 A.2.5 and A.2.6 (U = x G and the SHA-256/384/512
    signatures of "sample" and "test" as verification vectors; the non-matching hashes
    through the digest-level function, which exercises truncation and short digests),
    converted from the RFC text by `extract-rfc-pubkey.py`. There is no short official
    RSA vector inside the accepted sizes (RFC 8448's RSA key has 1,024 bits), so RSA
    rests on cross-checks: `tests/slopcrypto/gen/gen-pubkey-cases.py` produces
    `pubkey-cases.h` from OpenSSL (the `openssl` command) and an exact-integer Python
    model written from the same specifications: bignum results for 1–64 limbs, 12
    OpenSSL ECDH pairs, 16 OpenSSL ECDSA signatures, ECDSA edge cases on chosen digests
    (the last addition a doubling, the sum at infinity, x >= n reduced, small s and
    s + n, e = 0, e = n, long and short digests, keys out of range or off the curve, r
    and s at 0, n, n + 1, 2^bits − 1), RSA keys of 2,048, 2,049, 2,050, 3,072 and 4,096
    bits with PKCS#1 v1.5 and PSS signatures for each hash, keys of 2,051–2,055 bits for
    the PSS top-bit classes, keys of 1,024, 2,047 and 4,097 bits, and malformed
    encodings signed with the private exponent (131 RSA rows). The
    generator records what happened in the header it writes: the committed run used
    "OpenSSL 4.1.1 1 Dec 2026" (`openssl version`), whose `genpkey` returned a modulus
    one bit short for 2,049, 2,051, 2,053, 2,055 and 4,097 bits; those keys come from
    the model's Miller–Rabin primes and are handed to OpenSSL to sign with. OpenSSL is
    also the oracle for every RSA row: `openssl pkeyutl -verify` (PKCS#1 v1.5, or PSS
    with salt length = digest length and MGF1 of the same hash) must accept exactly the
    rows expected valid; the generator stops on any disagreement except a named,
    counted exception class. In the committed run it agreed on 128 of 131 rows; the 3
    exceptions are the 1,024-, 2,047- and 4,097-bit keys, which OpenSSL verifies and
    the owners' answer 1 refuses. OpenSSL refused the DigestInfo without NULL and the
    BER long-form length, as D-110 does. PSS top bits: of the 8 emLen − emBits masked
    bits only the lowest can ever be set, because RSAVP1 gives m < n < 2^modBits; it is
    tested for every class from 1 to 7 masked bits (2,048 and 2,050–2,055 bits).
  - Test-only RSA entry (for RFC 8448's 1,024-bit key, the owners' answer 1): the Makefile
    compiles `slopcrypto/src/rsa.c` a second time with `-DSLOPCRYPTO_RSA_TEST_ENTRY`
    into `rsa-test-entry.o`, linked only into the test binaries. That object defines no
    public function and one symbol, `rsa_verify_test_entry` (internal `rsa.h`), with a
    minimum of 1,024 bits instead of 2,048; everything else is the same source.
    `libslopcrypto.a` and `libslopcrypto-ubsan.a` are built from the normal compilation
    only; `slopcrypto-test.sh` fails if either archive defines or references
    `rsa_verify_test_entry` (and checks that it does define `rsa_verify`, so the check
    is not vacuous) or if `slopcrypto.h` mentions it. A mutant that added the object to
    the archive failed that check in both archives. A test binary of another component
    (sloptls in part 3) reaches it the same way: compile `rsa.c` with the macro into the
    test binary, declare `rsa_verify_test_entry` (or include `slopcrypto/src/rsa.h`).
- **Owner answers (2026-12-07, relayed by the project member who forwards the owners'
  decisions).** Each is pinned by tests on both sides of the line, named "D-110 answer
  N" in `slopcrypto-test-pubkey-rsa.c` and `-ecdsa.c`; the code already behaved this way
  except answer 1's test-only entry, which was added.
  1. RSA keys only from 2,048 to 4,096 bits. RFC 8448's 1,024-bit test key does not
     change that; tests may bypass the limit through the test-only entry above, which
     production code cannot reach. Tests: 2,048 and 4,096 bits accepted; 1,024, 2,047
     and 4,097 refused (EINVAL); the test entry accepts 1,024 and 2,047 and still
     refuses 4,097.
  2. RSA public exponent only 65,537. Tests: 01 00 01 accepted; 3, 65,539, 2^24 + 1 and
     00 01 00 01 refused (EINVAL).
  3. ECDSA only as P-256 with SHA-256 and P-384 with SHA-384; mixed pairs refused. The
     public functions take no hash parameter. Tests: RFC 6979's matching signatures
     accepted; its P-256/SHA-384 and P-384/SHA-256 signatures refused (EBADMSG) by the
     public functions while the internal digest-level check shows them valid.
  4. PKCS#1 v1.5 DigestInfo without the NULL parameter refused. Tests: the model
     encoding with NULL accepted; without NULL, and with a BER long-form length,
     refused (EBADMSG).
  5. RSA-PSS with a salt length other than the hash length, or an MGF1 hash other than
     the message hash, refused. Tests: OpenSSL's PSS with salt = digest accepted; salt
     lengths 0, 20, 33 and maximum, and MGF1 with SHA-512 under SHA-256, refused
     (EBADMSG).
  6. Compressed EC points refused, uncompressed only. Tests: the RFC 6979 keys
     accepted uncompressed; their compressed forms (33/49 bytes, and the 02/03 prefix
     in a buffer of the uncompressed length) refused by ECDSA (EINVAL) and by P-256
     ECDH (EBADMSG).
  Against RFC 8446: no conflict found. TLS 1.3 requires uncompressed key shares
  (4.2.8.2), salt = digest length for RSA-PSS signatures (4.2.3), fixed curve/hash
  pairs for its ECDSA schemes (4.2.3), and mandates rsa_pkcs1_sha256 (certificates),
  rsa_pss_rsae_sha256 and ecdsa_secp256r1_sha256 (9.1), all supported; it sets no
  minimum RSA size that the 2,048-bit floor would contradict. A certificate chain
  using a smaller key, another exponent or a mixed pair will be refused by design.
- **Consequences:** like the rest of slopcrypto this code has had no independent
  review and is never described as secure or production-ready (AGENTS.md §8a).
  Validation is recorded in STATUS.md.
