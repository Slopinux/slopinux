# sloptls tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make sloptls-test-run` (part of `make check`, Stage 8 #13 part 3, D-115) — runs
  `sloptls-test` twice: linked with the normal C libraries, and as `sloptls-test-ubsan`
  with the UBSan-trap sloplibc (and its start object) and slopcrypto. The variant keeps
  the crate name `sloptls_test` (the `RUST_PROGRAM` macro's seventh argument), because
  `ubsan-trap-test.sh` reads any symbol containing "ubsan" as a sanitizer runtime and
  Rust puts the crate name into every symbol; the suite checks it like every `-ubsan`
  binary
  (`scripts/tests/sloptls-test.sh`, report `build/reports/sloptls-test-*.txt`). It only
  computes, so it runs on the host. Contents (`tests/sloptls/`): the DER reader (lengths
  and their minimal forms, INTEGER, BOOLEAN, NULL, BIT STRING, OID arcs and limits) and
  time values (UTCTime/GeneralizedTime, calendar, leap years, GeneralizedTime from year
  0000 on, fractions and offsets refused, epoch conversions); names (SET OF order,
  limits); every extension rule and limit, every subjectAltName GeneralName form with
  its malformed variants next to a matching dNSName (also quoted Mailbox local parts
  with a space or `@`, refused by the owners' decision on question 189, D-115), and the
  unused bits of every BIT
  STRING (unique identifiers, keyUsage, signature value, subject key); signature
  algorithm identifiers and RSA-PSS parameters; public keys and the key policy on both
  sides of each line (D-110); ECDSA-Sig-Value conversion; the certificate structure
  rules and the 64 KiB size limit at and past the limit; host name tables (DNS, IPv4,
  IPv6 text forms, wildcard positions, case, A-labels, trailing dots, NUL, overlong
  labels, mixed entry types); the PEM trust-anchor parser (several blocks, text around
  them, CRLF, private-key and other labels, broken boundaries, bad base64, headers, blank
  lines, a byte order mark, comment styles of real bundles (lines of `=` and `-`, `#`
  comments, OpenSSL's `-text` output), certificates the parser refuses skipped with
  their BEGIN line and a file of only such blocks refused, bad base64 and other labels
  still refusing the whole file, a synthetic bundle with one root of serial number 0
  (D-115 question A), the anchor, file and block limits with skipped blocks counted,
  and seven base64 faults (padding, final quartet) in blocks under and over the
  certificate size limit, each refusing the file next to a usable certificate (review
  of PR #123, P3));
  certificates after the anchor point (garbage, oversized, more than 8 in all) and
  before it; the 168 generated chains of `x509-cases.rs`, each also compared with the
  verdict `openssl verify` gave when the generator ran (`gen/gen-x509-cases.py`:
  OpenSSL agreed on 125, the 43 others are named exception classes, each backed by an
  owners' answer or a D-115 decision); `ServerKey` CertificateVerify checks for every key type
  and scheme; and the official certificates of RFC 5280 appendix C.1–C.3 and RFC 8448
  (`rfc-certs.rs` from `gen/extract-rfc-certs.py`). The owners' answers of D-115 and
  where both sides of each line are tested: 1 (SAN only, wildcard, IP entries) in the
  host tables and chain cases; 2 (SHA-1, RSA under 2,048 bits) on received certificates
  and the anchor; 3 (name constraints) on an intermediate only; 4 (8 certificates) with
  7 and 8 received; 5 (validity) at, before and after both ends; 6 (pinned server
  certificate) alone, with a wrong host and untrusted, and sent with its chain
  (question B, accepted); 8 (critical extensions, CA flag, path length, key usage,
  purpose) on the server certificate, intermediates and, since the review of PR #123,
  the anchor. Answer 7 names features that are absent. The owners' answers to the
  former open questions (2026-12-07): O-1 (no extendedKeyUsage accepted, clientAuth or
  anyExtendedKeyUsage only refused), O-6 (cases `extra-cert*`, `ignored-*`,
  `*-before-anchor`, `anchor-point-*`), O-14 (GeneralizedTime before 2050 accepted,
  with fractions or offsets refused), O-16 and G (SHA-1, unsupported and mixed
  self-signatures on anchors accepted, an anchor's small key still refused), B, C and D
  (cases named `question-*`), A and H (`anchor-cases.rs`); the confirmed ones keep
  their cases.
- `make sloptls-fuzz-run` (part of `make check`; Stage 8 criterion 3) — `sloptls-fuzz`
  with seed `0x5115` and 12,000 inputs per family (`SLOPTLS_FUZZ_SEED`,
  `SLOPTLS_FUZZ_COUNT`). Families and oracles:
  The generator's seed is the one given (until fix round 2 it was `seed | 1`, so an
  even seed ran the next odd seed's stream).
  - x509: mutations of the generated certificates (bits, bytes, a TLV's tag, length or
    contents, truncation, insertion, splicing with another generated certificate, or a
    whole other generated certificate). Oracle: when the signature verifies under a
    generated key, the tbsCertificate is one the holder of that key signed (raw DER walk
    over the generator's certificates and its `signer` record, independent of sloptls's
    parser). It is not "the original tbsCertificate": a splice can rebuild another
    certificate of the same issuer byte for byte (the fuzz report of 2026-12-07 on
    `cfeef70`, seed 0x63, was that false positive).
  - chains: half the inputs start from accepted cases; mutations are dropped, repeated,
    swapped, changed or extra certificates (also changed bytes appended at the end), a
    certificate replaced by a sibling the same issuer signed (the near-valid generated
    variants), anchors added, replaced, set to a certificate refused only for its own
    signature, or preceded by a twin with the same name and key that fails its own
    checks; other hosts and times. Unchanged cases keep their verdict; validation is
    deterministic. Oracle (`explained`): every accepted mutated chain is explained by
    the generator's metadata and the rules, walked independently of sloptls's code: at
    most 8 received certificates; up to the anchor point only unchanged generated
    certificates, each link signed by the real signer, each certificate valid at the
    time and not one some case refuses for what it is; the anchor point is the first
    certificate that is itself an anchor or whose real issuer (name and key) is an
    anchor with an accepted key, and one such anchor must pass the anchor rules (any of
    them, in file order: answer to D; if all fail, the chain must not be accepted); the
    anchor rules accept refusals of its own signature (`BadSignature`,
    `AlgorithmKeyMismatch`, `Sha1Signature`, `UnsupportedSignatureAlgorithm`,
    `PssParameters`: answers to O-16 and G); after the anchor point anything, changed
    bytes included (answer to O-6); at most 8 certificates in the path with the anchor;
    the host among the server certificate's names.
  - anchor files: PEM files built from the generated certificates (some of which the
    parser refuses) and mutated as text; oracle: a loaded file holds only parseable
    certificates, 1 to `MAX_ANCHORS`, every CERTIFICATE block is an anchor or a skipped
    block, and every skipped block is reported at its BEGIN line with a message
    (answer to A); every refusal has a message.
  - hosts: host strings and presented names; self-match, the wildcard rule, non-LDH
    names never match; IPv4/IPv6 round trips through every text form.
  - Coverage: the PASS line counts each oracle's use (seed 0x5115, 12,000 per family,
    after fix round 2: 4,000 parsed; signature oracle 882 times, 169 over another
    generated certificate; 1,033 unchanged accepted cases; accepted-chain oracle 2,988
    times, 1,677 at an anchor the case did not list, 1,176 at an anchor refused for its
    own signature, 1,656 with certificates ignored after the anchor point, 509 of them
    with changed bytes there, 134 at a matching anchor after one that failed; 3,755
    anchor files loaded, 1,067 of them with skipped blocks; 4,231 DNS names). From 1,000
    inputs on, minimums are asserted (signature oracle ≥ N/30 and ≥ N/200 over another
    certificate; accepted-chain oracle, other anchor, own-signature anchor and ignored
    certificates each ≥ N/30, ignored changed bytes ≥ N/100, later matching anchor ≥
    N/150; loaded files and DNS names ≥ N/10, files with skipped blocks ≥ N/50), so a
    change that starves an oracle fails the run. Fix round 2 also ran 200,000 inputs per
    family with seeds 0x5115, 0x2, 0x3, 0x63 and 0x1: all PASS (accepted-chain oracle
    48,737–49,021 times, 26,990–27,171 with ignored certificates, 2,293–2,404 at a later
    matching anchor; 17,487–17,570 anchor files with skipped blocks; about 230 s each).
  - A failure prints everything needed to reproduce it: for x509 the original, the
    mutation and the input in hex; for chains the case, each mutation, the certificate
    list (names or changed bytes in hex), the anchors, the host and the time.
  A panic aborts and fails the run; the runner allows 600 s.
- sloptls mutation checks (D-115; single-change mutants in scratch copies under
  `build/mutants/`, not committed):
  - Part 3's author, 2026-12-07 at `cfeef70`: eleven mutants, each failing
    `sloptls-test` (see the list below).
  - The independent review of PR #123, at `cfeef70`: fourteen mutants; eleven failed,
    three survived: the anchor's role checks removed (review finding 4), the inner and
    outer algorithm compared by OID only (finding 5), and the issuer-name recheck in the
    validation loop removed (finding 11).
  - Fix round 1, 2026-12-07 at `f4f9e26`: the eleven of the first list, the review's
    three survivors and three mutants reverting the round's fixes, each also run against
    `sloptls-fuzz` (seed 0x5115, 12,000 per family). Failed checks of `sloptls-test`:
    server certificate's signature not checked 10; CA flag not checked 6; notAfter
    compared with the wrong sign 141; a wildcard standing for several labels 3; a
    wildcard allowed in any label 13; a Common Name fallback 2; the inner/outer
    comparison dropped 8; the path length not decremented 2; extendedKeyUsage not
    required on the server certificate 3; SHA-1 taken as SHA-256 9; a non-minimal DER
    length accepted 1; the anchor's role not checked 8; inner/outer compared by OID only
    6; an anchor's key refusal reported at the received certificate 4; RSA keys not
    checked by slopcrypto 5; dashed text outside PEM blocks refused 6. `sloptls-fuzz`
    failed on 13 of them, four through the accepted-chain oracle (CA flag, several-label
    wildcard, SHA-1 as SHA-256, anchor role). **The issuer-name recheck removed is an
    equivalent mutant**: path building already chains the names, so the recheck cannot
    fail; it is kept as defence in depth (comment in `path.rs`) and both suites pass
    with it removed.
  - Fuzz round, 2026-12-07 at `454cbf6` (corrected oracles; 125 chains): the 17 above
    and an eighteenth, the link into an anchor that is in the received list not
    verified. `sloptls-test` failed on 16 (counts as above except the notAfter sign 147
    and extendedKeyUsage 5); the eighteenth passed it, so case
    `bad-link-into-received-anchor` was added and fails with that mutant (2 checks).
    `sloptls-fuzz` (seed 0x5115, 12,000) failed on 14 of 18, six through the
    accepted-chain oracle (server signature, several-label wildcard, Common Name
    fallback, extendedKeyUsage, anchor role, the eighteenth); it passed the non-minimal
    length, the anchor key position, dashed PEM text and the equivalent issuer-name
    recheck, which `sloptls-test` covers except the last.
  - Fix round 2, 2026-12-07 (after the owners' answers and the maintainer's P2/P3;
    `sloptls-test` 1,168 checks, fuzz seed 0x5115 × 12,000): 34 mutants. Kept from the
    lists above: 15. Rewritten because the answers moved their code: extendedKeyUsage
    without serverAuth accepted on the server certificate (4 failed checks), the
    anchor's role not checked (15), an anchor key error blamed on the received
    certificate (5). New, one or more per change of the round: iPAddress length not
    checked (14), dNSName syntax not checked (28), otherName contents not checked (2),
    unique-identifier unused bits not checked (10), ignoring starting one position
    early (the certificate the anchor issued dropped from the path; 154), ignored
    certificates not held to the size limit (1), the server's list not limited to 8
    (3), an unrelated certificate before the anchor point skipped (2), extendedKeyUsage
    not checked on CA certificates (4), GeneralizedTime with fractional seconds
    accepted (5), the anchor's own signature algorithm judged again (6), the
    next-anchor loop accepting on the failing anchor (24), the first error reported
    instead of the first verifying anchor's (1), the first verifying anchor ending the
    path even when it fails (2), a skipped anchor still used (12), an oversized block
    not reported (2). **All 33 non-equivalent mutants fail `sloptls-test`**; the
    issuer-name recheck is still the one equivalent mutant. `sloptls-fuzz` fails on 25
    of 34, the accepted-chain oracle catching the new path, anchor, subjectAltName,
    unique-identifier and time mutants and the anchor-file oracle the skipped anchor
    still used; it passes SHA-1 taken as SHA-256, the non-minimal length, dashed PEM
    text, the anchor key position, otherName contents, the size limit of ignored
    certificates, the error choice of D, the unreported oversized block and the
    equivalent mutant, which `sloptls-test` covers except the last.
- sloptls TLS 1.3 client (Stage 8 #13 part 4, D-117; docs/sloptls/README.md §10 has the RFC 8446
  conformance table naming the check for each requirement):
  - `sloptls-test` (and `sloptls-test-ubsan`, production library) also runs
    `tls-unit-cases.rs`: the codec; the key schedule and record layer against RFC 8448
    §3 and §5 (`rfc8448-trace.rs`, transcribed mechanically from the RFC text by
    `gen/extract-rfc8448.py`; each value tagged with section and step).
  - `make sloptls-test-run` also runs `sloptls-trace` and `sloptls-trace-ubsan`
    (test-hooks build of sloptls; slopcrypto's test-only RSA entry): the client replays
    RFC 8448 §3 and §5 byte for byte (every record it sends, the logged secrets,
    transcript hashes and verify_data, the decrypted data, the negotiated parameters);
    the sequence-number and AES-GCM usage limits; and every test against the scripted
    server of `tls-server.rs` (its own constants, key schedule and record protection in
    `sloptls/testing/tls-proto.rs`, written from the RFC, so a wrong library constant is not mirrored;
    Ed25519 chain from `gen/gen-tls-certs.py`; clients with fixed random bytes through
    `hooks::Random`): `tls-cases.rs` (successful handshakes for each suite × group,
    cookie echo and the second ClientHello's unchanged fields, the first ClientHello's
    exact extensions, IP hosts, CertificateRequest, re-fragmentation, KeyUpdate both
    ways, large and 1-byte writes and reads, backpressure, close_notify, legacy_version
    ignored with supported_versions, change_cipher_spec after the server's Finished,
    application data inside a fragmented post-handshake message, the received record
    header as additional data, and every fatal path with the alert decrypted from the
    client's output and `alert_sent`); `tls-io-cases.rs` (the output buffer under the
    review's pattern — write 16 KiB, consume all but 100 bytes, 6,000 times — and three
    other consume patterns, every buffer within its bound while 640 KiB are received,
    60 KeyUpdate requests while silent answered by one KeyUpdate before the next data;
    order independence: six stream endings — close_notify then ignored bytes, nothing,
    half a record, a forged record, a fatal alert, a KeyUpdate — each under 228
    combinations of receive chunk size, read size, eager or lazy reads and four
    positions of `receive_eof`, all giving the same data, final read result, closure,
    error and `delivered()`; the review's `[data][close_notify]` case; data readable
    after a local failure; `close()` in seven handshake states; `alert_sent` truthful);
    `tls-limit-cases.rs` (each limit of docs/sloptls/README.md §10.4 at its value and one past:
    32/33 KeyUpdates in a row, with empty records between, three runs separated by data;
    16/17 tickets and the review's 32,000 tickets; 64/65 empty records; Certificate
    messages of 524,332 and 524,333 bytes; a 2^14-byte plaintext record; inner
    plaintext 2^14 + 1 (also with 8,192 bytes of padding) and 2^14 + 2; ciphertext
    2^14 + 256 reaching decryption and 2^14 + 257 refused from its header; receive
    sequence 2^64 − 2 and 2^64 − 1; `write` at `MAX_PENDING_OUTPUT` and one below;
    `MAX_RECORD` taken behind unread data; 7 and 8 out-of-range P-256 draws; a failing
    random source).
  - `make sloptls-hooks-probe` (run by `sloptls-test-run`,
    `scripts/tests/sloptls-hooks-probe.py`): every test-only public item (a manifest;
    every item in the source whose attribute mentions `sloptls_test_hooks` must be in
    it) is used by a probe crate that must compile against the hooks rlib and fail to
    compile against the production rlib with an error naming it; a control probe must
    compile against both. Shown not to be vacuous in scratch copies: removing the gate
    of `Protection::set_sequence`, weakening the gate of `Client::buffer_capacities` to
    `cfg(any(sloptls_test_hooks, not(sloptls_test_hooks)))`, and adding an unlisted
    gated method each made it FAIL. `sloptls-test.sh` also checks by symbol that the
    hooks' symbols are in the hooks rlib, `sloptls-trace(-ubsan)` and `sloptls-fuzz`
    only, and `rsa_verify_test_entry` in the trace programs only.
  - `sloptls-fuzz` tls families (`tls-fuzz.rs`; count/4 handshakes, count/16
    post-handshake inputs; `sloptls-fuzz SEED COUNT tls` runs only these): 12 server
    setups (both suites; X25519, P-256 after a HelloRetryRequest, with a cookie; with and
    without CertificateRequest; the server signs with Ed25519 only, slopcrypto has no
    RSA or ECDSA signing, the loopback covers those keys); every input delivered in a
    random call order (receive chunk, read size, eager or lazy reads, position of
    `receive_eof`). Oracles: message mutations give the reference result (data,
    final read, closure, error, every byte the client sent) iff the server bytes are
    unchanged, else a failure with nothing delivered and, unless only bytes after the
    intact handshake were added, before the client's Finished; record mutations are
    classified before they are applied — harmless (plaintext legacy_record_version,
    change_cipher_spec at an aligned boundary before the server's Finished, bytes or a
    repeated close_notify after close_notify) must give the reference result, harmful
    (any other bit or header change, a protected record's version, CCS elsewhere, an
    empty or unknown record, truncation, a dropped, repeated or swapped record) must
    fail having delivered exactly the data of the records before the first affected
    one, with the alert as the client's last record, and before the client's Finished
    when the record is part of the handshake; unchanged messages re-fragmented with
    padding give the reference; post-handshake semantic mutations with exact results
    (request flipped, request_update 2–255, wrong KeyUpdate length, ticket fields
    changed, empty ticket, another message type) and byte-level ones (the reference, or
    a failure after exactly the first data record). The PASS line has the counts per
    setup and per oracle; minimums are enforced from 1,000 inputs on.
  - `make sloptls-loopback-run` (part of `make check`): `scripts/tests/sloptls-loopback-test.py`
    runs `openssl s_server` on 127.0.0.1 and relays its TCP connection to the standard
    streams of `sloptls-loopback` (the client opens no socket). Thirteen scenarios:
    ChaCha20/X25519/ECDSA P-256, AES-GCM/X25519/RSA-2048 (RSA-PSS), ChaCha20/P-256 after
    HelloRetryRequest/ECDSA P-384, AES-GCM/P-256 after HelloRetryRequest/Ed25519, each
    with an echo, 1 MiB from the client in one write, 200 one-byte writes, 2,000 lines
    (210 KB) from the server checked by count and FNV-1a hash, and KeyUpdate `K` and
    `k`; one scenario with `-msg` that sees exactly one client KeyUpdate per request on
    the wire, sent with the client's next data;
    the close by the client (close_notify both ways) and by the server (`Q` drops TCP
    without close_notify: the client reports `Truncated` with a `delivered=` count at
    least the 2,000 lines' bytes); an optional
    CertificateRequest (empty Certificate, handshake completes) and a required one
    (the server's certificate_required); a server without ALPN (`-tls1_3` without
    `-alpn`: refused with no_application_protocol, which s_server reports as alert 120,
    D-117 T-3 as answered on 2026-12-11; from 2026-12-07 to 2026-12-11 this scenario
    expected the connection to be accepted); an anchor file with a block that is not a
    certificate (a WARNING line, then connected); wrong host name, untrusted CA, expired certificate (s_server reports the client's
    alert 42, 48, 45 too); a TLS 1.2-only server (it refuses the TLS 1.3-only
    ClientHello with protocol_version). It needs the `openssl` command (check-env) and
    fails if it is missing; the client is a harmless test program (only local
    processes and the loopback interface).
  - Part 4 mutants (D-117, 2026-12-07, single changes in a scratch copy, each run
    against `sloptls-test`, `sloptls-trace` and `sloptls-fuzz 0x5115 4000`): fifteen,
    all detected. First failing named check: Finished not compared ("Finished
    corrupted"; 6 checks, and the fuzz oracle "connected with changed handshake
    messages"); CertificateVerify skipped ("CertificateVerify signature wrong"; 12);
    EncryptedExtensions missing from the transcript (every handshake; 13, trace 32,
    fuzz); nonce without the sequence number ("RFC 8448 3: server application data
    record (sequence 1)"; 3, trace 8); sequence number not incremented on send (27,
    trace 5, fuzz) or on receive (28, trace 10, fuzz); downgrade sentinel ignored ("TLS
    1.2 downgrade sentinel"; 4); a plaintext handshake record accepted after ServerHello
    ("plaintext handshake after ServerHello"; 5); the server name not checked in part
    3's `check_server_role` ("wrong host name" and part 3's chain cases; 30, fuzz); no
    message_hash after a HelloRetryRequest ("RFC 8448 5: server flight accepted"; 2,
    trace 15); KeyUpdate not answered ("client answers with
    KeyUpdate(update_not_requested)"; 5); ALPN protocol not checked ("ALPN protocol not
    offered"; 2); a second HelloRetryRequest accepted (3); the record length limit
    unchecked ("plaintext record of 2^14 + 1 bytes"; 6); extensions not offered accepted
    ("pre_shared_key not offered"; 14). The run found two harness bugs, fixed: a test
    loop that spun once the client had failed, and a fuzz mutation that indexed an
    emptied message.
  - Part 4 fix round 1 (2026-12-07, after merging `a8d6816`): 32 mutants in a scratch
    copy, each run against `sloptls-test`, `sloptls-trace` and `sloptls-fuzz 0x5115
    12000 tls`; all 32 fail `sloptls-trace`. They are the fifteen above (moved to the
    split `client/` files); eleven that restore a behaviour the round fixed (sent
    output prefix kept: "write 16 KiB, consume all but 100 bytes, 6,000 times: output
    buffer <= 399480 bytes (now 134258688)"; KeyUpdate answered on every receive: "60
    KeyUpdate(update_requested) while silent: nothing queued"; `receive_eof` without
    processing, and processing that waits for reads after EOF: "order independence
    (CloseNotify)" (31 checks each); abort wiping unread data: "order independence
    (Nothing)" (17); `close()` during the handshake sending close_notify only: "close()
    waiting for ServerHello" (38); `alert_sent` claiming unsent alerts (2); empty records
    ending a run, no ticket cap, no empty-record cap: "the 33rd KeyUpdate after empty
    records", "ticket 17", "empty record 65" (5 each); legacy_version checked with
    supported_versions (2)); the review's three survivors (change_cipher_spec after the
    server's Finished dropped: "change_cipher_spec after the handshake" (5); application
    data inside a fragmented post-handshake message: 10; additional data with a fixed
    0x0303: "protected record with legacy_record_version 0x0301" (6)); the
    CertificateVerify context constant (57; before the scripted server had its own
    constants this one passed every scripted-server test); and the two the review
    checked against the fuzz (read sequence number not reset at the application keys:
    138; KeyUpdate rekeying the wrong direction: 35). The fuzz alone detects 15 of 32,
    among them both of those two, m11, m13, the context constant and (after its oracle
    required a changed handshake to stop before the client's Finished) Finished not
    compared; the other 17 need an input the random mutations cannot build (a
    CertificateVerify re-signed with the Finished recomputed over it, a TLS 1.2
    ServerHello with the sentinel, a call pattern) and are left to the named checks.
    Fuzz runs, all PASS: the default `sloptls-fuzz SEED 12000` at seeds 0x5115, 1, 2, 4
    (TLS part: 3,000 handshakes, about 250 per setup; at 0x5115: 11 identical and
    reference, 1,028 message mutations refused, harmless record mutations 121 version /
    103 CCS / 195 after close_notify / 94 repeated close_notify, 531 harmful refused
    with the exact prefix, 950 re-fragmented; post-handshake 58/81/64/88/73/82/71/233 by
    class), and `sloptls-fuzz SEED 400000 tls` (100,000 handshakes and 25,000
    post-handshake inputs, 8,186 to 8,542 per setup) at seeds 0x5115, 0x77, 0xdead,
    0x63 (at 0x5115: 261 identical, 32,928 refused, harmless 3,513 / 3,419 / 6,510 /
    3,220, 17,795 harmful, 33,565 re-fragmented; post-handshake
    2,476/2,567/2,535/2,451/2,520/2,484/2,424/7,543). Note: the driver seeds with
    `seed | 1`, so seeds 2 and 3 run the same stream (the round therefore used 4).
  - T-3 round (2026-12-07, owners' answer): a missing ALPN reply is accepted ("no ALPN
    reply" with and without a server_name acknowledgement and after a
    HelloRetryRequest with CertificateRequest: `Alpn::NotConfirmed`, data both ways);
    wrong, repeated and malformed replies are refused (ten named cases); the fuzz has
    16 setups (four with a server without ALPN, whose reference result must report
    `Alpn::NotConfirmed`, the others `Confirmed`). Mutant "any ALPN reply accepted"
    (the reply recorded without any check): `sloptls-trace` fails 34 checks, among
    them all ten refusal cases ("ALPN protocol not offered" first) and "handshake ...:
    negotiated, http/1.1 confirmed"; the fuzz fails its reference handshake.
  - T-3 answered again (2026-12-11, question 138.a: refused). The tests were changed
    first (commit `5f77d3f`) and fail on the code that accepted: the three "no ALPN
    reply" success cases became refusal cases, with a fourth under AES-128-GCM, each
    checking status, alert, `alert_sent`, the alert on the wire (2, 120), the message
    "the server did not agree to http/1.1 (ALPN)", that nothing was negotiated and that
    `write` is refused (`sloptls-trace`: FAIL 28 of 858 checks before the fix, PASS 858
    after); the loopback scenario with a server without ALPN expects
    no_application_protocol again (FAIL "timed out waiting for client event ERROR",
    12 of 13, before; 13 of 13 after). The fuzz is back to 12 setups, every server
    confirming ALPN and every reference result required to report
    `Alpn::Confirmed(b"http/1.1")` (a refusing setup has no successful reference to
    mutate); the refusal itself is covered by the named cases. The ten wrong, repeated
    and malformed reply cases are unchanged.
  - Maintainer's P2s (2026-12-07), tests committed before the fixes and failing on the
    code of `7889d11` (with only the test-build observation added; 14 failed checks):
    `receive_limits` in `tls-limit-cases.rs` (AES-128-GCM: received sequence 2^24 − 1
    accepted, 2^24 refused with internal_error and nothing delivered; a KeyUpdate at
    2^24 − 1 starts the new key at 0, which then has the same limit; ChaCha20-Poly1305's
    bound stays the sequence space, `records`); `record_storage` in `tls-io-cases.rs`
    (both AEADs, contents of 1, 100 and 16,384 bytes, starting capacities 0–7 and the
    content length to 29 more: the buffer has room for the whole record when the
    plaintext is copied, which `Protection::grew_with_plaintext` observes in the test
    build independently of the allocator; after a forced failure,
    `Protection::fail_next_seal`, the output is as before and the record's span is
    zero). What this cannot show is in docs/sloptls/README.md §10.9. The loopback has a 13th
    scenario: an anchor file whose first block is not a certificate gives a WARNING
    naming line 1 and the connection still succeeds.
- No further QEMU suite for sloptls: it makes no system calls besides memory, so the host run
  executes the same static binary a VM would (D-115, and for part 4's library D-117;
  the loopback suite uses only local processes). The TLS client gets system tests
  with part 6 (the `spam repo` commands, D-120; Stage 8 criteria 7 and 11); part 5
  (D-119) is the download library and runs on the host like PR #111's.
- `tests/sloptls/boot.sl`, in a booted Slopinux in QEMU (D-240): `sloptls-test` passes there
  too. `make run-tests` runs it in sloptls's own repository, and here `make run-test-sdk` does.

## In sloptls's own repository

All suites above move with the library, and none stays in `Slopinux/slopinux`. `make check`
runs them, Clippy for every crate, a second build of the library and the UBSan programs, and the
check that these programs have traps and link the UBSan libraries. `make release` writes the
source archive and builds the library from it (D-254). Here, `make split-test-sloptls` writes
that repository and runs its quick targets. `spam`'s HTTPS suites also use the library; they are
in [spam's TESTING.md](https://github.com/Slopinux/spam/blob/main/docs/spam/TESTING.md).
