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
