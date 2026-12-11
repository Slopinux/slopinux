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
| 3 (D-115, this document) | sloptls: DER, X.509 parsing, chain validation, host names, trust anchors | this branch |
| 4 | sloptls: TLS 1.3 record layer and handshake (RFC 8448 traces) | planned |
| 5 | `https://` repositories in `spam` with `--ca FILE` | planned |

Decisions: D-094 (scope), D-110 (key and signature policy), D-115 (this part, including
the owners' answers of 2026-12-07: the eight answers given with the task, and their
answers to every open question, O-1 to O-17 and the review's A to H, given later the
same day and implemented in fix round 2).

## 1. Modules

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

TLS 1.3 records and handshake (part 4); revocation (CRL, OCSP; owners' decision);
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
Clippy covers the library and the three programs (`make analyze`), every binary passes
the ELF audit and is compared by `repro-check`. Details in TESTING.md.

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
