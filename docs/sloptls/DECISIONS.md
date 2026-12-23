# sloptls decisions

Decisions that apply only to sloptls. Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-115 — sloptls part 3: X.509 parsing, chain validation and host names

- **Date:** 2026-12-07 (amended 2026-12-11) · **Status:** the owners' decisions below
  are binding, including their answers of 2026-12-07 to every former open question (O-1
  to O-17, A to H; fix round 2) and of 2026-12-11 to questions 140, 141 and 189 (fix
  round 3); the implementation choices are the agent's, inside them.
  (D-110 to D-139 are reserved for Stage 8 #13; this entry is D-115.)
- **Problem:** Stage 8 #13 part 3 (D-094): the TLS client needs to parse the server's
  certificates, validate the chain against trust anchors the user supplies, and check
  the host name, before part 4 (TLS 1.3 records and handshake, RFC 8448 traces) and
  part 5 (`https://` in `spam`, `--ca FILE`) can use it.
- **Owners' decisions in force:** D-094 (TLS 1.3 only; certificate signatures and keys
  RSA, ECDSA P-256/P-384 and Ed25519; no CA certificates shipped, trust anchors only
  from a file the user names; no revocation checking; primitives in C slopcrypto, TLS
  and X.509 in Rust `sloptls/`) and D-110 (RSA keys 2,048–4,096 bits; exponent 65537
  only; ECDSA only P-256/SHA-256 and P-384/SHA-384; PKCS#1 v1.5 DigestInfo without NULL
  refused; RSA-PSS only with salt = hash length and MGF1 of the message hash;
  uncompressed EC points only).
- **Owner answers for this part (2026-12-07, relayed by the project member who forwards
  the owners' decisions):**
  1. Host name check: subjectAltName only, never the Common Name; a wildcard only as
     the whole leftmost label; IP-address hosts match iPAddress entries.
  2. Chains containing a SHA-1 signature or an RSA key under 2,048 bits are refused.
  3. A CA certificate with name constraints: the chain is refused with a clear error
     (name constraints are not implemented, and are never ignored).
  4. Longest accepted chain: 8 certificates.
  5. Validity dates are checked strictly against the clock, with no tolerance.
  6. A server certificate that is itself in the trust-anchor file (self-signed or
     pinned) is accepted if the host name matches.
  7. Not in the first version: session resumption, 0-RTT, client certificates, OCSP
     stapling.
  8. Accepted assumptions: unknown critical extensions refuse the chain; the CA flag
     (basicConstraints), path length, key usage and the server-authentication purpose
     (extendedKeyUsage) are enforced.
  Each is pinned by tests on both sides of the line (`tests/sloptls/`, the generated
  chain cases in particular).
- **Why Rust (AGENTS.md §4):** sloptls parses hostile input from the network
  (certificates now, TLS records next) and keeps intricate state (the handshake); D-094
  put TLS and X.509 in Rust. Overflow checks are on in every build (D-065).
- **Linking model:** as for `spam` (D-065): `sloptls/` is an rlib built by `rustc`
  without Cargo (`build/lib/libsloptls.rlib`); programs link it with the sloplibc crate,
  `libslopcrypto.a` and `libsloplibc.a` through `RUST_PROGRAM`. The slopcrypto functions
  are declared by hand in the shared FFI crate `sloplibc/rust/ffi.rs` (ECDSA P-256/P-384,
  RSA PKCS#1 v1.5/PSS added, matching `slopcrypto.h`; Ed25519 was there), with
  `EINVAL`/`EBADMSG`. All `unsafe` in sloptls is in `verify.rs`, one SAFETY comment per
  block.
- **Implementation choices (agent's):**
  - Modules as listed in docs/sloptls/README.md §1; parsing borrows from the input and never
    copies; nothing recurses on input.
  - A certificate whose algorithm or key is merely not accepted (SHA-1, DSA, a 1,024-bit
    RSA key) still parses; the reason is kept and validation reports it. Reason: RFC 5280
    appendix C and RFC 8448 certificates stay readable, and part 4 can take RFC 8448's
    1,024-bit key for its traces through slopcrypto's test-only entry (D-110).
  - Time is an argument (`UnixTime`, POSIX seconds); the library never reads the clock.
  - Public API for parts 4 and 5 (docs/sloptls/README.md §2): `TrustAnchors::from_pem`,
    `ServerName::parse`, `verify_server(list, anchors, name, now) -> ServerKey`,
    `ServerKey::schemes`/`verify` for CertificateVerify, `Certificate::parse` underneath.
  - Errors: one `ErrorKind` per refusal reason, a `Position` (which certificate), a
    fixed TLS alert per kind and a user message (docs/sloptls/README.md §2 has the table). EINVAL
    from slopcrypto is an unusable key (`InvalidPublicKey`), EBADMSG a bad signature,
    anything else `CryptoFailure` (internal_error).
  - Limits in `limits.rs` (docs/sloptls/README.md §3): 64 KiB per certificate, 8 certificates, 64
    extensions, 1,024 subjectAltName entries, 64 key purposes, 64 RDNs of at most 16
    attributes, OIDs of 64 bytes with arcs up to 128 bits (2.25 UUID OIDs fit), 4 MiB and
    1,024 certificates per anchor file, host names of 253 bytes.
  - Path building in the server's order with no search (docs/sloptls/README.md §5); the first
    anchor (file order) whose subject matches, whose key verifies and that passes its
    own checks ends the path (answer to D); certificates after that anchor point are
    ignored (answer to O-6).
  - Names are compared as DER bytes (the conservative choice; RFC 5280 7.1 allows
    string preparation).
  - Anchor checks beyond RFC 5280 6.1.1 (d) (version, validity, key, CA role,
    pathLenConstraint, critical extensions): the conservative reading of the owners'
    answers 2, 3 and 8, which name chains, not only received certificates, confirmed by
    their answer to O-9; the anchor's own signature and its algorithm are never judged
    (answers to O-16 and G).
  - CA certificates without keyUsage are refused: RFC 5280 4.2.1.3 requires CAs to
    include it (6.1.4 (n) alone would accept its absence); OpenSSL's strict mode agrees.
  - Every key is checked when the chain is validated, not first when it is used: the
    owners' policy, then slopcrypto's own key checks. slopcrypto has no key-check
    function, but its verification functions check the key before the signature: an
    ECDSA verification with r = s = 0 gives EINVAL for a bad point and EBADMSG (r out of
    range) otherwise, an RSA verification with an empty signature gives EINVAL for a bad
    encoding, size, even modulus or exponent and EBADMSG (wrong length) otherwise, both
    before any arithmetic. (Before the review of PR #123 only EC keys were checked; an
    even RSA modulus passed validation, finding 9.)
  - A refusal of an anchor's key found by name is reported at `Anchor`, not at the
    certificate it was tried for (review finding 7).
  - The anchor file (docs/sloptls/README.md §7): RFC 7468 PEM, strict inside blocks; outside them
    only well-formed BEGIN/END boundaries count and every other line is ignored text
    (RFC 7468 §2; before review finding 10 a dashed separator refused the file); a
    CERTIFICATE block the certificate parser refuses is skipped and reported with its
    line (answer to A); any other label, bad base64 or a malformed boundary refuses the
    whole file, a private-key label is named as such (H); errors carry line numbers
    only.
  - Parse-time strictness for every subjectAltName entry (maintainer's review of PR
    #123, P2; docs/sloptls/README.md §4a): each GeneralName form is checked when the certificate
    is parsed, and a malformed entry refuses the certificate instead of being skipped
    when names are matched. dNSName must be in the preferred name syntax (with `*` only
    as the whole leftmost label), which RFC 5280 4.2.1.6 requires; this also refuses
    certificates with partial wildcards or underscores in a dNSName, which RFC 9525
    6.3 would only have ignored. This was the agent's choice (for consistency with the
    iPAddress rule the maintainer asked for; CA/Browser Forum rules forbid both in
    public certificates); **the owners confirmed it on 2026-12-11** (question 140,
    answer (a): the whole certificate is refused, even when another of its names
    matches; relayed by the project member who forwards the owners' decisions,
    2026-12-11). An rfc822Name must be visible ASCII with exactly one `@` and text on
    both sides, so a quoted local part holding a space or an `@` is refused (question
    189, fix round 3). Every BIT STRING has its unused bits zero (P3).
  - Tests (TESTING.md): hand-made cases for every parser and limit; 168 chains built
    field by field by `tests/sloptls/gen/gen-x509-cases.py`, signed with the `openssl`
    command and checked against `openssl verify` (125 agree, 43 counted exceptions in 18
    named classes, each backed by a decision; any other disagreement stops the
    generator); RFC 5280 C.1–C.3 and
    RFC 8448's certificates (`gen/extract-rfc-certs.py`); a fuzz program with a
    signature oracle and an oracle on accepted mutated chains (the generator's record of
    real signers, validity and names); the unit suite also linked with the UBSan-trap
    sloplibc and slopcrypto (`sloptls-test-ubsan`, checked by `ubsan-trap-test.sh`).
  - No QEMU suite: sloptls only computes (no system calls besides memory), so the host
    run executes the same static binary a VM would; system tests come with part 5,
    where `spam` uses it over the network (ROADMAP criteria 7 and 11).
- **The open questions and the owners' answers (2026-12-07, relayed by the project
  member who forwards the owner's decisions).** Each question was first implemented as
  its most conservative option and pinned by a test; the owners answered all of them on
  2026-12-07, and fix round 2 implemented the answers (tests on both sides of each line
  in `tests/sloptls/`, generated cases compared with `openssl verify`). Question, then
  the answer in the owners' terms, then what sloptls does:
  - O-1. A server certificate without extendedKeyUsage. **Answer: a server certificate
    without the extendedKeyUsage extension is accepted; if the extension is present it
    must include server authentication** (RFC 5280 §4.2.1.12). Changed: was refused
    with `NotServerAuth`. Cases `eku-absent`, `eku-and-key-usage-absent` (accepted),
    `eku-client-only`, `eku-any-only` (refused).
  - O-2. A server certificate with basicConstraints cA TRUE that is not itself a trust
    anchor. **Answer: refused, as implemented** (a pinned self-signed certificate with
    cA TRUE is accepted, answer 6). Case `leaf-is-ca`.
  - O-3. extendedKeyUsage beyond the server certificate. **Answer: as implemented: on CA
    certificates anyExtendedKeyUsage does not count, and an extendedKeyUsage extension,
    if present, must include serverAuth**; a CA without it is accepted.
  - O-4. Name comparison for chaining. **Answer: names are compared as exact bytes, as
    implemented.**
  - O-5. Paths. **Answer: no reordering and no alternative paths, as implemented.**
  - O-6. Certificates after the path. **Answer: certificates after the point where the
    path reaches a trust anchor are ignored.** Precisely: the path is built in the order
    sent; as soon as the certificate at position i is itself an anchor (byte-identical)
    or is issued by an anchor, the path is complete and positions after i are not
    examined at all: not parsed for policy, not counted against the 8-certificate limit
    beyond what O-12 says, but still bounded in size and count by the existing input
    limits. Certificates before that point that are unused (out of order, unrelated)
    stay refused (O-5). Changed: was refused with `UnusedCertificates`, which is gone.
    What is still done to ignored certificates (agent's reading of "bounded by the
    existing input limits"): the server's list has at most 8 entries in all, and each
    entry at most 65,536 bytes; nothing else, so they give no parsing surface. "Issued
    by an anchor" means an anchor with the certificate's issuer name whose key verifies
    its signature and that passes its own checks (D). Cases `extra-cert`,
    `extra-certs-after-root`, `ignored-*`, `unrelated-before-anchor`,
    `unparseable-before-anchor`, `anchor-point-*`, `chain-9-received-mostly-ignored`;
    unit tests in `chain-cases.rs` (garbage and oversized certificates after the anchor
    point).
  - O-7. An intermediate certificate in the anchor file. **Answer: every certificate in
    the anchor file is an anchor, as implemented.**
  - O-8. RSASSA-PSS subject keys. **Answer: refused, as implemented.**
  - O-9. Checks on the anchor itself. **Answer: anchors are checked like CA
    certificates, as implemented, except the self-signature (O-16).**
  - O-10. Policy extensions. **Answer: critical policy extensions refuse the chain, as
    implemented** (policyConstraints, policyMappings and inhibitAnyPolicy whenever
    present, certificatePolicies when critical).
  - O-11. Version 1 and 2 certificates. **Answer: refused, also as anchors, as
    implemented.**
  - O-12. Whether the 8-certificate limit counts the anchor. **Answer: it does, as
    implemented** (path plus anchor at most 8; the server's list at most 8).
  - O-13. Host names. **Answer: as implemented** (trailing dot, U-labels, other
    non-ASCII bytes and underscores refused as hosts; a wildcard needs two labels after
    `*`; no public suffix list).
  - O-14. A GeneralizedTime before 2050. **Answer: a date before 2050 encoded as
    GeneralizedTime is accepted** (RFC 5280 forbids producing it; one Mozilla root
    does). **Still strict otherwise: `YYYYMMDDHHMMSSZ` only, no fractions, no
    offsets.** Changed: was `Der(BadTime)`. Any year 0000–9999 is accepted (the
    proleptic Gregorian calendar; floor division makes year 0 correct). Cases
    `generalized-before-2050`, `generalized-not-before-2026` (accepted),
    `generalized-fraction`, `generalized-offset` (refused; OpenSSL refuses both too).
  - O-15. Serial numbers that are zero, negative or over 20 bytes. **Answer: a serial
    number that is zero or negative stays refused** (with A's answer such a root in an
    anchor file is skipped with a warning; six Mozilla roots are skipped for this
    reason, docs/sloptls/README.md §7).
  - O-16. A trust anchor's own SHA-1 self-signature. **Answer (together with G): a
    trust anchor's own self-signature is never judged: not its algorithm (SHA-1, a
    mixed ECDSA pair), and not its validity as a signature. An anchor is trusted by
    being in the file. Everything else about an anchor that O-9 covers stays checked
    (validity dates, CA flag, key usage, key size and type policy for its key).**
    Changed: a SHA-1 or otherwise refused self-signature algorithm on an anchor refused
    the chain. Cases `sha1-anchor-self-signature`,
    `anchor-self-signature-unsupported-algorithm`, `sha1-root-sent-as-intermediate`
    (accepted), `sha1-anchor-with-small-key` (refused for its key).
  - O-17. NIST PKITS. **Answer: NIST PKITS is not downloaded; generated certificates
    checked against `openssl verify` remain the method.**
  - A. An anchor file holds a certificate the parser refuses. **Answer: that
    certificate is skipped with a warning that names its line; the rest are used.**
    Changed: the whole file was refused. API change (docs/sloptls/README.md §2):
    `TrustAnchors::from_pem` returns `LoadedAnchors`, whose anchors come out only with
    the list of `SkippedAnchor { line, kind }` (`into_parts`), so ignoring the warnings
    needs a deliberate act; the list is bounded (skipped blocks count against the
    1,024-block limit). What "refuses" covers (agent's choice): a CERTIFICATE block whose
    bytes `Certificate::parse` refuses, or that is larger than a certificate may be, is
    skipped with the BEGIN line; base64 that does not decode, malformed boundaries and
    other labels are errors in the file and still refuse it whole (they are not a
    certificate the parser refused, and a damaged file should not silently lose
    anchors); a private key refuses the file (H); a file in which every block is
    skipped is `NoUsableCertificate`, never an empty trust set. Measured: the
    container's Mozilla bundle loads 107 of 113 roots (docs/sloptls/README.md §7).
  - B. A pinned server certificate sent together with its chain. **Answer: accepted when
    the server also sends its chain; the rest of the list is ignored** (O-6 with i = 0).
    Cases `question-b-*` (accepted).
  - C. A pinned certificate without extendedKeyUsage. **Answer: "refused", given under
    the stated condition "only matters if O-1 stays refused"; moot, because O-1's
    answer decides**: such a certificate is accepted like any other server certificate
    without the extension. Case `question-c-pinned-without-eku` (accepted).
  - D. Several anchors match by name and key and the first fails its own checks.
    **Answer: the next matching anchor is tried; the chain is refused only if none
    passes**, with an error the agent was asked to choose: **the error of the first
    anchor, in file order, whose key verified the certificate's signature** (it is the
    real issuer, so its error says what to fix; an anchor that only shares the name
    says nothing about this chain). **The owners confirmed this error on 2026-12-11**
    (question 141, answer (a): the error of the CA whose key actually signed the chain;
    relayed by the project member who forwards the owners' decisions, 2026-12-11). If no anchor verified, the first error stands (a
    refused anchor key at `Anchor`, a bad signature at the received certificate), as
    before. Changed: the first verifying anchor ended the path. Cases
    `question-d-expired-anchor-first` (accepted), `question-d-all-anchors-fail*`,
    `question-d-wrong-key-then-failing` (refused, `Expired` or `NotCa` at the anchor),
    `question-d-refused-key-first` (accepted).
  - E. CA certificates without keyUsage. **Answer: refused, as implemented.**
  - F. Explicitly encoded DEFAULT values. **Answer: refused, as implemented.**
  - G. An anchor's own self-signature with a refused algorithm other than SHA-1.
    **Answer: never judged** (see O-16).
  - H. A private-key block in the anchor file. **Answer: the whole file is refused, as
    implemented.**
- **Review of PR #123, fix round 1 (2026-12-07):** the independent review found no
  wrong accept, no crash and no unsound `unsafe`; its findings were wrong refusals, test
  gaps and documentation. Fixed: an anchor's refused key is reported at `Anchor`
  (finding 7); RSA keys are checked by slopcrypto at validation, so an even modulus is
  `InvalidPublicKey` there (finding 9); malformed dashed lines outside PEM blocks are
  text (finding 10). Tests added for the anchor's role (finding 4), algorithm
  identifiers that differ only in their parameters (finding 5), and the positions and
  keys above; the issuer-name recheck in the validation loop is kept as defence in depth
  and named as an equivalent mutant (finding 11); the chain fuzz family has an oracle on
  accepted results (finding 12); TESTING.md, STATUS.md and docs/sloptls/README.md were corrected
  (findings 2 and 6). Public API unchanged; the behaviour changes are the error
  position of anchor key refusals, `InvalidPublicKey` for RSA keys slopcrypto refuses,
  and anchor files with dashed comment lines now loading.
- **Fuzz reports (2026-12-07):** a chain-oracle failure at 40,000 inputs on `9faa5c3`
  and an x509-oracle failure with seed 0x63 on `cfeef70` were both oracle false
  positives, checked on the failing bytes with OpenSSL: an anchor's own signature is
  never verified (RFC 5280 6.1.1(d), trusted by inclusion), so `inter-badsig` as anchor
  correctly ends a path its key signed; and a splice rebuilt another genuine certificate
  of the same issuer. No library change. The oracles now model these rules exactly (the
  tbsCertificate was signed by the key it verifies under; anchors judged by the anchor
  rules), count their uses with asserted minimums and print failing inputs; generated
  cases pin anchors and pinned certificates with a bad own signature and the
  verification of a link into an anchor that is in the received list.
- **Maintainer's review of PR #123 and fix round 2 (2026-12-07):** the maintainer
  (ZBager) asked for parse-time checks of iPAddress lengths in subjectAltName (P2: a
  certificate with a matching dNSName and a 5-, 0- or 8-byte iPAddress was accepted,
  because matching skipped the malformed entry) and of the unused bits of unique
  identifiers (P3). Fixed, and extended to every GeneralName form (see the
  implementation choices) and every BIT STRING (signature values and keys already took
  whole bytes only; keyUsage already refused trailing zero bits and set unused bits;
  OpenSSL checks neither, generator class `bit-string`). The same round implemented the
  owners' answers above. API changes: `TrustAnchors::from_pem` returns `LoadedAnchors`
  (`into_parts() -> (TrustAnchors, Vec<SkippedAnchor>)`); `AnchorErrorKind::Certificate`
  replaced by `NoUsableCertificate`; `ErrorKind::UnusedCertificates` removed. The
  generated chains went from 128 (97 agreeing with OpenSSL) to 168 (125 agreeing); the
  classes sha1-anchor, extra-certs, leaf-eku, time-encoding and anchor-order are gone
  because those cases now agree with OpenSSL; path-order, san-strict and bit-string are
  new. The fuzz driver seeds its generator with the seed as given (it used `seed | 1`,
  so an even seed ran the stream of the next odd one; of the seeds named in this
  record and STATUS.md only 0x2026 was affected, and it ran 0x2027's stream, distinct
  from the others).
- **Maintainer's review of `9da4a66` and fix round 3 (review 2026-12-07, round
  2026-12-11):** the maintainer (ZBager) raised two findings.
  - P2, "Accept valid quoted email SANs": `valid_rfc822_name` splits on every `@` and
    refuses every space, so a valid RFC 2821 §4.1.2 Mailbox with a quoted local part
    (`"john smith"@example.org`) is a malformed rfc822Name and refuses the certificate,
    even when its dNSName matches the requested host; the maintainer rated this a
    defect and asked for quoted local parts to be parsed, or for unused email entries
    to be checked only for their encoding. The owners were asked (question 189: (a)
    learn the quoted form, (b) check only the characters, (c) keep refusing) and
    answered **(c): keep refusing such certificates** (relayed by the project member
    who forwards the owners' decisions, 2026-12-11). So the maintainer rated the
    behaviour a defect, and the owners decided to keep it: nothing in the email check
    changed. `tests/sloptls/cert-cases.rs` pins it as intended: a certificate with a
    dNSName that matches the host next to `"john smith"@example.org` or
    `"john@home"@example.org` is refused with `Malformed("subjectAltName rfc822Name")`;
    next to `"john"@example.org` (quoted, but neither a space nor an `@`) or
    `john.smith@example.org` it parses.
  - P3, "Finish Base64 validation for oversized PEM blocks": once a block passed the
    certificate size limit, `from_pem` dropped what it had collected and checked only
    the alphabet of the remaining lines, so bad padding or an incomplete final quartet
    counted as a skipped certificate and a bundle with another usable certificate
    loaded. Fixed: such a block is fed, from its first line on, through a check that
    applies every rule of `base64_decode` (the per-quartet rules are one shared
    function) without keeping the bytes, and invalid base64 refuses the file with
    `BadBase64` at the END line, as in a block of ordinary size. Regression cases in
    `tests/sloptls/anchor-cases.rs`: seven faults (incomplete final quartet, three pads,
    non-zero bits under one and two pads, a pad inside the final quartet, data after a
    padded quartet, a padded quartet in the first line) in blocks of 10 and 1,400
    lines, each before and after a usable certificate; the 14 oversized-block checks
    failed before the fix, in both builds. Also checked: the ordinary path (every rule in
    `base64_decode` at the END line) and the switch to the oversized state (the lines
    collected before it are now checked too); sloptls has no other base64 or PEM code.
  - The same round merged `main` and recorded the owners' answers to questions 140
    and 141, both confirming what was built (above). Public API unchanged.
- **Against the RFCs:** no conflict found with RFC 5280 §6, RFC 8446 4.4.2/4.4.2.2/
  4.4.3 or RFC 9525 §6; where an answer is stricter (SHA-1, key sizes, name
  constraints, policies, chain length, certificates out of order, malformed
  subjectAltName entries, quoted Mailbox local parts with a space or `@`), the result
  is a refusal, which the RFCs allow a relying
  party. Ignoring certificates after the anchor point follows RFC 8446 4.4.2 ("be
  prepared to handle potentially extraneous certificates").
- **Consequences:** like the rest of Slopinux's crypto this has had no independent
  review and is never described as secure or production-ready (AGENTS.md §8a).
  Validation is recorded in STATUS.md.

## D-117 — sloptls part 4: the TLS 1.3 client (record layer, key schedule, handshake)

- **Date:** 2026-12-07 · **Status:** the owners' decisions below are binding; the
  implementation choices are the agent's, inside them; the questions at the end were
  each implemented as the most conservative behaviour (refuse, abort with the RFC's
  alert, or do the least) and have all been answered (2026-12-07; T-3 again, T-7's
  change_cipher_spec count, T-8 and the receive-side AES-GCM limit on 2026-12-11).
  (D-110 to D-139 are reserved for Stage 8 #13; this entry is D-117.)
- **Problem:** Stage 8 #13 part 4 (D-094): the TLS 1.3 client protocol (RFC 8446) on top
  of part 3's certificate validation (D-115), tested against the RFC 8448 example
  handshakes, before part 5 uses it for `https://` repositories in `spam`.
- **Owners' decisions in force** (D-094 of 2026-12-06 and the answers of 2026-12-07,
  relayed by the project member who forwards the owners' decisions): TLS 1.3 only (a
  server without it fails with a clear error; no TLS 1.2 code beyond the legacy fields
  and the downgrade sentinels RFC 8446 requires a 1.3 client to send and recognise);
  cipher suites TLS_AES_128_GCM_SHA256 and TLS_CHACHA20_POLY1305_SHA256, ChaCha20 offered
  first because the table-free AES is slow (D-094 answer 1); key exchange X25519 and
  P-256; server authentication by certificate only, with the key and signature policy
  of D-110 and D-115; the server name is always sent (SNI) for DNS names; ALPN offers
  "http/1.1"; not in the first version: session resumption, 0-RTT, client certificates,
  OCSP stapling (so no PSK modes; NewSessionTicket messages are consumed and ignored; a
  CertificateRequest is answered as RFC 8446 requires of a client without a
  certificate); no revocation checking.
- **Implementation choices (agent's), each with its reason:**
  - **Sans-I/O** (`client/`): the `Client` consumes received bytes (`receive`,
    `receive_eof`), produces bytes to send (`output`, `consume_output`) and plaintext
    (`read`), and encrypts (`write`, `close`); it never touches a socket or a clock.
    Reason: every byte of a handshake is reproducible from recorded traces, and the
    non-blocking HTTP client of PR #111 (one `poll` loop over many transfers) can drive
    it without threads.
  - **Modules:** `alert.rs` (descriptions, `Reason`, `TlsError`), `codec.rs` (RFC 8446 §3
    vectors), `crypto.rs` (every new FFI call), `suite.rs`, `keyschedule.rs`, `record.rs`,
    `extension.rs` (the §4.2 table and checks), `message.rs` (ClientHello builder and
    parsers), `client/` (state machine and API, split in fix round 1 without a change of
    behaviour: `mod.rs` types and construction, `io.rs` caller API, failure and sending,
    `records.rs` record intake, `hello.rs`, `flight.rs`, `post.rs`), `hooks.rs` (test
    builds only). Part 3 is used in exactly two places, both in `client/flight.rs`
    (`verify_server` on the Certificate, `ServerKey::verify` on the CertificateVerify),
    so its open questions can change without touching the protocol.
  - **Randomness:** always slopcrypto's `slop_getrandom` (getrandom(2) through sloplibc,
    D-074; vetted and already used by D-110): `Client::new(config)` takes no random
    source (fix round 1; the first version took a `Random` argument, so production code
    could have injected fixed bytes). Everything random is drawn when the connection is
    created: the client random, the X25519 scalar and a P-256 private key by rejection
    sampling (FIPS 186-5 A.2.2, at most 8 draws; the range check [1, n − 1] is
    branch-free). The connection never needs randomness later (a HelloRetryRequest for
    P-256 uses the key drawn up front), so the test build (`hooks.rs`,
    `Client::with_random`) replays handshakes by injecting fixed bytes.
  - **Time:** `Config.now` (`UnixTime`), given by the caller; the library never reads
    a clock. **Trust anchors:** `Rc<TrustAnchors>`, so part 5 loads a `--ca` file once
    and shares it among connections without a lifetime on its transfer state.
  - **Transcript:** a running SHA-256 (both suites use SHA-256) through slopcrypto's
    streaming context, declared `#[repr(C)]` in `sloplibc/rust/ffi.rs` with its size and
    field offsets asserted at compile time; the HelloRetryRequest substitution of
    RFC 8446 4.4.1 replaces ClientHello1 by `message_hash`.
  - **Secrets:** every secret (ECDH private keys, shared secret, handshake, master and
    traffic secrets, keys, IVs, finished keys) is a `Secret<N>` that `slop_wipe`s itself
    when dropped; private keys are dropped right after ServerHello, the handshake
    secrets after Finished, every key on failure; decrypted plaintext and the record
    scratch buffer are wiped (when read, and when the `Client` is dropped: `impl Drop`;
    the plaintext buffer grows by moving to a new allocation and wiping the old one, so
    no copy stays in freed memory). Decrypted data stays readable after a failure or
    the end of the transport until it is read or the `Client` is dropped. Not wiped:
    copies the compiler leaves in registers or in stack slots of moved values. Finished is compared with `slop_constant_time_equal`;
    AEAD tags are compared inside slopcrypto. The padding scan of RFC 8446 5.4 depends on
    the padding length (as every implementation of it does).
  - **Buffers and limits** (`limits.rs`, `record.rs`): at most one record's worth of
    received input (2^14 + 256 + 5 bytes) waits undecrypted, and records are decrypted
    only while no decrypted application data waits (one record), so `receive` takes no
    more while both are full (backpressure); at the end of the transport the waiting
    input is decrypted too (less than two records of plaintext in all). A handshake
    message may be at most 524,332 bytes (1 + 3 + 8 × (3 + 65,536 + 2): a Certificate with
    8 certificates of 64 KiB, part 3's limits; the first version of this entry said
    524,336, an arithmetic error; the code always had 524,332). `write` stops taking data
    while 4 records of output wait; pending output stays under `MAX_OUTPUT` (4 records +
    2 records) and the output buffer's allocation under `MAX_OUTPUT_BUFFER` (4 ×
    `MAX_OUTPUT`, 399,480 bytes) whatever the pattern of `consume_output` calls: the
    sent prefix is dropped once it is at least half the buffer (fix round 1; before, it
    was dropped only when the buffer was empty, so a caller that always left a few bytes
    unsent grew it without bound). The last sequence number of a key is kept for a
    closing alert. Reassembly handles messages in place and buffers only an incomplete
    tail: linear in the input.
  - **Errors:** one `Reason` per failure, each with exactly one alert (the one RFC 8446
    names for it, `TlsError::alert`) and a user message; certificate and
    CertificateVerify failures keep part 3's `Error` and its alert; a server alert is
    `PeerAlert` (no reply); a transport end before close_notify is `Truncated` (no
    alert); `close()` before the handshake completes is `Canceled` (user_canceled, then
    close_notify, RFC 8446 6.1; fix round 1: the first version sent close_notify and
    then still finished the handshake). `Client::alert_sent` is the alert actually
    queued, `None` when none could be (this side had sent close_notify, the key could not
    seal another record, the server's alert, the end of the transport). After a failure
    the output still holds the alert, nothing more is accepted or produced, and the
    application data authenticated before the failure is still delivered by `read`,
    then the error: no failure discards it (a later bad_record_mac cannot reach back),
    and nothing from a record at or after the failure is delivered.
  - **End of the transport and call order** (fix round 1): `receive_eof` first
    processes every complete buffered record, also those behind unread data, so
    `[data][close_notify]` in one segment is a clean close however the caller
    interleaves `receive`, `read` and `receive_eof`; `Truncated` only when no
    close_notify came after everything buffered was processed. `delivered()` counts
    the bytes `read` returned, so the caller of T-8 can tell "closed with close_notify"
    (`read` → `Ok(0)` and `is_read_closed`), "ended without close_notify after N bytes"
    (`Truncated`, `delivered() = N`, all N readable) and "fatal error" (any other
    error) apart without losing delivered bytes.
  - **Test hooks:** `hooks.rs` exists only with `--cfg sloptls_test_hooks`, in a second
    rlib (`build/lib/hooks/libsloptls.rlib`) linked only by `sloptls-trace` (and its
    UBSan build) and `sloptls-fuzz`. It injects random bytes (`Client::with_random`),
    replays recorded ClientHello bytes, replaces the certificate check (RFC 8448's
    1,024-bit key is verified through slopcrypto's test-only RSA entry, D-110; the
    handshake-message size test uses it for 8 certificates of 64 KiB), sets sequence
    numbers and reports buffer sizes. Reason: the production library offers no way to
    choose its random bytes, skip certificate validation or reuse a nonce.
    `scripts/tests/sloptls-hooks-probe.py` (fix round 1) proves it: every public item
    in its manifest (and every item whose attribute mentions the cfg in the source must
    be in the manifest) is used by a probe crate that must compile against the hooks
    rlib and fail to compile against the production rlib, with a control probe that
    compiles against both; un-gating, weakening (`cfg(any(..))`) or adding an unlisted
    gated item each made it fail in a scratch copy. (The first version only checked
    symbols named `sloptls::hooks::`, which gated methods elsewhere do not have.)
    `scripts/tests/sloptls-test.sh` still checks by symbol where `rsa_verify_test_entry`
    and the hooks' symbols are and are not.
  - **RFC 8448 testing:** the traces' clients offer more than this client (three suites,
    five groups, more extensions), and every secret depends on the exact ClientHello
    bytes through the transcript. So the full replay sends the trace's ClientHello
    bytes with its private keys and runs the normal state machine on the trace's server
    records; the key schedule and record layer are also checked directly from the
    trace's published inputs in the production test binary. `record_size_limit` (RFC
    8449) is recognised in EncryptedExtensions only because the traces offer it; this
    client never offers it.
  - **Scripted server** (fix round 1): the test server of the scripted-server tests and
    the fuzz has its own copy of every protocol constant, its own key schedule and its
    own record protection (`sloptls/testing/tls-proto.rs`, written from the RFC); only the
    slopcrypto primitives are shared. Reason: a wrong constant in the library (the
    CertificateVerify context string, say) was mirrored by a server that used the
    library's, and no scripted-server test could catch it.
  - **Interoperability testing:** `openssl s_server` over 127.0.0.1, with the bytes
    relayed between the TCP connection and the client program's standard streams (the
    program opens no socket). This makes the `openssl` command a `make check`
    dependency (required by `check-env`, installed explicitly in CI; DEPENDENCIES.md).
- **Questions to the owners** (each implemented as (a); all answered on 2026-12-07, T-3
  and T-8 changing or settling behaviour, the others keeping (a); T-3 answered again on
  2026-12-11, which restored the refusal; numbered T-n in docs/sloptls/README.md to stay
  apart from part 3's O-n and A–H):
  - T-1. Middlebox compatibility mode (RFC 8446 D.4). **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) off: empty
    legacy_session_id, no change_cipher_spec sent (a received one is dropped as 5
    requires) (implemented); (b) on: a random 32-byte session id and a change_cipher_spec
    before the second flight, as OpenSSL and browsers do; some middleboxes break
    TLS 1.3 without it.
  - T-2. Key shares in the first ClientHello. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) X25519 only; a server that wants
    P-256 sends a HelloRetryRequest (one extra round trip) (implemented); (b) X25519 and
    P-256 (one P-256 key generation per connection, no retry).
  - T-3. ALPN. **Answered again 2026-12-11** (question 138, answer (a), relayed by the project member who forwards the owners' decisions, 2026-12-11): a server that completes the handshake but does not confirm the
    offered protocol name "http/1.1" is **refused**; "the code has to be changed back".
    Implemented: EncryptedExtensions without an ALPN extension fails the handshake with
    `Reason::NoApplicationProtocol` and the no_application_protocol alert (RFC 7301 3.2),
    message "the server did not agree to http/1.1 (ALPN)", exactly as before the answer
    of 2026-12-07; a reply naming a protocol that was not offered stays
    illegal_parameter and a malformed one decode_error. The `Alpn` type of the
    2026-12-07 round is kept (agent's choice: no API change for part 5): a connection
    made by `Client::new` always offers `http/1.1`, so a completed handshake always
    reports `Alpn::Confirmed(b"http/1.1")`; `Alpn::NotConfirmed` remains only for a
    handshake in which nothing was offered (the RFC 8448 replays of the test build,
    whose recorded ClientHellos offer no ALPN). The check stays in sloptls, the lowest
    layer that sees the answer; the HTTP layer of part 5 never looks at the ALPN result
    and reports the failure like any other TLS handshake refusal.
    *Earlier answer, 2026-12-07* (relayed by the project member who forwards the
    owners' decisions), now replaced: "a server that completes the handshake without confirming the
    offered ALPN protocol "http/1.1" is accepted; the connection is used for HTTP/1.1
    anyway." Implemented then: the client still offers `http/1.1`; EncryptedExtensions
    without an ALPN extension is accepted and `Negotiated::alpn` is
    `Alpn::NotConfirmed` (an enum, so a caller cannot read the missing answer as a
    confirmation); an ALPN extension naming exactly `http/1.1` gives
    `Alpn::Confirmed(b"http/1.1")`; a protocol the client did not offer is
    illegal_parameter, and more than one name or a malformed extension is decode_error
    (RFC 7301 names no alert for these; RFC 8446 6.2 gives decode_error for a message
    that does not follow the syntax and illegal_parameter for a well-formed but wrong
    value), all as before; the no_application_protocol refusal and
    `Reason::NoApplicationProtocol` were removed (commit `9017bba`) and came back with
    the answer of 2026-12-11. (Options: (a) refuse with no_application_protocol, chosen
    on 2026-12-11; (b) accept, chosen on 2026-12-07.)
  - T-4. Signature schemes advertised. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) `signature_algorithms`: ecdsa_secp256r1_sha256,
    ecdsa_secp384r1_sha384, rsa_pss_rsae_sha256/384/512, ed25519 (what a
    CertificateVerify may use); `signature_algorithms_cert`: the same plus
    rsa_pkcs1_sha256/384/512 (what part 3 accepts in certificates) (implemented);
    (b) send only `signature_algorithms` and include the PKCS#1 schemes there (RFC 8446
    allows it for certificates; servers might then pick PKCS#1 certificate chains).
  - T-5. `record_size_limit` (RFC 8449) and padding. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) neither offered nor sent;
    records unpadded (implemented); (b) offer record_size_limit; (c) pad records.
  - T-6. KeyUpdate and the AEAD usage limits (RFC 8446 4.6.3, 5.5). **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) a server's
    KeyUpdate is followed (and answered when requested, before any further data); the
    client never initiates one; after 2^24 records under one AES-128-GCM key (or 2^64 − 1
    under ChaCha20) the connection ends with internal_error (implemented); (b) send a
    KeyUpdate before the limit.
  - T-7. Limits on what a server may send. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) at most 32 NewSessionTicket/KeyUpdate
    messages in a row without non-empty application data in between, at most 16
    NewSessionTickets and at most 64 empty application data records per connection
    (unexpected_message beyond each); handshake messages of at most 524,332 bytes
    (illegal_parameter beyond); no limit on the number of dropped change_cipher_spec
    records before the server's Finished (5 requires dropping them; each costs 6 bytes
    of input) (implemented); (b) other numbers. Fix round 1 (2026-12-07): before, an
    empty record ended a run, so 32,000 tickets in runs of 32 separated by empty
    records were accepted; now only non-empty data ends a run, and the totals bound
    what is ignored. The numbers: OpenSSL sends 2 tickets after a handshake and other
    servers a few, so 16 leaves room and costs nothing (they are dropped); RFC 8446
    5.1 allows empty records but no TLS 1.3 server is known to send them routinely, and
    each costs a decryption for nothing. **Confirmed 2026-12-11** (question 143, answer
    (a), relayed by the project member who forwards the owners' decisions, 2026-12-11): no count limit on dropped
    change_cipher_spec records; the connect time limit of the caller ends an endless
    stream of them.
  - T-8. The transport ends without close_notify. **Answered 2026-12-07** (relayed by
    the project member who forwards the owners' decisions): "an error only if the HTTP
    response was not complete by its own stated length; a complete response is
    accepted." The TLS library reports and the HTTP layer decides: nothing changes in
    the client, which still reports `Truncated` (no alert) after every buffered record
    was processed, with every authenticated byte returned by `read` before the error
    and counted by `delivered()`; the HTTP layer (part 5, `spam`) compares the body
    with its stated length and accepts a complete response. That every delivered byte
    comes before `Err(Truncated)` in every call order is tested in `tls-io-cases.rs`,
    "order independence (Nothing)" and "order independence (Partial)" (228 call-order
    combinations each), and by the fuzz's truncation mutations (exact prefix, final
    read `Err(Truncated)`). **Confirmed 2026-12-11** (question 139, answer (b), relayed by the project member who forwards the owners' decisions, 2026-12-11): a missing close_notify is an error only if the HTTP
    response was not complete by its own stated length.
  - T-9. Half-close. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) after the server's close_notify the client refuses further
    writes (it may still send its own close_notify) (implemented); (b) allow writing
    until the client closes (RFC 8446 6.1 permits it).
  - T-10. CertificateRequest. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) answered with an empty Certificate and Finished, as
    RFC 8446 4.4.2 requires of a client without a certificate; a post-handshake
    CertificateRequest is unexpected_message (no post_handshake_auth offered)
    (implemented); (b) abort the handshake as soon as a certificate is requested.
  - T-11. Alert edge cases. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) user_canceled and every other alert but close_notify
    end the connection, whatever their level; close_notify before the handshake
    completes is answered with close_notify and is an error; an unprotected alert or
    handshake record after the handshake keys are in place is unexpected_message; a
    change_cipher_spec inside a fragmented handshake message is unexpected_message
    (implemented); (b) treat a warning-level user_canceled as a closure; accept a
    plaintext alert after ServerHello for diagnostics.
- **Cost of each (a)** (the review of 2026-12-07, for the owners; T-3 and T-8 have
  since been answered, above, and T-3's (a) is in force again since 2026-12-11): T-1 rare failures
  behind old middleboxes; T-2 one extra round trip with servers that only offer P-256;
  T-3 refuses RFC 7301-compliant servers that ignore ALPN, probably the costliest; T-4
  none known; T-5 record sizes are visible to traffic analysis; T-6 none in practice
  (2^24 records ≈ 256 GiB under one AES key); T-7 none known; T-8 every server that
  drops TCP without close_notify fails even when the HTTP length shows the body is
  complete, which is common (the caller can now see how much arrived: `delivered()`
  and the data stay available with `Truncated`, so part 5 can decide); T-9 none for
  HTTP/1.1; T-10 strictly better than aborting; T-11 diagnostics only.
- **Against the RFCs:** no conflict found with RFC 8446, RFC 6066 §3, RFC 7301 or RFC
  8449; where a choice is left open the client refuses or does the least, which the
  RFCs allow. The conformance table is in docs/sloptls/README.md. Fix round 1 corrected one place
  where the client was stricter than the text: a ServerHello whose legacy_version is
  0x0300 or lower was refused although it carried supported_versions; RFC 8446 4.2.1
  says legacy_version is then ignored, and now it is.
- **Fix round 1** (review of 2026-12-07; every item reproduced first, each with a test
  that fails with the old behaviour restored, see TESTING.md): the output buffer bound;
  KeyUpdate requests answered once, before the next data (RFC 8446 4.6.3), not once per
  request; the end of the transport and the call order; `close()` during the handshake;
  production randomness; the hooks probe; the fuzz oracles; three surviving mutants
  (change_cipher_spec after the server's Finished, application data inside a
  fragmented post-handshake message, the additional data taken from the received
  header); the scripted server's own constants; every limit tested at its value and one
  past; `alert_sent`; `Drop`; the post-handshake totals; legacy_version; the client
  split into modules.
- **The maintainer's findings of 2026-12-07** (two P2s on `record.rs`, each with a test
  committed first that fails on `7889d11`):
  - *AES-GCM limit on receive.* `Protection::open` refused only the sequence number
    2^64 − 1, so records past 2^24 under one AES-128-GCM key were accepted although
    T-6 limits the key to 2^24 records. Now a received record at sequence 2^24 is
    refused with `RecordError::Exhausted`, which the connection reports as
    `Reason::KeyExhausted` with an internal_error alert (the same error and alert as
    the sending side at the limit, T-6); ChaCha20-Poly1305 keeps its bound, the
    sequence space (2^64 − 2 is the last record opened). A server KeyUpdate installs a
    new read key whose count starts at 0. D-117 and SLOPTLS said nothing about the
    receive side before; this is the minimal behaviour consistent with the send side.
    **Confirmed 2026-12-11** (question 142, answer (a), relayed by the project member who forwards the owners' decisions, 2026-12-11): the connection fails, as on the sending side.
  - *Plaintext in freed storage.* `Protection::seal` copied the plaintext and then
    pushed the content type, which could grow the vector (moving it and leaving a
    plaintext copy in the freed allocation), and its failure path truncated without
    wiping. Now the whole record is reserved before the plaintext is copied and the
    span is wiped before a failure truncates it. The audit of every buffer holding
    plaintext or secrets (docs/sloptls/README.md §10.9) also changed the handshake reassembly
    buffer (grows by moving to a wiped-behind allocation; each reassembled message is
    wiped once handled) and the client's Finished message (wiped once sealed).
- **Consequences:** like the rest of Slopinux's crypto this has had no independent
  security review beyond the project's own agents and is never described as secure or
  production-ready (AGENTS.md §8a). Validation is recorded in STATUS.md.
