# sloptls status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### sloptls

- **State:** UNIT-TESTED
- **Implemented:** Stage 8 #13 part 3 (D-115): strict DER reader; X.509 parser (RFC 5280 §4.1, profile checks); signature algorithms RSA PKCS#1 v1.5/PSS (SHA-256/384/512), ECDSA P-256/SHA-256 and P-384/SHA-384, Ed25519 through slopcrypto; key policy of D-110; path building in the server's order and RFC 5280 §6 validation (no revocation, name constraints and policy extensions refused); host names (RFC 9525, subjectAltName only, IPv4/IPv6); PEM trust-anchor files (unparseable certificates skipped with warnings); `ServerKey` for CertificateVerify; limits in `limits.rs`; Stage 8 #13 part 4 (D-117): TLS 1.3 client, sans-I/O `Client`: record layer (RFC 8446 §5), key schedule (§7), handshake state machine with HelloRetryRequest, CertificateRequest (empty Certificate), KeyUpdate, ignored tickets, close_notify; X25519/P-256, ChaCha20-Poly1305/AES-128-GCM, SNI, ALPN http/1.1 (a server that does not confirm it is refused, T-3 as answered 2026-12-11); every failure with its RFC alert; bounded buffers; data kept across EOF and failures, call-order independent; test-hooks build for the RFC 8448 replays and the scripted-server tests
- **Missing:** nothing planned; `spam` uses it for `https` (D-119, D-120); D-115 answers implemented in fix round 2; email entries with a quoted local part holding a space or `@` refuse the certificate by the owners' decision (question 189, 2026-12-11); D-117 questions all answered 2026-12-07, T-3 again and T-7/T-8/receive limit confirmed 2026-12-11
- **Builds:** ok 2026-12-11 (container build, ELF audits, Clippy on 6 targets)
- **Tests:** `sloptls-test` 1,281 checks (part 3, codec, key schedule, records; 2026-12-11, after merging PR #123's fix round 3) and `sloptls-trace` 858 checks (RFC 8448 §3/§5 replayed byte for byte; scripted server: successes, every fatal path, buffers, call order, close, every limit at its boundary), each in normal and UBSan-trap builds; hooks compile probe; `sloptls-fuzz` 5 families incl. TLS over 12 setups (part 3: signature, accepted-chain and anchor-file oracles, counted, with minimums; 200,000 × 5 seeds PASS); 168 OpenSSL-checked chains (125 agree), RFC 5280/8448 certificates; OpenSSL `s_server` loopback 13 of 13 scenarios; mutants (D-115, D-117 fix round 1: 32 of 32 caught); `make check`, `make run-tests` and `make release` in its future repository PASS 2026-12-23 (D-254)

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-254),
   just before `spam`. The files are ready; the first release there is 0.1.0.
2. Independent review (none so far).
