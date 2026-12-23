# sloptls — Slopinux's TLS library

`sloptls/` is the original TLS library of Stage 8 #13 (D-094). It is a `#![no_std]`
Rust crate (only `core` and `alloc`, no crates), built by `make` without Cargo like
`spam` (D-065), and it calls C slopcrypto for every cryptographic operation. Like the
rest of Slopinux's crypto it has had **no independent review and is not secure or
production-ready** (AGENTS.md §8a).

| Part | Content | State |
|---|---|---|
| 1 (D-094) | slopcrypto: SHA-384, HKDF, ChaCha20-Poly1305, AES-128-GCM, X25519 | merged |
| 2 (D-110) | slopcrypto: P-256 ECDH, ECDSA P-256/P-384, RSA PKCS#1 v1.5/PSS verification | PR #114 |
| 3 (D-115, this document) | sloptls: DER, X.509 parsing, chain validation, host names, trust anchors | PR #123 |
| 4 (D-117, §10 below) | sloptls: TLS 1.3 record layer, key schedule and handshake (RFC 8448 traces) | this branch |
| 5 (D-119) | `https://` in SPAM's download library (`spam/src/transport.rs`, `http.rs`) | branch `stage8-13e-https-download` |
| 6 (D-120) | `https://` repositories in the `spam repo` commands with `--ca FILE` | branch `stage8-13f-https-repos` |

Decisions: D-094 (scope), D-110 (key and signature policy), D-115 (part 3, including
the owners' answers of 2026-12-07: the eight answers given with the task, and their
answers to every open question, O-1 to O-17 and the review's A to H, given later the
same day and implemented in fix round 2), D-117 (part 4, the TLS 1.3 client, with its
questions T-1 to T-11 and the owners' answers recorded there, including the answers of
2026-12-11 to questions 138, 139, 142 and 143: T-3 changed back to refusing a server
that does not confirm ALPN, the rest confirmed as built).

## 1. Modules

Part 3's modules; part 4's are listed in §10.1.

| File | What |
|---|---|
| `der.rs` | strict DER reader: identifiers, lengths, INTEGER, BOOLEAN, NULL, BIT STRING, OID |
| `time.rs` | UTCTime/GeneralizedTime as RFC 5280 profiles them; `UnixTime` |
| `oid.rs` | every OID recognised, with its source |
| `name.rs` | Name structure checks; names are compared as encoded bytes |
| `algorithm.rs` | signature algorithm identifiers, subject public keys, the key policy |
| `extensions.rs` | basicConstraints, keyUsage, extendedKeyUsage, subjectAltName; criticality |
| `cert.rs` | `Certificate::parse` and the certificate's own signature check |
| `verify.rs` | the FFI calls into slopcrypto (the crate's only `unsafe` code) |
| `host.rs` | the host name (DNS, IPv4, IPv6) and subjectAltName matching |
| `anchors.rs` | `TrustAnchors` from a PEM file |
| `path.rs` | path building and RFC 5280 §6 validation: `verify_server` |
| `scheme.rs` | TLS 1.3 signature schemes and `ServerKey` (CertificateVerify) |
| `error.rs` | `Error`, `ErrorKind`, `Position`, `Alert` |
| `limits.rs` | every size and count limit |

The FFI declarations (`slop_ecdsa_p256_sha256_verify`, `slop_ecdsa_p384_sha384_verify`,
`slop_rsa_pkcs1_v15_verify`, `slop_rsa_pss_verify`, `slop_ed25519_verify`, `EINVAL`,
`EBADMSG`) live in the shared FFI crate `sloplibc/rust/ffi.rs`, as D-065 prescribes,
written from `slopcrypto.h`. A program that uses sloptls links `libslopcrypto.a`.

## 2. API for parts 4 and 5

```rust
// Trust anchors: the bytes of the file the user named with --ca (part 5 reads it).
// Certificates the parser refuses are skipped (owners' answer to A); the anchors come
// out only together with the list of skipped blocks, which callers show as warnings.
TrustAnchors::from_pem(file: &[u8]) -> Result<LoadedAnchors, AnchorError>
LoadedAnchors::into_parts(self) -> (TrustAnchors, Vec<SkippedAnchor>)   // #[must_use]
LoadedAnchors::skipped(&self) -> &[SkippedAnchor]
SkippedAnchor { line: usize, kind: ErrorKind }           // BEGIN line; kind.message()
TrustAnchors::from_der(certs: &[&[u8]]) -> Result<TrustAnchors, (usize, ErrorKind)>
AnchorError { kind: AnchorErrorKind, line: usize }       // kind.message() for the user

// The host the user asked for: "example.org", "192.0.2.1", "2001:db8::1", "[2001:db8::1]".
ServerName::parse(host: &[u8]) -> Result<ServerName, ErrorKind>   // Dns | Ipv4 | Ipv6

// The certificate_list of a TLS 1.3 Certificate message, in the order received
// (cert_data of each CertificateEntry; extensions are part 4's business).
verify_server(certificates: &[&[u8]], anchors: &TrustAnchors, name: &ServerName,
              now: UnixTime) -> Result<ServerKey, Error>
UnixTime(i64)                       // seconds since 1970-01-01T00:00:00Z; the caller's clock

// The server's key, for CertificateVerify (RFC 8446 4.4.3).
ServerKey::schemes(&self) -> &'static [SignatureScheme]
ServerKey::verify(&self, scheme: SignatureScheme, content: &[u8], signature: &[u8])
    -> Result<(), ErrorKind>       // SchemeNotAllowed | BadHandshakeSignature | InvalidPublicKey
SignatureScheme::{from_u16, to_u16}
scheme::CERTIFICATE_VERIFY_SCHEMES   // for signature_algorithms
scheme::CERTIFICATE_SIGNATURE_SCHEMES // for signature_algorithms_cert

// Errors.
Error { kind: ErrorKind, position: Position }   // Position: None | Received(i) | Anchor
ErrorKind::alert() -> Alert          // Alert::code() is the RFC 8446 6.2 byte
ErrorKind::message() -> &'static str

// Lower level, for tests and part 4's RFC 8448 traces (which use a 1,024-bit key the
// policy refuses: part 4 takes the key from the parsed certificate and verifies with
// slopcrypto's test-only RSA entry, D-110).
Certificate::parse(der: &[u8]) -> Result<Certificate, ErrorKind>
Certificate::{tbs, signature, signature_algorithm, public_key, issuer, subject,
              not_before, not_after, serial, version, extensions, verify_signature_by}
```

Callers before and after fix round 2 (2026-12-07):

```rust
// before
let anchors = TrustAnchors::from_pem(&bytes).map_err(report)?;
// after
let (anchors, skipped) = TrustAnchors::from_pem(&bytes).map_err(report)?.into_parts();
for s in &skipped {
    warn(format!("{}:{}: certificate skipped: {}", path, s.line, s.kind.message()));
}
```

`AnchorErrorKind::Certificate(ErrorKind)` is gone (such blocks are skipped now);
`AnchorErrorKind::NoUsableCertificate(ErrorKind)` is new (every block was skipped; the
kind and line are the first skipped block's). `ErrorKind::UnusedCertificates` is gone:
certificates after the anchor point are ignored (O-6), and one before it that does not
chain is `IssuerMismatch` as before. `NotServerAuth` no longer occurs for a server
certificate without extendedKeyUsage (O-1).

`ServerKey::schemes`: an RSA key (rsaEncryption) gives rsa_pss_rsae_sha256/384/512; a
P-256 key ecdsa_secp256r1_sha256; a P-384 key ecdsa_secp384r1_sha384; an Ed25519 key
ed25519. RSASSA-PKCS1-v1_5 is never accepted in CertificateVerify (RFC 8446 4.4.3), and
rsa_pss_pss_* is absent because RSASSA-PSS keys are refused (O-8, confirmed by the owners). An
ECDSA CertificateVerify signature is a DER ECDSA-Sig-Value, converted as in X.509.

Errors and alerts (part 4 sends `kind.alert()`; part 5 prints `kind.message()` with the
position):

| Alert | Kinds |
|---|---|
| bad_certificate (42) | `Der`, `Malformed`, `TooLarge`, `DuplicateExtension`, `BadSignature`, `IssuerMismatch`, `NoSubjectAltName`, `HostNameMismatch` (RFC 9525 6.6), `InvalidHostName` |
| unsupported_certificate (43) | `UnsupportedVersion`, `Sha1Signature`, `UnsupportedSignatureAlgorithm`, `PssParameters`, `SignatureAlgorithmMismatch`, `AlgorithmKeyMismatch`, `UnsupportedKeyAlgorithm`, `UnsupportedCurve`, `CompressedPoint`, `RsaKeyTooSmall`, `RsaKeyTooLarge`, `RsaExponent`, `InvalidPublicKey`, `UnknownCriticalExtension`, `NameConstraints`, `PolicyProcessing` |
| certificate_expired (45) | `Expired`, `NotYetValid` |
| certificate_unknown (46) | `EmptyChain`, `ChainTooLong`, `NotCa`, `PathLengthExceeded`, `MissingKeyCertSign`, `MissingDigitalSignature`, `NotServerAuth`, `LeafIsCa` |
| unknown_ca (48) | `UnknownIssuer` |
| illegal_parameter (47) | `SchemeNotAllowed` |
| decrypt_error (51) | `BadHandshakeSignature` |
| internal_error (80) | `CryptoFailure` (slopcrypto returned an errno other than EINVAL/EBADMSG) |

## 3. Limits

Each is tested at the limit and one past it (`tests/sloptls/`).

| Limit | Value | Error |
|---|---|---|
| certificate size (DER) | 65,536 bytes, also for received certificates after the anchor point, which are otherwise not looked at | `TooLarge(CertificateSize)` |
| certificates in the server's list (ignored ones included), and in the path counting the anchor | 8 (owners' answer 4; O-12) | `ChainTooLong` |
| extensions per certificate | 64 | `TooLarge(Extensions)` |
| subjectAltName entries | 1,024 | `TooLarge(SubjectAltNames)` |
| extendedKeyUsage entries | 64 | `TooLarge(ExtendedKeyUsages)` |
| RDNs per Name / attributes per RDN | 64 / 16 | `TooLarge(NameRdns / RdnAttributes)` |
| OID contents / one arc | 64 bytes / 128 bits | `Der(BadOid)` |
| DER length field | 4 bytes | `Der(NonMinimalLength)` |
| RSA modulus parsed at all | 16,384 bits (policy: 2,048–4,096) | `RsaKeyTooLarge` |
| trust-anchor file | 4 MiB, 1,024 CERTIFICATE blocks (skipped ones included) | `FileTooLarge`, `TooManyCertificates` |
| host name / label | 253 / 63 bytes | `InvalidHostName` |

Nothing recurses on input: every structure has a fixed shape read by its own code.
Every loop is bounded by one of these limits or by the input length; the duplicate
extension check is pairwise over at most 64 entries; host matching is linear in the
subjectAltName entries; path building tries at most every anchor once per certificate.
Allocations: `Vec`s for the parsed path (at most 8), the anchors' DER and subjects and
the skipped blocks (bounded by the file limits), and the owned server key. Parsing
borrows from the input.

## 4. What is accepted

- **DER** (X.690 §10): low tag numbers only; definite, shortest lengths; minimal
  INTEGERs; BOOLEAN 0x00/0xFF only, and DEFAULT values (critical FALSE, cA FALSE,
  version v1) never encoded explicitly (question F); BIT STRINGs: unused-bits count 0
  to 7 and the unused bits zero for every BIT STRING (X.690 11.2.1; the unique
  identifiers since the review's P3), whole bytes only for keys and signatures, and no
  trailing zero bits in named bit lists (keyUsage, X.690 11.2.2); SET OF components in
  DER order; no bytes after a structure.
- **Certificates** (RFC 5280 §4.1): inner and outer signature algorithm byte-identical;
  serial positive and at most 20 bytes (O-15); non-empty issuer; empty subject only with
  a critical subjectAltName; extensions only in v3 and at most once each; every
  subjectAltName entry well formed (§4a). Only version 3 certificates are used in a
  path, the anchor included (O-11). Unique identifiers are checked as BIT STRINGs and
  otherwise ignored.
- **Times** (RFC 5280 4.1.2.5): UTCTime `YYMMDDHHMMSSZ` for 1950–2049, GeneralizedTime
  `YYYYMMDDHHMMSSZ` for any year 0000–9999 (owners' answer to O-14: also before 2050,
  which RFC 5280 tells CAs not to produce and one Mozilla root does); no fractions,
  offsets or leap seconds; real dates of the proleptic Gregorian calendar.
- **Signature algorithms**: sha256/384/512WithRSAEncryption (parameters NULL or absent,
  RFC 4055 §5); RSASSA-PSS with hash SHA-256/384/512, MGF1 of the same hash and salt =
  hash length, no trailerField (D-110 answer 5); ecdsa-with-SHA256 only with a P-256
  key and ecdsa-with-SHA384 only with a P-384 key (D-110 answer 3; parameters absent);
  Ed25519 (absent parameters). SHA-1 in any signature that is verified is
  `Sha1Signature` (owners' answer 2). A trust anchor's own signature is never judged,
  neither its value nor its algorithm (owners' answers to O-16 and G): a SHA-1 or
  otherwise refused self-signature on an anchor does not matter.
- **Keys**: rsaEncryption (NULL parameters) of 2,048–4,096 bits with e = 65537 (D-110
  answers 1 and 2; owners' answer 2); EC P-256/P-384 by namedCurve, uncompressed points
  only (D-110 answer 6); Ed25519. Every certificate's key is checked when the chain is
  validated, the anchor's and the server's included: first the owners' policy, then
  slopcrypto's own key checks, so a key that could never verify anything is refused
  there and not first when it is used (`InvalidPublicKey`). slopcrypto has no key-check
  function; its verification functions check the key before the signature, so sloptls
  calls them with a signature that cannot be right: r = s = 0 for ECDSA (EINVAL for a
  malformed or off-curve point, else EBADMSG), an empty signature for RSA (EINVAL for a
  bad encoding, size, even modulus or exponent, else EBADMSG for the length), without
  any arithmetic. The even modulus is the one case only slopcrypto catches. Ed25519 keys
  cannot be checked apart from a signature. Not accepted: RSASSA-PSS keys (O-8), other
  curves, DSA, Ed448.

## 4a. subjectAltName entries (review of PR #123, P2)

Every GeneralName form is checked when the certificate is parsed; an entry that is not
well formed refuses the certificate (`Malformed("subjectAltName …")` or a `Der` error),
so it can never be skipped next to an entry that matches. What each form must be
(RFC 5280 4.2.1.6):

| Form | Checked at parse time | Used for matching |
|---|---|---|
| otherName `[0]` | a type OID, then `[0]` holding exactly one DER value (the value is not interpreted) | no |
| rfc822Name `[1]` | visible ASCII (no controls, spaces or non-ASCII), exactly one `@` with text on both sides; a quoted local part holding a space or an `@` (`"john smith"@example.org`), valid as an RFC 2821 Mailbox, is refused **by decision** (owners' answer to question 189, below) | no |
| dNSName `[2]` | the preferred name syntax: LDH labels of 1–63 bytes without a hyphen at either end, 253 bytes in all, no trailing dot; optionally `*` as the whole leftmost label | DNS hosts (§6) |
| x400Address `[3]` | the ORAddress components in order: a SEQUENCE, then optionally a SEQUENCE and a SET (contents not interpreted) | no |
| directoryName `[4]` | exactly one Name, checked like the subject, not empty | no |
| ediPartyName `[5]` | an optional `[0]` and a required `[1]`, each one non-empty DirectoryString | no |
| uniformResourceIdentifier `[6]` | visible ASCII, a scheme (a letter, then letters, digits, `+`, `-`, `.`), a colon and at least one byte after it | no |
| iPAddress `[7]` | exactly 4 or 16 bytes | IP hosts (§6) |
| registeredID `[8]` | an OBJECT IDENTIFIER | no |
| any other tag, or a form with the wrong constructed bit | refused | — |

The SEQUENCE must hold at least one entry and at most 1,024. Contents marked "not
interpreted" cannot change a verdict: no check reads them. Well-formed entries that
cannot match are passed over by matching: other forms, the other address family, and
wildcards that O-13 never matches (`*.example`). OpenSSL accepts the malformed
entries this table refuses, except an otherName without a value and an unknown tag
(generator exception class `san-strict`).

Two of these refusals were confirmed by the owners (relayed by the project member who
forwards the owners' decisions, 2026-12-11):

- **A malformed dNSName next to a matching one** (an underscore, a partial wildcard such
  as `f*.example`): the whole certificate is refused, even when another of its names
  matches (question 140, answer (a), as built). RFC 9525 6.3 would only have ignored
  such a name; CA/Browser Forum rules forbid both in public certificates.
- **An email address with a quoted local part** that holds a space or an `@`: the
  maintainer's review of PR #123 (2026-12-07, P2) rated this refusal a defect, because
  such a Mailbox is valid (RFC 2821 §4.1.2) and the certificate is refused even when its
  dNSName matches the host. The owners decided to **keep refusing such certificates**
  (question 189, answer (c)); the email check is unchanged. Pinned in
  `tests/sloptls/cert-cases.rs`: a certificate with a matching dNSName next to
  `"john smith"@example.org` or `"john@home"@example.org` is refused
  (`Malformed("subjectAltName rfc822Name")`); next to `"john"@example.org` or
  `john.smith@example.org` it parses, as before.

## 5. Path building and validation

The path is the server's list in the order sent (RFC 8446 4.4.2). From the first
certificate on: if it is byte for byte a trust anchor, the path ends there with it as
anchor (owners' answer 6: a self-signed or pinned server certificate); else the anchors
whose encoded subject equals its encoded issuer are tried in file order, and the first
whose key verifies its signature **and that passes its own checks** ends the path
(owners' answer to D); else the next certificate in the list must have that issuer as
its subject. Otherwise the chain is refused. No reordering, no alternative paths (O-5).
Every certificate in the anchor file is a trust anchor, also an intermediate (O-7).
Names chain by byte equality of their DER encodings (O-4).

**The anchor point** (owners' answer to O-6): the received certificate where the path
reaches its anchor in one of the first two ways. Everything after it is ignored: not
parsed, not checked, not counted in the path; only the input limits still hold for it
(the server's list has at most 8 entries, each at most 65,536 bytes), so an attacker
gains no parsing surface. Everything before it is in the path: an unrelated, unparseable
or out-of-order certificate there refuses the chain (`IssuerMismatch`, or its parse
error, at its position). A pinned server certificate sent with its chain is the case
where the anchor point is 0 (owners' answer to B).

**Several matching anchors** (owners' answer to D; the error shown confirmed by the
owners as question 141, answer (a), relayed by the project member who forwards the
owners' decisions, 2026-12-11): an anchor whose key the policy or
slopcrypto refuses, or whose key does not verify the certificate's signature, is passed
over. If anchors verify the signature but every one of them fails its own checks
(validity, version, key, extensions, role), the chain is refused with **the error of
the first anchor, in file order, whose key verified the signature**: that anchor is the
certificate's real issuer, and its error (for example `Expired` at `Anchor`) says what
to fix; an earlier anchor that only had the right name says nothing about it. If no
anchor verified, the first error stands as before: a refused anchor key at `Anchor`, a
signature that does not verify (or an algorithm its key cannot take) at the received
certificate; and the walk continues with the next received certificate when it names
that issuer.

RFC 5280 §6.1, step by step. "i" is RFC 5280's numbering: certificate 1 is issued by
the anchor, certificate n is the server's (`certificates[0]`).

| RFC 5280 step | What sloptls does |
|---|---|
| 6.1.1 (a) path length n | the built path; n + 1 (with the anchor) at most 8 |
| 6.1.1 (b) current time | the caller's `UnixTime` |
| 6.1.1 (c), (e)–(g) policy inputs | none: policies are not processed (see 6.1.3 (d)–(f)) |
| 6.1.1 (d) trust anchor | a certificate from the anchor file; beyond RFC 5280 it must itself be v3, within its validity, have an accepted key, no name constraints, policy or unknown critical extensions, and either be the server's certificate (owners' answer 6) or have cA, keyCertSign and (if extendedKeyUsage is present) serverAuth; its pathLenConstraint is applied (O-9, confirmed). Its own signature, value and algorithm, is never judged (O-16, G) |
| 6.1.1 (h), (i) initial subtrees | none (no name constraints in effect) |
| 6.1.2 initialisation | working key and issuer name from the anchor; max_path_length = n, lowered to the anchor's pathLenConstraint |
| 6.1.3 (a)(1) signature | verified with the working key, under an accepted algorithm that fits it, over the exact received tbsCertificate |
| 6.1.3 (a)(2) validity | notBefore ≤ now ≤ notAfter, inclusive, no tolerance (owners' answer 5) |
| 6.1.3 (a)(3) revocation | not checked (owners' decision D-094 5) |
| 6.1.3 (a)(4) issuer name | byte equality with working_issuer_name |
| 6.1.3 (b), (c) subtrees | nothing to check: a certificate with nameConstraints refuses the chain (owners' answer 3), so the subtrees stay unrestricted |
| 6.1.3 (d)–(f) policies | not processed. Without policyConstraints (refused) and initial-explicit-policy, explicit_policy stays above 0 (it starts at n + 1 and falls by at most n − 1 before 6.1.5), so these steps can never fail the path; certificatePolicies is ignored when non-critical and refused when critical (O-10) |
| 6.1.4 (a), (b) policy mappings | policyMappings refuses the chain (`PolicyProcessing`) |
| 6.1.4 (c)–(f) next working values | done |
| 6.1.4 (g) name constraints | `NameConstraints` (owners' answer 3) |
| 6.1.4 (h)–(j) policy counters | policyConstraints and inhibitAnyPolicy refuse the chain |
| 6.1.4 (k) cA | basicConstraints with cA TRUE required; v1/v2 certificates are refused anyway |
| 6.1.4 (l) max_path_length | > 0 and decremented for every certificate that is not self-issued |
| 6.1.4 (m) pathLenConstraint | applied |
| 6.1.4 (n) keyUsage | keyCertSign required; a CA without keyUsage is refused too (RFC 5280 4.2.1.3 requires it) |
| 6.1.4 (o) other critical extensions | refused (`UnknownCriticalExtension`) |
| 6.1.5 (a), (b) explicit_policy | policyConstraints refused |
| 6.1.5 (c)–(e) working key | returned as `ServerKey` |
| 6.1.5 (f) other critical extensions | refused |
| 6.1.5 (g) policy tree | not processed (see 6.1.3 (d)–(f)) |
| 6.2 path building, 6.3 CRLs | own builder above; no CRLs (D-094 5) |

TLS-specific checks on the server's certificate: keyUsage, if present, has
digitalSignature (RFC 8446 4.4.2.2); extendedKeyUsage, if present, has serverAuth
(owners' answer to O-1: a certificate without the extension is accepted, as RFC 5280
4.2.1.12 allows; anyExtendedKeyUsage does not count, O-3); cA TRUE only if the certificate is
itself the anchor (O-2); the host name (§6). An intermediate's extendedKeyUsage, if
present, must contain serverAuth (O-3). No OCSP, no client-certificate purposes (owners'
answer 7).

Order of checks: while the path is built, each received certificate is parsed when the
walk reaches it and the anchor is checked when it is found; then the path length; then
each certificate from the anchor down to the server's, each one signature, validity,
issuer name, profile (version, algorithms, key, critical extensions), then its role.
The first failure is returned with its position.

## 6. Host names (RFC 9525, owners' answer 1)

Only subjectAltName, never the Common Name; a certificate without subjectAltName is
`NoSubjectAltName`. The host string is classified once: `[...]` or anything with a
colon is IPv6 (RFC 4291 2.2 text forms; no zone identifiers); a string whose last label
is all digits must be dotted-decimal IPv4 (four numbers 0–255, no leading zeros); the
rest must be a DNS name of LDH labels (1–63 bytes, no hyphen at either end, 253 bytes
in all), compared in lower case. Refused hosts (O-13): trailing dot, U-labels or other
non-ASCII bytes, underscores, empty labels. IP hosts match only iPAddress entries (4 or
16 bytes, byte equality; an IPv4-mapped IPv6 address is IPv6); DNS hosts match only
dNSName entries. A dNSName matches label by label, ASCII case-insensitively; a wildcard
only as the complete leftmost label, the only `*`, followed by at least two labels
(O-13: `*.example` never matches), standing for exactly one label. A presented name that
is not well formed never reaches matching: the certificate was refused when it was
parsed (§4a).

## 7. The trust-anchor file

PEM (RFC 7468) read strictly inside blocks: `-----BEGIN CERTIFICATE-----` blocks with
base64 lines (standard alphabet, canonical padding, no blanks, no headers), LF or CRLF.
Outside blocks every line that is not a well-formed `-----BEGIN LABEL-----` or
`-----END LABEL-----` boundary is text and is ignored (RFC 7468 §2): separators of
dashes or `=`, `#` comments and OpenSSL's `-text` output included. A well-formed BEGIN
with another label refuses the whole file: a label ending in `PRIVATE KEY` gives
`PrivateKey` ("contains a private key; it must hold certificates only"; question H),
any other `UnexpectedLabel`; a well-formed END outside a block is `EndWithoutBegin`.
Errors give a line number and never echo file contents. At least one certificate.

**A CERTIFICATE block the certificate parser refuses is skipped** (owners' answer to
question A, 2026-12-07): a certificate that is not strict DER or breaks a profile rule
(a serial number that is zero, negative or over 20 bytes (O-15), explicitly encoded
DEFAULT values (F), a malformed subjectAltName entry, and so on), or a block larger
than a certificate may be. It is reported as a `SkippedAnchor` with the line of its
BEGIN boundary and the reason; the other certificates are used. What is skipped is
exactly what `Certificate::parse` refuses: checks that belong to validation
(algorithms, keys, validity, CA role) are left until a chain ends at that anchor, so a
root with a refused key loads and fails only the chains that end at it. Everything
else still refuses the whole file: a block that is not valid base64, a malformed
boundary, another label, a private key (H). A block larger than a certificate may be is
not decoded, but its base64 is checked in full all the same (alphabet, padding only in
the last quartet, unused bits zero, whole quartets): before the maintainer's review of
PR #123 (2026-12-07, P3) only its alphabet was, so bad padding or an incomplete final
quartet in it counted as a skipped certificate and the rest of the file loaded. A file whose blocks are all skipped is
`NoUsableCertificate` (with the first block's reason and line): the result is never an
empty trust set. Skipped blocks count against the 1,024-block limit, so their list is
bounded.

Measured on 2026-12-07 after fix round 2 (a scratch program in `build/`, not a test):
the dev container's system bundle `/etc/ca-certificates/extracted/tls-ca-bundle.pem`
(113 Mozilla roots) loads with **107 anchors and 6 skipped**, all six for serial number
0 (O-15): Go Daddy Root Certificate Authority - G2, Hellenic Academic and Research
Institutions ECC RootCA 2015 and RootCA 2015, Security Communication RootCA2, Starfield
Root Certificate Authority - G2 and Starfield Services Root Certificate Authority - G2.
Certum Trusted Network CA 2 (a GeneralizedTime `notAfter` in 2046) now loads (O-14).
Of the 107 anchors, two can never end a path because of their key: NetLock Arany
(Class Gold) Főtanúsítvány (RSA exponent other than 65537, D-110 answer 2) and
e-Szigno TLS Root CA 2023 (P-521, D-094); three have a SHA-1 self-signature
(ACCVRAIZ1, Certum Trusted Network CA, TWCA Root Certification Authority), which no
longer matters (O-16). None is expired on that date. Before the answers the whole file
was refused (`Der(BadTime)`, line 634).

## 8. Not implemented

Revocation (CRL, OCSP; owners' decision);
name constraints and certificate policy processing (refused when present); client
certificates; session resumption and 0-RTT (owners' answer 7); IDNA conversion of
U-labels (callers must pass A-labels); name comparison beyond byte equality; path
search beyond the server's order; RSASSA-PSS keys.

## 8a. The owners' answers and their consequences

D-115 lists every former open question with the owners' answer of 2026-12-07: O-1 to
O-17 from part 3, A to H from the independent review of PR #123; and the answers of
2026-12-11 to questions 140, 141 and 189 (the maintainer's P2). The table shows what
the answers mean in practice; "measured" results come from the generated cases
(`x509-cases.rs`) or the bundle measurement in §7.

| Real-world case | Before the answers | sloptls now | OpenSSL (`verify -x509_strict -purpose sslserver`) | Answer |
|---|---|---|---|---|
| Server sends its root after its chain, root in the anchor file | accepted | accepted | accepted (measured) | O-6 |
| Server sends an unrelated or cross-signed certificate after its chain | refused, `UnusedCertificates` | accepted, ignored after the anchor point | accepted (measured) | O-6 |
| Server sends an unparseable certificate after its chain | refused (parse error) | accepted, not parsed | not measured (OpenSSL cannot load it) | O-6 |
| Server sends an unrelated certificate between its own and the intermediate | refused, `IssuerMismatch` | refused, `IssuerMismatch` | accepted (measured) | O-5, O-6 |
| Server sends more than 8 certificates, most of them after its chain | refused, `ChainTooLong` | refused, `ChainTooLong` | accepted (measured) | O-12 |
| Pinned server certificate sent together with its chain | refused, `UnusedCertificates` | accepted | accepted (measured) | B |
| Pinned self-signed certificate from `openssl req -x509 -addext subjectAltName=…` (cA TRUE, no EKU) | refused, `NotServerAuth` | accepted | accepted (measured) | C (moot), O-1 |
| Server certificate without EKU from a CA | refused, `NotServerAuth` | accepted | accepted (measured) | O-1 |
| Server certificate with EKU clientAuth only, or anyExtendedKeyUsage only | refused, `NotServerAuth` | refused, `NotServerAuth` | refused (measured) | O-1, O-3 |
| Expired and valid copies of one root in the file, expired first | refused, `Expired` at the anchor | accepted | accepted (measured) | D |
| Every matching root fails its own checks | refused, first one's error | refused, the first verifying one's error | refused (measured) | D, question 141 |
| The container's Mozilla bundle as the anchor file | whole file refused | loads: 107 anchors, 6 skipped with warnings | loads | A, O-14, O-15 |
| A root with serial number 0 (six Mozilla roots) | file refused | skipped with a warning | accepted (review) | A, O-15 |
| A root with a GeneralizedTime before 2050 (Certum Trusted Network CA 2) | file refused | accepted | accepted (review) | O-14 |
| A root whose self-signature pairs a P-384 key with ECDSA/SHA-256 (three Mozilla roots) | accepted | accepted | accepted (measured) | G |
| A root with a SHA-1 self-signature (three Mozilla roots) | refused, `Sha1Signature` | accepted | accepted (measured) | O-16, G |
| A root with a 1,024-bit RSA key, SHA-1 self-signed | refused | refused, `RsaKeyTooSmall` at the anchor | accepted at `-auth_level 0` (measured) | owners' answer 2, O-9 |
| A malformed subjectAltName entry next to the matching name | accepted (entry skipped) | refused, `Malformed` | accepted, mostly (measured) | review P2, question 140 |
| An email address `"john smith"@example.org` next to the matching name | refused, `Malformed` | refused, `Malformed` (by decision; the maintainer rated it a defect) | not measured | question 189 |
| An oversized block with bad base64 padding next to a usable root | loads, block skipped | whole file refused, `BadBase64` | not measured | review P3 (2026-12-07) |
| A CA certificate without keyUsage | refused, `MissingKeyCertSign` | unchanged | refused (measured) | E |
| `critical` or `cA` encoded as an explicit FALSE | refused, `Malformed` | unchanged | accepted (measured) | F |
| Issuer and subject names in different string types | refused, `UnknownIssuer` | unchanged | accepted (measured) | O-4 |
| An intermediate with policy constraints | refused, `PolicyProcessing` | unchanged | accepted (measured) | O-10 |
| A private key in the anchor file | whole file refused, `PrivateKey` | unchanged | not measured | H |
| Host name with a trailing dot (`example.org.`) | refused, `InvalidHostName` | unchanged | not measured | O-13 |

No real server has been tested; part 5 will.

## 9. Tests

`make sloptls-test-run` (part of `make check`) runs `sloptls-test` linked with the
normal C libraries and again (`sloptls-test-ubsan`) with the UBSan-trap sloplibc, its
start object and slopcrypto, which `make ubsan-trap-run` checks like every `-ubsan`
binary; `make sloptls-fuzz-run` runs `sloptls-fuzz`.
Clippy covers the library, its test-hooks variant and the five programs (`make
analyze`; part 4 adds `sloptls-trace` and `sloptls-loopback`), every binary passes the
ELF audit and is compared by `repro-check`. Part 4's tests are in §10.6. Details in
TESTING.md.

- `tests/sloptls/der-cases.rs`, `cert-cases.rs`, `host-cases.rs`, `anchor-cases.rs`:
  hand-made valid, malformed and boundary inputs for every parser and every limit.
- `tests/sloptls/x509-cases.rs`, generated by `gen/gen-x509-cases.py`: 168 chains
  built field by field and signed with the `openssl` command, each verdict checked
  against `openssl verify -x509_strict -purpose sslserver -partial_chain -auth_level 0
  -attime T -verify_hostname/-verify_ip`. OpenSSL agreed on 125; the 43 others are
  named, counted exception classes, each backed by a decision (sha1 1, rsa-size 4,
  rsa-exponent 1, ecdsa-mixed 3, pss-params 2, curve 2, name-constraints 1, policy 2,
  chain-length 3, path-order 3, ca-leaf 1, ku-tls13 1, name-bytes 1, serial 1,
  rsa-even 1, der 1, san-strict 12, bit-string 3). Before fix round 2 it was 128 chains,
  97 agreeing; the owners' answers removed the classes sha1-anchor, extra-certs,
  leaf-eku, time-encoding and anchor-order (those cases now agree with OpenSSL), the
  review's P2 replaced wildcard by san-strict, and P2/P3 added san-strict and
  bit-string. The generator stops on any other disagreement and on an exception class
  that no longer differs. It also writes,
  for each certificate, the key that signed its tbsCertificate (even when the signature
  value or algorithm was damaged afterwards), its issuer's and its own key, validity
  and subjectAltName texts, which the fuzz oracles use.
- `tests/sloptls/rfc-certs.rs`, extracted by `gen/extract-rfc-certs.py`: RFC 5280
  appendix C.1–C.3 (re-encoded from the dumpasn1 listings; C.1's and C.2's RSA/SHA-1
  signatures checked with exact integers) and RFC 8448's three certificates (the
  ECDSA one's self-signature verifies through sloptls).
- `sloptls-fuzz`: x509 mutations with a signature oracle (a signature that verifies
  under a generated key covers a tbsCertificate that key really signed), chain
  mutations whose accepted results must be explained by the generator's metadata and
  the rules of §5 (the anchor point, nothing skipped before it, anything ignored after
  it, an anchor's own signature never judged, the next matching anchor), anchor-file
  mutations (every block an anchor or a skipped block reported at its BEGIN line), host
  names with IP round trips. Each oracle's use is counted and has a minimum; a failure
  prints the certificates, anchors, host, time and mutations (see TESTING.md).

NIST's PKITS path-validation suite would add the established RFC 5280 test set; it is an
external download and was not fetched (AGENTS.md §7).

## 10. The TLS 1.3 client (part 4, D-117)

The client side of TLS 1.3 (RFC 8446) for the owners' feature set: TLS 1.3 only;
TLS_CHACHA20_POLY1305_SHA256 (offered first) and TLS_AES_128_GCM_SHA256; X25519 and
P-256; certificate authentication through §2–§7; SNI for DNS names; ALPN "http/1.1".
It has had no independent security review beyond the project's own agents and is **not
secure or production-ready** (AGENTS.md §8a).

### 10.1 Modules

| File | What |
|---|---|
| `client/mod.rs` | `Client`, `Config`, `Status`, `Negotiated`; construction (random draws, the offer); `Drop` |
| `client/io.rs` | the caller's API (receive, read, write, close, EOF, output), failure handling, sending |
| `client/records.rs` | record intake: framing, record types per state, decryption, alerts, handshake reassembly |
| `client/hello.rs`, `flight.rs`, `post.rs` | ServerHello/HelloRetryRequest; EncryptedExtensions to Finished; NewSessionTicket, KeyUpdate |
| `message.rs` | the ClientHello builder; parsers for every message the server sends |
| `extension.rs` | the extension table of RFC 8446 4.2 and the checks of every received block |
| `record.rs` | record protection: nonce, inner type and padding, sequence numbers, limits |
| `keyschedule.rs` | HKDF-Expand-Label, Derive-Secret, the secrets, traffic keys, Finished |
| `codec.rs` | the presentation language of RFC 8446 §3 (bounded reader, writer) |
| `crypto.rs` | slopcrypto through FFI: SHA-256, HMAC, HKDF, AEADs, X25519, P-256, wipe, random |
| `suite.rs` | the offered cipher suites and groups |
| `alert.rs` | alert descriptions, `Reason` (one alert each), `TlsError` |
| `hooks.rs` | test builds only (`--cfg sloptls_test_hooks`): injected random bytes, RFC 8448 replays, replaced certificate checks |

`crypto.rs` and `verify.rs` hold every `unsafe` block, one SAFETY comment each. The
new FFI declarations are in `sloplibc/rust/ffi.rs`, written from `slopcrypto.h`
(`slop_sha256_ctx` mirrored with its size and offsets asserted).

### 10.2 States

```text
new()                    ClientHello queued                  -> WaitServerHello
WaitServerHello          HelloRetryRequest (at most once):
                         ClientHello 2 queued                -> WaitServerHello
WaitServerHello          ServerHello: ECDHE, handshake keys  -> WaitEncryptedExtensions
WaitEncryptedExtensions  EncryptedExtensions                 -> WaitCertificateOrRequest
WaitCertificateOrRequest CertificateRequest                  -> WaitCertificate
WaitCertificateOrRequest
  or WaitCertificate     Certificate: chain validated (§5)   -> WaitCertificateVerify
WaitCertificateVerify    CertificateVerify: signature checked -> WaitFinished
WaitFinished             Finished verified; [empty Certificate,] Finished queued;
                         application keys                    -> Connected
Connected                application data; NewSessionTicket (checked, dropped);
                         KeyUpdate (followed, answered if requested); close_notify
any state                any other message, any error        -> Failed
before Connected         close(): user_canceled, close_notify -> Failed (Canceled)
```

Every message the current state does not expect is unexpected_message. A failure
queues exactly one alert (plaintext before the handshake keys, protected after) unless
this side had already sent close_notify, drops every key and all buffered input, and
leaves the client refusing everything; application data decrypted before it stays
readable (§10.3).

### 10.3 API for part 5

```rust
let config = Config { server_name: ServerName, anchors: Rc<TrustAnchors>, now: UnixTime };
let mut c = Client::new(config)?;      // random bytes from the kernel; queues the ClientHello
loop {
    send(c.output()); c.consume_output(sent);           // what the server must get
    let n = c.receive(&received)?;                       // may take less: read first
    let m = c.read(&mut buf)?;                           // decrypted application data
    c.write(&request)?;                                  // only when Connected
}
c.receive_eof()                // transport ended (after every received byte was taken)
c.close();                     // connected: close_notify; handshaking: user_canceled +
                               // close_notify, the connection fails with Canceled
c.status()                     // Handshaking | Connected | Failed
c.negotiated()                 // suite, group, signature scheme, hello_retry,
                               // alpn: Alpn::Confirmed(b"http/1.1") (always, T-3)
c.error(), c.alert_sent(), c.delivered(), c.is_read_closed(), c.is_write_closed()
TlsError::{Fatal(Reason), Certificate(Error), PeerAlert(u8), Truncated, Canceled, NotReady, Random}
    .alert() / .message()
```

Changes from the first version (fix round 1): `Client::new` takes no random source (the
`Random` trait, `SystemRandom` and `RandomFailure` are gone from the production
library; tests inject bytes through `hooks::Random`); `TlsError::alert_sent()` is now
`TlsError::alert()` (what the failure calls for) and `Client::alert_sent()` says what
was actually queued; `TlsError::Canceled` and `Client::delivered()` are new; `read`
returns data received before a failure or the end of the transport first, then the
error; `receive` returns `NotReady` after `receive_eof`. T-3 round (owners' answer of
2026-12-07): `Negotiated::alpn` is now `Alpn` (`Confirmed(protocol)` or `NotConfirmed`)
instead of `Option<Vec<u8>>`, and a server without an ALPN reply was accepted
(`NotConfirmed`); `Reason::NoApplicationProtocol` was removed. T-3 answered again
(question 138.a, relayed by the project member who forwards the owners' decisions,
2026-12-11): a server without an ALPN reply is refused again with
`Reason::NoApplicationProtocol` (no_application_protocol); the `Alpn` type stays, and a
handshake completed by `Client::new` always reports `Alpn::Confirmed(b"http/1.1")`
(`NotConfirmed` only in the test build's RFC 8448 replays, which offer no ALPN).

**Reading to the end.** Call `read` until it returns `Ok(0)` with `is_read_closed()`
(the server closed with close_notify: the data is complete) or an error. The three
outcomes part 5 must tell apart (D-117 T-8, answered 2026-12-07: "an error only if the
HTTP response was not complete by its own stated length; a complete response is
accepted" — the TLS library reports, the HTTP layer decides; `Truncated` is unchanged):

| Outcome | `read` after the last data | `error()` | data |
|---|---|---|---|
| closed with close_notify | `Ok(0)`, `is_read_closed()` | `None` | complete |
| transport ended without close_notify | `Err(Truncated)` | `Some(Truncated)` | `delivered()` bytes, all of them readable; possibly truncated |
| fatal error | `Err(e)` | `Some(e)` | what was authenticated before the failure; nothing after it |

The result is the same for any order of `receive` chunks, `read` sizes and position of
`receive_eof` (tested for every interleaving class and in the fuzz). `receive_eof`
processes every complete record still buffered, also behind unread data, so
`[data][close_notify]` in one segment is a clean close even when the transport's end is
reported before the data is read. Unread data is wiped when it is read or the `Client`
is dropped.

The caller owns the socket and both clocks: `now` is wall-clock time for certificate
validity; timeouts are the caller's. `receive` buffers at most one record's worth of
undecrypted input, and records are decrypted only while no decrypted data waits to be
read, so it takes fewer bytes than offered only when unread data blocks the next record
and that buffer is full (read, then pass the rest again). A KeyUpdate the server
requests is answered once, before the next `write`'s data (requests while the client is
silent are answered together, RFC 8446 4.6.3). `write` stops while four records of
output wait to be sent; `output()` never holds more than `MAX_OUTPUT` bytes and its
buffer never more than `MAX_OUTPUT_BUFFER`, however `consume_output` is called. After a
failure `output()` still holds the alert to send.

### 10.4 Limits

Each is tested at its value (accepted) and one past it (refused): `tls-limit-cases.rs`
unless another place is named.

| Limit | Value | When exceeded |
|---|---|---|
| received plaintext record | 2^14 bytes (RFC 8446 5.1) | record_overflow |
| received protected record | 2^14 + 256 bytes (5.2; at the value it reaches decryption) | record_overflow |
| inner plaintext | 2^14 + 1 bytes, padding included (5.4) | record_overflow |
| handshake message | 524,332 bytes: 1 + 3 + 8 × (3 + 65,536 + 2), a Certificate of 8 certificates of 64 KiB (§3) | illegal_parameter |
| certificates in the list | 8 (§3; tested in part 3's `x509-cases.rs`, chain-8/chain-9) | certificate_unknown |
| post-handshake messages in a row without non-empty data | 32 (T-7) | unexpected_message |
| NewSessionTickets per connection | 16 (T-7) | unexpected_message |
| empty application data records per connection | 64 (T-7) | unexpected_message |
| AES-128-GCM records per key, sent and received | 2^24 (5.5; T-6; sending: `sloptls-trace` limits; receiving: `receive_limits`, also after a KeyUpdate) | internal_error |
| sequence number | 2^64 − 2 is the last one used (5.3; sending side in `sloptls-trace` limits) | internal_error |
| P-256 private key draws | 8 out-of-range draws (probability below 2^-256) | `TlsError::Random` |
| `write` | takes data while fewer than `MAX_PENDING_OUTPUT` (4 records) wait | backpressure |
| pending output / output buffer | `MAX_OUTPUT` (6 records) / `MAX_OUTPUT_BUFFER` (399,480 bytes) | never exceeded |
| received input waiting | `MAX_RECORD` (2^14 + 261 bytes) behind unread data | backpressure |
| decrypted data waiting | one record (at the end of the transport: what the waiting input holds) | backpressure |

### 10.5 RFC 8446 conformance

"Test" names checks in `tests/sloptls/tls-cases.rs` (`sloptls-test`), the trace replay
(`sloptls-trace`), the unit checks (`tls-unit-cases.rs`) and the OpenSSL loopback
(`sloptls-loopback`).

| Section | Requirement for a client | Where | Test |
|---|---|---|---|
| 4.1.2 | legacy_version 0x0303; 32-byte random; session id empty (T-1); one null compression | `message::client_hello` | "ClientHello legacy_version", "... compression", trace §3/§5 |
| 4.1.2, 4.2.1 | supported_versions with TLS 1.3 only | same | "ClientHello supported_versions" |
| 4.1.2 | second ClientHello: same except key_share (one share, selected group) and cookie | `on_hello_retry` | "second ClientHello: ..." (4 checks), trace §5 ClientHello 2 |
| 4.1.3 | HelloRetryRequest recognised by its random first | `on_server_hello` | trace §5, HRR cases |
| 4.1.3 | downgrade sentinels when TLS 1.2 or older is selected: illegal_parameter | `on_server_hello` | "TLS 1.2/1.1 downgrade sentinel" (in-process only: the loopback's TLS 1.2-only OpenSSL server refuses the TLS 1.3-only ClientHello with protocol_version before any ServerHello, so it never exercises the sentinels) |
| 4.1.3, D.1 | a server choosing TLS 1.2 or older: protocol_version | same | "TLS 1.2 ServerHello" (2 cases) |
| 4.1.3 | session id echo equal, else illegal_parameter | `check_hello_common` | "session id echo differs" |
| 4.1.3 | cipher suite offered, else illegal_parameter; compression 0 | same | "cipher suite not offered", "compression method 1" |
| 4.1.4 | second HelloRetryRequest: unexpected_message | `on_hello_retry` | "second HelloRetryRequest" |
| 4.1.4 | HelloRetryRequest that changes nothing: illegal_parameter | same | "HelloRetryRequest that changes nothing" |
| 4.1.4 | ServerHello suite equal to the HelloRetryRequest's | `on_server_hello` | "ServerHello suite differs from the HelloRetryRequest" |
| 4.1.4, 4.2.1 | supported_versions present and 0x0304 | `check_hello_common` | "supported_versions TLS 1.2", "... without supported_versions" |
| 4.2.1 | with supported_versions present, ServerHello.legacy_version is ignored (fix round 1: refused before) | `check_hello_common` | "ServerHello legacy_version 0x0300/0x0000/0x0304/0xffff with supported_versions: ignored" |
| D.5 | without supported_versions, legacy_version 0x0300 or lower: protocol_version | `on_server_hello` | "ServerHello legacy_version 0x0300 without supported_versions" |
| 4.2 | extensions not offered: unsupported_extension (cookie allowed in HRR) | `extension::parse` | "pre_shared_key not offered", "unknown extension ...", "max_fragment_length not offered", Certificate "status_request" |
| 4.2 | known extension in the wrong message: illegal_parameter | same | "server_name in ServerHello", "key_share in EncryptedExtensions", HRR server_name |
| 4.2 | no extension twice | same | "duplicate supported_versions", "duplicate ALPN" |
| 4.2.2 | cookie echoed in ClientHello 2 | `on_hello_retry` | "HelloRetryRequest: cookie echoed", "empty cookie" |
| 4.2.3 | signature_algorithms (and _cert, T-4) sent | `Client::new` | "ClientHello signature_algorithms(_cert)" |
| 4.2.7, 4.2.8 | supported_groups and key_share; share groups offered | same | "ClientHello supported_groups", "one X25519 share" |
| 4.2.8 | HRR group offered and not already shared, else illegal_parameter | `on_hello_retry` | "HelloRetryRequest for X25519/secp384r1" |
| 4.2.8 | ServerHello share in a group the client shared (the HRR's) | `on_server_hello` | "key_share for a group without a client share", "... differs from the HelloRetryRequest" |
| 4.2.8.2, 7.4.2 | X25519 all-zero secret and invalid P-256 points refused (illegal_parameter); uncompressed points sent | `on_server_hello` | "X25519 share of order 1", "P-256 share off the curve", "key_share of 31 bytes" |
| 4.3.1 | EncryptedExtensions checked for forbidden extensions | `on_encrypted_extensions` | EE cases |
| 4.3.2 | CertificateRequest context empty; signature_algorithms required; unknown extensions ignored | `on_certificate_request` | three "CertificateRequest ..." cases, loopback `-verify` |
| 4.4.1 | transcript hash, HRR message_hash substitution | `client.rs` | "transcript hash ..." unit checks, trace §3/§5 |
| 4.4.2 | server context empty; certificate extensions only if requested | `on_certificate` | "Certificate with a context", "... status_request not offered" |
| 4.4.2 (client) | requested and no certificate: empty Certificate, then Finished (T-10) | `on_finished` | "CertificateRequest: empty Certificate", loopback `-verify`/`-Verify` |
| 4.4.2.2, 4.4.2.4 | chain validated (§5, §6); empty list decode_error | `on_certificate` | "empty Certificate", "wrong host name", "untrusted CA", "expired", loopback |
| 4.4.3 | 64 spaces, context string, 0, transcript hash; scheme offered; scheme fits the key (RSA only PSS); bad signature decrypt_error | `on_certificate_verify` | "CertificateVerify ..." (5 cases), trace §3 RSA-PSS |
| 4.4.4 | verify_data, compared in constant time; decrypt_error | `on_finished` | "Finished corrupted", "Finished over another transcript", trace §3/§5 |
| 4.4.4 | client Finished | `on_finished` | trace §3/§5 client Finished records, scripted server check |
| 4.5 | EndOfEarlyData from a server: unexpected_message | `handle_message` | "EndOfEarlyData from the server" |
| 4.6.1 | NewSessionTicket checked and ignored (at most 16, T-7) | `on_new_session_ticket` | "NewSessionTicket ignored", trace §3, "ticket 17" |
| 4.6.2 | post-handshake CertificateRequest without post_handshake_auth: unexpected_message | `handle_message` | "CertificateRequest after the handshake" |
| 4.6.3 | KeyUpdate: value 0/1 else illegal_parameter; a request answered once before the next data (several while silent: one answer); old key then new | `on_key_update`, `flush_key_update` (from `write`) | "KeyUpdate ...", "60 KeyUpdate(update_requested) while silent", loopback `K`/`k` with `-msg` |
| 5 | change_cipher_spec 0x01 dropped before the server's Finished; after it, other values, protected ones unexpected_message | `handle_record` | "change_cipher_spec ..." cases, "change_cipher_spec after the handshake", "... right after the server's Finished", fuzz CCS class |
| 5 | unknown record types: unexpected_message | `check_record_type` | "unknown record type 25" |
| 5.1 | handshake messages not interleaved, not spanning key changes | `handle_handshake_data`, `handle_record`, `on_server_hello`, `on_finished`, `on_key_update` | "... not at the end of its record" (3), "alert inside a fragmented ...", "change_cipher_spec inside ...", "application data inside a fragmented NewSessionTicket/KeyUpdate" |
| 5.1 | record length over 2^14: record_overflow; legacy_record_version ignored | `process_records` | "plaintext record of 2^14 + 1 bytes", "HelloRetryRequest of 2^14 bytes", "ServerHello in a record with version 0x0301", fuzz version class |
| 5.1 | zero-length application data allowed (at most 64, T-7); it does not end a run of post-handshake messages | `handle_record` | "empty record 65", "the 33rd KeyUpdate after empty records" |
| 5.1, 5.4 | zero-length handshake fragments refused | `handle_handshake_data` | "empty handshake record", "empty protected handshake record" |
| 5.1 | ClientHello 1 record version 0x0301, ClientHello 2 0x0303 | `send_client_hello` | trace §3/§5 records, "second ClientHello record version" |
| 5.2 | protected records after the handshake keys only; AEAD with the received header as AAD; bad_record_mac; 2^14 + 256 | `record.rs` | "record MAC wrong", "ciphertext of 2^14 + 256/257 bytes", "plaintext handshake after ServerHello", "protected record with legacy_record_version 0x0301", "record header changed after sealing", unit "record: ..." |
| 5.3 | nonce = IV xor sequence number; sequence per key from 0; never wraps | `Protection::nonce` | unit "sequence 0, 1, 2", trace limits |
| 5.4 | padding removed; all-zero plaintext unexpected_message; inner plaintext 2^14 + 1 | `Protection::open` | unit "padding removed", "all-zero inner plaintext", "inner plaintext 2^14 + 2" |
| 5.5 | AES-GCM usage limit (T-6), sending and receiving | `Client::write`, `Protection::open` | trace "data refused at the limit", "AES-128-GCM: received record 2^24 + 1 (sequence 2^24)", "... new key, sequence 2^24" |
| 6 | alerts: one per record; every alert but close_notify fatal at any level; no reply to a fatal alert | `handle_alert` | "alert of 3 bytes", "user_canceled (warning) is fatal", "... alert from the server" |
| 6.1 | close_notify sent on close; data after the server's close_notify ignored; close during the handshake: user_canceled then close_notify, nothing more | `close`, `handle_alert`, `abort` | "close_notify", "bytes after close_notify ignored", trace alert records, "close() after ServerHello/…" (7 states) |
| 6.2 | the RFC's alert for each failure; nothing more after a fatal alert | `abort` | every failure case checks the alert on the wire and `alert_sent`; "bad record after close()" (none sent) |
| 7.1–7.3 | key schedule and traffic keys | `keyschedule.rs` | unit RFC 8448 §3/§5 values, trace |
| 7.2 | traffic secret update | `next_traffic_secret` | "data under the server's updated key", loopback `K` |
| 9.2 | mandatory extensions sent; SNI for DNS names only (RFC 6066 3) | `Client::new` | "ClientHello server_name", "ClientHello for an IP address has no server_name" |
| RFC 7301 | no ALPN reply: no_application_protocol (3.2; T-3, owners' answer 138.a of 2026-12-11); a reply names exactly one offered protocol: not offered illegal_parameter, several or malformed decode_error | `on_encrypted_extensions` | "no ALPN reply" (4 cases: status, alert, alert on the wire, message, nothing negotiated, write refused), "ALPN protocol not offered", "ALPN naming http/1.0", "ALPN with two protocols", "... http/1.1 twice", "... an empty name/list", "... no list", "... list/name length too long", "... a trailing byte", "duplicate ALPN", loopback "ALPN not agreed (server without ALPN)" |
| RFC 6066 3 | server_name reply empty; not for an IP host | same | "server_name with data", "server_name acknowledged for an IP host" |

Not implemented (owners' decisions or by design): PSK, resumption and 0-RTT (4.2.9–
4.2.11, 4.5, 8); client certificates and post-handshake authentication (4.4.2.3,
4.6.2); OCSP and SCT (4.4.2.1); exporters (7.5); FFDHE groups; TLS 1.2 and older;
initiating a KeyUpdate (T-6); middlebox compatibility mode (T-1); record padding and
record_size_limit (T-5).

### 10.6 Tests

- `sloptls-test` (with its UBSan twin, production library): the codec; the key schedule
  and record layer against every derived value of RFC 8448 §3 and §5 (X25519 and P-256
  shared secrets, early, derived, handshake, master and four traffic secrets,
  transcript hashes, finished keys and verify_data, all traffic keys and IVs, every
  protected record of the traces opened or reproduced byte for byte, sequence numbers
  0–2 under one key).
- `sloptls-trace` (with its UBSan twin, test-hooks library): the client replays RFC
  8448 §3 and §5 byte for byte (`gen/extract-rfc8448.py` transcribes the RFC text
  mechanically; each value is tagged with its section and step). Checked: every record
  the client sends (ClientHello 1 and 2, Finished, application data, close_notify), and
  the logged shared secret, transcript hashes after ServerHello and after the server's
  Finished, the handshake and master secrets, the four traffic secrets, both
  verify_data values; the decrypted server application data; the negotiated parameters.
  Not checkable with this client's own ClientHello (it offers fewer suites, groups and
  extensions, so the transcript differs): the RFC's values for a handshake started by
  `Client::new`; that is why the replay sends the trace's ClientHello. Also the
  sequence and AES-GCM limits, and every test against the scripted server of
  `tls-server.rs` (its own constants, key schedule and record protection in
  `sloptls/testing/tls-proto.rs`; Ed25519 chain of `tls-certs.rs` there, made by `gen/gen-tls-certs.py`;
  clients with fixed random bytes): `tls-cases.rs` (every suite × group, HRR with
  cookie, CertificateRequest, IP hosts, re-fragmentation, KeyUpdate both ways, large
  and 1-byte writes and reads, backpressure, close_notify, legacy_version, every failure
  path of §10.5 with its alert checked on the wire), `tls-io-cases.rs` (buffer bounds
  under the review's consume pattern and others, KeyUpdate requests while silent, the
  order-independence of every interleaving class for six stream endings, close in
  every handshake state, `alert_sent`) and `tls-limit-cases.rs` (§10.4). §4
  (resumption, 0-RTT) is out of scope by the owners' decision; §6 and §7 (client
  authentication, compatibility mode) are outside the feature set.
- `sloptls-hooks-probe`: every test-only public item fails to compile against the
  production library and compiles against the hooks library (D-117).
- `sloptls-fuzz` tls families (`tls-fuzz.rs`): 12 server setups (both suites; X25519,
  P-256 with HelloRetryRequest, with cookie; with and without CertificateRequest; the
  server signs with Ed25519 only, slopcrypto has no RSA or ECDSA signing, so other key
  types are covered by the loopback); message mutations (closed with the reference
  result iff the stream is byte-identical, else failed with nothing delivered); record
  mutations classified by RFC 8446's rules before they are applied (harmless: plaintext
  legacy_record_version, change_cipher_spec where §5 allows it, anything after
  close_notify; harmless ones must give the reference result exactly, every other one
  must fail having delivered exactly the data before the first affected record, with
  its alert); re-fragmentation with padding; every input delivered in a random call
  order; post-handshake semantic and byte-level mutations with exact expected results.
  Counts per setup and per oracle are printed and minimums enforced.
- `sloptls-loopback` with `scripts/tests/sloptls-loopback-test.py`: the client against
  `openssl s_server` (see TESTING.md).

### 10.7 Open questions (D-117)

Each implemented as (a) unless answered; alternatives in D-117. Cost of (a), from the
review of 2026-12-07. All were answered on 2026-12-07, relayed by the project member
who forwards the owners' decisions (T-1, T-2, T-4 to T-7 and T-9 to T-11 as questions
109–112, keeping (a)). On 2026-12-11 (relayed by the project member who forwards the
owners' decisions) T-3 was answered again (question 138: (a), refused) and T-8
(question 139: (b)), T-7's change_cipher_spec count (question 143: (a), no count limit)
and the receive-side AES-GCM limit (question 142: (a)) were confirmed as built:

| Question | (a), implemented | Cost |
|---|---|---|
| T-1 middlebox compatibility mode | **answered**: off (kept) | rare failures behind old middleboxes |
| T-2 key shares in the first ClientHello | **answered**: X25519 only (kept) | one extra round trip with servers that only offer P-256 |
| T-3 ALPN not confirmed | **answered 2026-12-11**: refused, no_application_protocol (the 2026-12-07 answer "accepted" is replaced) | refuses RFC 7301-compliant servers that ignore ALPN |
| T-4 signature schemes advertised | **answered**: both D-117 lists sent (kept) | none known |
| T-5 record_size_limit and padding | **answered**: neither, no padding (kept) | record sizes visible to traffic analysis |
| T-6 KeyUpdate initiation, AEAD limits | **answered**: never initiated; the connection ends at the limit (kept), on receiving too (confirmed 2026-12-11) | none in practice (2^24 records ≈ 256 GiB per AES key) |
| T-7 limits on server messages | **answered**: §10.4 (kept); no count limit on dropped change_cipher_spec records, confirmed 2026-12-11 | none known |
| T-8 end of the transport without close_notify | **answered** (confirmed 2026-12-11): the client reports `Truncated` (data and `delivered()` kept, §10.3); the HTTP layer accepts a response complete by its stated length | — |
| T-9 half-close | **answered**: writes refused after the server's close_notify (kept) | none for HTTP/1.1 |
| T-10 CertificateRequest | **answered**: empty Certificate (kept) | strictly better than aborting |
| T-11 alert edge cases | **answered**: D-117 (a), user_canceled fatal (kept) | diagnostics only |

### 10.8 For part 5

Part 5 connects `spam`'s non-blocking HTTP client (PR #111, `spam/src/http.rs`,
`download.rs`) to this API: after the TCP connect, a TLS phase drives the `Client` from
the same `poll` loop (POLLOUT while `output()` is non-empty, POLLIN otherwise), passes
`recv` bytes to `receive`, and sends the HTTP request with `write` once `status()` is
`Connected`; the response is read through `read`. `now` comes from
`clock_gettime(CLOCK_REALTIME)`; `Rc<TrustAnchors>` from the `--ca FILE` of `spam repo
add` (if the owners confirm that form). The host name from the URL goes through
`ServerName::parse`. `read` until `Ok(0)` with `is_read_closed()` or an error. Under
T-8 (answered): after `Err(Truncated)` the response is accepted if the bytes read
(`delivered()`) complete it by its stated length, else the transfer fails; any other
error fails it. Under T-3 (answered again 2026-12-11): a server that does not confirm
ALPN fails the handshake with `Reason::NoApplicationProtocol`, like any other handshake
refusal. Acceptance (ROADMAP criterion 11): a QEMU system test against an HTTPS
server on the test host with a test CA, which must also reject a wrong host name, an
expired or untrusted certificate and a downgrade.

### 10.9 Plaintext and secrets in memory

The audit after the maintainer's P2 of 2026-12-07: every buffer that holds decrypted
data or secrets, and how it is kept from leaving copies (D-117).

| Buffer | Holds | Growth | Wiped |
|---|---|---|---|
| `Secret<N>` (`crypto.rs`): ECDH private keys, shared secret, early/handshake/master/traffic secrets, finished keys, traffic keys and IVs | secrets | fixed-size arrays, never grow | `slop_wipe` on drop |
| `Client::keys` (`Vec<(NamedGroup, Secret<32>)>`) | the two private keys | built at its final size, never grows | each `Secret` on drop; the vector is cleared after ServerHello and on failure |
| `Protection::seal`'s span of the output buffer | the record's plaintext between the copy and the in-place encryption | the whole record is reserved before the plaintext is copied: no growth while it is there (fix of P2) | encrypted in place; on failure wiped before the truncation (fix of P2) |
| `Client::record` (record scratch) | one received record, decrypted in place | grows only while ciphertext is copied in (the previous content was wiped) | after every record; whole allocation on drop |
| `Client::plaintext` | decrypted application data not yet read | `append_wiping`: a growth moves to a new allocation and wipes the old one | when fully read; whole allocation on drop (kept readable after a failure until then) |
| `Client::handshake_buf` | a handshake message split across records (decrypted after ServerHello) | `append_wiping` (fix round 2 of P2) | each reassembled message once handled; whole allocation on failure and on drop |
| the client's Finished message | verify_data before sealing | built at its final size (`message::handshake`) | after sealing (fix round 2 of P2) |
| `Client::incoming`, `Client::output` | ciphertext; plaintext ClientHello and alerts (public) | free | not needed |
| SHA-256 transcript state (`Sha256`) | hash state of the handshake messages | fixed size | not wiped (no secret: the messages are the server's and the client's own, protected only from outsiders on the wire) |
| `[u8; 32]` verify_data values, nonces, tags on the stack | MAC values sent or compared | stack | not wiped (as stated in D-117: copies in registers and stack slots are out of reach) |

What the tests show (`tls-io-cases.rs`, `record_storage`): for every starting capacity
around the record size, `seal` has room for the whole record when it copies the
plaintext (a test-build observation, independent of the allocator), and after a forced
failure the span is zero. What they cannot show: what the allocator does with memory
freed before plaintext was copied, and compiler-made copies.

### 10.10 The first caller: SPAM's download library (part 5, D-119)

`spam/src/transport.rs` drives the `Client` under SPAM's `poll` loop (docs/spam/README.md,
"HTTPS in the download library"). How it uses the API, for the next caller:

- `Client::new(Config { server_name: ServerName::parse(url_host)?, anchors, now })`
  right after the TCP connect, with `now` from `CLOCK_REALTIME` at that moment and one
  `Rc<TrustAnchors>` shared by every connection.
- Handshake step: send `output()` until the socket would block (`consume_output` with
  what was sent), one `recv`, `receive`, send again; `status()` says Connected,
  Handshaking or Failed (`error()`). The request is written only when Connected.
- `receive` may take fewer bytes than offered (decrypted data waits): the caller keeps
  the rest and passes it again after `read`; it does not `recv` again while such bytes
  wait, so its own buffer stays at one `recv`.
- `receive` returning `Err` does not end reading: data authenticated before the failure
  is still returned by `read`, then the error. The transport ignores the `Err` of
  `receive` and lets `read` report it in order.
- At the end of the socket: `receive_eof()` once, then `read` until `Ok(0)` with
  `is_read_closed()` (close_notify), `Err(Truncated)` (no close_notify) or another error.
  The HTTP layer judges `Truncated` against the response's own framing (owners' answer
  1 of 2026-12-07, D-119).
- Dropping the stream: `close()` unless already Failed or write-closed, one
  non-blocking send of `output()`, then the `Client` is dropped (it wipes itself).

Found while integrating, reported and not changed (the TLS client is another agent's):
nothing wrong was found. Points a next caller should know: (1) a `Random` failure
cannot be provoked through the production API (`Client::new` always uses the kernel),
so callers can only test their mapping of `TlsError::Random`, not the path; (2)
`TlsError::Truncated` means the same during the handshake and after it, so a caller
that words its messages differently (SPAM: "closed the connection during the TLS
handshake" versus "possible truncation") has to track the phase itself; (3)
`close()` before the handshake is complete fails the connection with `Canceled`, so
`error()` after an orderly drop is not a server failure; (4, fix round 2 of D-119)
after the client records a failure, sending its alert may fail (a server that resets
at once): a caller must take `error()` before reporting a socket error, or a
certificate refusal reads as a network failure; (5) the client drops
change_cipher_spec records before the server's Finished without a count, so a server
can keep a handshake's socket readable indefinitely: the caller's connect limit has
to hold on its ready path too (SPAM's does since fix round 2); a count limit would be
the TLS client's decision (not changed here, reported); (6) the anchor file now gives
`LoadedAnchors`: SPAM's test program prints every skipped certificate as
`FILE:LINE: certificate skipped: REASON`.

### 10.11 The second caller: the `spam` repository commands (part 6, D-120)

`spam repo add NAME https://… --ca FILE` reads the CA file once, calls
`TrustAnchors::from_pem(&bytes)?.into_parts()`, shows each skipped certificate as
`FILE:LINE: certificate skipped: REASON`, stores the file's bytes in the scope's state
(`repositories/c-<32 hex>.pem`, bound to the list entry by its SHA-256) and passes one
`Rc<TrustAnchors>` per repository to the download library; later commands parse the
stored copy once per repository and command. Certificate errors become the stored
codes `net-tls-unknown-ca`, `-host-name`, `-expired`, `-not-yet-valid`,
`-ca-expired`/`-ca-not-yet-valid` (an `Error` whose `position` is `Anchor`: a
certificate of the CA file itself), `-certificate`, `-version`, `-truncated`,
`-downgrade` and `-other` (docs/spam/README.md "HTTPS repositories").

Notes from this caller, for the API: (1) `from_pem` cannot be told which certificates
are CAs and which are pinned leaves, and a file of only skipped certificates is an
error only as a whole (`NoUsableCertificate`), which suits `repo add`; (2) an
`Error`'s `position` was needed to word an expired CA of the user's file differently
from an expired server certificate (`http::tls_text` now does); (3) there is no
summary of a `TrustAnchors` (subjects, expiry) for `repo list`, which shows only the
copy's SHA-256 (D-120 open question G); (4) a large file costs one parse per
repository and command that connects (TESTING.md has the measurement).

