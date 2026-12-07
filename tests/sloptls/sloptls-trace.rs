//! Stage 8 #13 part 4 (D-117): the sloptls TLS 1.3 client replays the official example
//! handshakes of RFC 8448 section 3 (simple 1-RTT) and section 5 (HelloRetryRequest)
//! byte for byte.
//!
//! RFC 8448's clients offer more than this client does (more suites, groups and
//! extensions), and every secret depends on the exact ClientHello bytes through the
//! transcript hash. So the client is started in replay mode (the test-hooks build of
//! sloptls, `build/lib/hooks/libsloptls.rlib`): it sends the trace's ClientHello bytes
//! with the trace's private keys, takes what was offered from those bytes, and runs its
//! normal state machine on the trace's server records. Checked against the published
//! values: every record the client sends (ClientHello 1 and 2, Finished, application
//! data, close_notify) byte for byte, the shared secret, the transcript hashes after
//! ServerHello and after the server's Finished, the handshake, master and four traffic
//! secrets, the server and client verify_data, the decrypted application data, and the
//! negotiated parameters. The server's certificate has a 1,024-bit RSA key, which the
//! production policy refuses (D-110 answer 1): the chain is parsed and its
//! self-signature and the CertificateVerify are verified through slopcrypto's test-only
//! entry `rsa_verify_test_entry` (rsa-test-entry.o, linked into this program only).
//!
//! Also here, because they need the test hooks: the sequence-number and AES-GCM usage
//! limits, and every test of the client against the scripted server (`tls-server.rs`,
//! which creates clients with fixed random bytes): the handshake and its failure paths
//! (`tls-cases.rs`), the caller-facing behaviour (`tls-io-cases.rs`) and every limit at
//! its boundary (`tls-limit-cases.rs`). Prints `sloptls-trace: PASS (N checks)` or FAIL
//! lines; exit 0 or 1.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::vec::Vec;

use sloplibc::ffi::c_int;
use sloplibc::outln;
use sloptls::alert::{AlertDescription, Reason, TlsError};
use sloptls::algorithm::PublicKey;
use sloptls::hooks::{Replay, TestVerify};
use sloptls::record::{content, AES_GCM_RECORD_LIMIT};
use sloptls::suite::{CipherSuite, NamedGroup};
use sloptls::{Certificate, Client, Error, ErrorKind, Position, ServerName, SignatureScheme, Status, UnixTime};

sloplibc::entry!(sloptls_trace);

#[path = "support.rs"]
mod support;
#[path = "rfc8448.rs"]
mod rfc8448;
#[path = "tls-server.rs"]
mod tls_server;
#[path = "tls-cases.rs"]
mod tls_cases;
#[path = "tls-io-cases.rs"]
mod tls_io_cases;
#[path = "tls-limit-cases.rs"]
mod tls_limit_cases;

use support::Tally;
use rfc8448::trace::{SECTION_3, SECTION_5};
use rfc8448::tv;

extern "C" {
    /// slopcrypto/src/rsa.h, compiled with -DSLOPCRYPTO_RSA_TEST_ENTRY (D-110):
    /// `enum rsa_result rsa_verify_test_entry(enum rsa_padding, ...)`; 0 is RSA_VALID.
    fn rsa_verify_test_entry(
        padding: c_int,
        modulus: *const u8,
        modulus_length: usize,
        exponent: *const u8,
        exponent_length: usize,
        hash: c_int,
        message: *const u8,
        length: usize,
        signature: *const u8,
        signature_length: usize,
    ) -> c_int;
}

const RSA_PKCS1_V15: c_int = 1;
const RSA_PSS: c_int = 2;
const SLOP_HASH_SHA256: c_int = 1;

fn rsa_test(padding: c_int, key: &[u8], message: &[u8], signature: &[u8]) -> bool {
    let Ok(cert) = Certificate::parse(key) else { return false };
    let Ok(PublicKey::Rsa { modulus, exponent }) = cert.public_key() else { return false };
    // SAFETY: every pointer comes from a live slice passed with its length; the test
    // entry only reads them during the call.
    let r = unsafe {
        rsa_verify_test_entry(
            padding,
            modulus.as_ptr(),
            modulus.len(),
            exponent.as_ptr(),
            exponent.len(),
            SLOP_HASH_SHA256,
            message.as_ptr(),
            message.len(),
            signature.as_ptr(),
            signature.len(),
        )
    };
    r == 0
}

/// RFC 8448's chain: one self-signed certificate (sha256WithRSAEncryption) whose
/// signature verifies with its own 1,024-bit key through the test entry.
fn trace_chain(certs: &[&[u8]]) -> Result<(), Error> {
    let bad = |kind| Error::new(kind, Position::Received(0));
    if certs.is_empty() {
        return Err(bad(ErrorKind::EmptyChain));
    }
    if certs.len() != 1 {
        return Err(bad(ErrorKind::ChainTooLong));
    }
    let cert = Certificate::parse(certs[0]).map_err(bad)?;
    if !rsa_test(RSA_PKCS1_V15, certs[0], cert.tbs(), cert.signature()) {
        return Err(bad(ErrorKind::BadSignature));
    }
    Ok(())
}

/// CertificateVerify with rsa_pss_rsae_sha256 under the trace's key.
fn trace_signature(leaf: &[u8], scheme: u16, signed: &[u8], signature: &[u8]) -> Result<(), ErrorKind> {
    if scheme != 0x0804 {
        return Err(ErrorKind::SchemeNotAllowed);
    }
    if rsa_test(RSA_PSS, leaf, signed, signature) {
        Ok(())
    } else {
        Err(ErrorKind::BadHandshakeSignature)
    }
}

fn verify() -> TestVerify {
    TestVerify { chain: trace_chain, signature: trace_signature }
}

fn logged<'a>(client: &'a Client, label: &str) -> Option<&'a [u8]> {
    client.log().iter().find(|e| e.0 == label).map(|e| e.1.as_slice())
}

fn take(client: &mut Client) -> Vec<u8> {
    let out = client.output().to_vec();
    client.consume_output(out.len());
    out
}

fn key(section: &[rfc8448::trace::Value], step: &str) -> [u8; 32] {
    let mut k = [0u8; 32];
    let v = tv(section, step, "private key");
    if v.len() == 32 {
        k.copy_from_slice(&v);
    }
    k
}

fn section3(t: &mut Tally) {
    let s = SECTION_3;
    let replay = Replay {
        hellos: alloc::vec![tv(s, "{client} construct a ClientHello handshake message", "ClientHello")],
        keys: alloc::vec![(NamedGroup::X25519, key(s, "{client} create an ephemeral x25519 key pair"))],
        verify: verify(),
        server_name: ServerName::parse(b"server").unwrap_or_else(|_| panic!("name")),
        now: UnixTime(0),
    };
    let Ok(mut client) = Client::replay(replay) else { return t.check(false, "RFC 8448 3: replay starts") };
    t.eq(take(&mut client), tv(s, "{client} send handshake record", "complete record"), "RFC 8448 3: ClientHello record");
    let sh = tv(s, "{server} send handshake record", "complete record");
    t.eq(client.receive(&sh), Ok(sh.len()), "RFC 8448 3: ServerHello accepted");
    let flight = tv(s, "{server} send handshake record (#2)", "complete record");
    t.eq(client.receive(&flight), Ok(flight.len()), "RFC 8448 3: server flight accepted");
    t.eq(client.status(), Status::Connected, "RFC 8448 3: connected");
    t.eq(take(&mut client), tv(s, "{client} send handshake record (#2)", "complete record"), "RFC 8448 3: client Finished record");

    for (label, step, field) in [
        ("shared secret", "{server} extract secret \"handshake\"", "IKM"),
        ("transcript ClientHello..ServerHello", "{server} derive secret \"tls13 c hs traffic\"", "hash"),
        ("handshake secret", "{server} extract secret \"handshake\"", "secret"),
        ("client handshake traffic secret", "{server} derive secret \"tls13 c hs traffic\"", "expanded"),
        ("server handshake traffic secret", "{server} derive secret \"tls13 s hs traffic\"", "expanded"),
        ("server finished", "{server} calculate finished \"tls13 finished\"", "finished"),
        ("transcript ClientHello..server Finished", "{server} derive secret \"tls13 c ap traffic\"", "hash"),
        ("master secret", "{server} extract secret \"master\"", "secret"),
        ("client application traffic secret", "{server} derive secret \"tls13 c ap traffic\"", "expanded"),
        ("server application traffic secret", "{server} derive secret \"tls13 s ap traffic\"", "expanded"),
        ("client finished", "{client} calculate finished \"tls13 finished\"", "finished"),
    ] {
        t.eq(logged(&client, label).map(|v| v.to_vec()), Some(tv(s, step, field)), &alloc::format!("RFC 8448 3: {}", label));
    }
    let n = client.negotiated();
    t.check(
        n.as_ref().is_some_and(|n| {
            n.suite == CipherSuite::Aes128GcmSha256
                && n.group == NamedGroup::X25519
                && n.signature_scheme == Some(SignatureScheme::RsaPssRsaeSha256)
                && n.alpn == sloptls::Alpn::NotConfirmed
                && !n.hello_retry
        }),
        "RFC 8448 3: negotiated TLS_AES_128_GCM_SHA256, x25519, rsa_pss_rsae_sha256",
    );

    // Post-handshake: the NewSessionTicket is consumed, then application data both
    // ways and close_notify both ways.
    let nst = tv(s, "{server} send handshake record (#3)", "complete record");
    t.eq(client.receive(&nst), Ok(nst.len()), "RFC 8448 3: NewSessionTicket consumed");
    let data = tv(s, "{server} send application_data record", "complete record");
    t.eq(client.receive(&data), Ok(data.len()), "RFC 8448 3: server application data accepted");
    let mut buf = [0u8; 100];
    t.eq(client.read(&mut buf).map(|n| buf[..n].to_vec()), Ok(tv(s, "{server} send application_data record", "payload")), "RFC 8448 3: server application data");
    let payload = tv(s, "{client} send application_data record", "payload");
    t.eq(client.write(&payload), Ok(payload.len()), "RFC 8448 3: client write");
    t.eq(take(&mut client), tv(s, "{client} send application_data record", "complete record"), "RFC 8448 3: client application data record");
    let alert = tv(s, "{server} send alert record", "complete record");
    t.eq(client.receive(&alert), Ok(alert.len()), "RFC 8448 3: server close_notify");
    t.check(client.is_read_closed(), "RFC 8448 3: read side closed");
    client.close();
    t.eq(take(&mut client), tv(s, "{client} send alert record", "complete record"), "RFC 8448 3: client close_notify record");
    t.eq(client.receive_eof(), Ok(()), "RFC 8448 3: clean end");

    // The same trace with one bit of the encrypted server flight flipped: the record
    // does not authenticate (bad_record_mac).
    let Ok(mut client) = Client::replay(Replay {
        hellos: alloc::vec![tv(s, "{client} construct a ClientHello handshake message", "ClientHello")],
        keys: alloc::vec![(NamedGroup::X25519, key(s, "{client} create an ephemeral x25519 key pair"))],
        verify: verify(),
        server_name: ServerName::parse(b"server").unwrap_or_else(|_| panic!("name")),
        now: UnixTime(0),
    }) else {
        return;
    };
    client.receive(&sh).ok();
    let mut bad = flight.clone();
    let n = bad.len();
    bad[n - 20] ^= 1;
    t.eq(client.receive(&bad), Err(TlsError::Fatal(Reason::BadRecordMac)), "RFC 8448 3: flipped bit in the encrypted flight");
}

fn section5(t: &mut Tally) {
    let s = SECTION_5;
    let replay = Replay {
        hellos: alloc::vec![
            tv(s, "{client} construct a ClientHello handshake message", "ClientHello"),
            tv(s, "{client} construct a ClientHello handshake message (#2)", "ClientHello"),
        ],
        keys: alloc::vec![
            (NamedGroup::X25519, key(s, "{client} create an ephemeral x25519 key pair")),
            (NamedGroup::Secp256r1, key(s, "{client} create an ephemeral P-256 key pair")),
        ],
        verify: verify(),
        server_name: ServerName::parse(b"server").unwrap_or_else(|_| panic!("name")),
        now: UnixTime(0),
    };
    let Ok(mut client) = Client::replay(replay) else { return t.check(false, "RFC 8448 5: replay starts") };
    t.eq(take(&mut client), tv(s, "{client} send handshake record", "complete record"), "RFC 8448 5: ClientHello 1 record");
    let hrr = tv(s, "{server} send handshake record", "complete record");
    t.eq(client.receive(&hrr), Ok(hrr.len()), "RFC 8448 5: HelloRetryRequest accepted");
    t.eq(take(&mut client), tv(s, "{client} send handshake record (#2)", "complete record"), "RFC 8448 5: ClientHello 2 record (version 0x0303)");
    let sh = tv(s, "{server} send handshake record (#2)", "complete record");
    t.eq(client.receive(&sh), Ok(sh.len()), "RFC 8448 5: ServerHello accepted");
    let flight = tv(s, "{server} send handshake record (#3)", "complete record");
    t.eq(client.receive(&flight), Ok(flight.len()), "RFC 8448 5: server flight accepted");
    t.eq(client.status(), Status::Connected, "RFC 8448 5: connected");
    t.eq(take(&mut client), tv(s, "{client} send handshake record (#3)", "complete record"), "RFC 8448 5: client Finished record");
    for (label, step, field) in [
        ("shared secret", "{server} extract secret \"handshake\"", "IKM"),
        ("transcript ClientHello..ServerHello", "{server} derive secret \"tls13 c hs traffic\"", "hash"),
        ("handshake secret", "{server} extract secret \"handshake\"", "secret"),
        ("client handshake traffic secret", "{server} derive secret \"tls13 c hs traffic\"", "expanded"),
        ("server handshake traffic secret", "{server} derive secret \"tls13 s hs traffic\"", "expanded"),
        ("server finished", "{server} calculate finished \"tls13 finished\"", "finished"),
        ("transcript ClientHello..server Finished", "{server} derive secret \"tls13 c ap traffic\"", "hash"),
        ("master secret", "{server} extract secret \"master\"", "secret"),
        ("client application traffic secret", "{server} derive secret \"tls13 c ap traffic\"", "expanded"),
        ("server application traffic secret", "{server} derive secret \"tls13 s ap traffic\"", "expanded"),
        ("client finished", "{client} calculate finished \"tls13 finished\"", "finished"),
    ] {
        t.eq(logged(&client, label).map(|v| v.to_vec()), Some(tv(s, step, field)), &alloc::format!("RFC 8448 5: {}", label));
    }
    t.check(client.negotiated().is_some_and(|n| n.group == NamedGroup::Secp256r1 && n.hello_retry), "RFC 8448 5: negotiated secp256r1 after a HelloRetryRequest");
    let alert = tv(s, "{server} send alert record", "complete record");
    t.eq(client.receive(&alert), Ok(alert.len()), "RFC 8448 5: server close_notify");
    client.close();
    t.eq(take(&mut client), tv(s, "{client} send alert record", "complete record"), "RFC 8448 5: client close_notify record");
}

/// RFC 8446 5.3 and 5.5: the client stops sending data before a sequence number would
/// wrap or the AES-GCM limit is passed, and still sends its internal_error alert.
fn limits(t: &mut Tally) {
    for (suite, limit) in [(CipherSuite::Aes128GcmSha256, AES_GCM_RECORD_LIMIT), (CipherSuite::ChaCha20Poly1305Sha256, u64::MAX - 1)] {
        let what = suite.name();
        let opts = tls_server::Options { suite, ..tls_server::Options::default() };
        let Some((mut client, mut server)) = tls_server::connect(opts, 11) else { return t.check(false, "limits: connect") };
        if let Some(w) = client.write_protection() {
            w.set_sequence(limit - 1);
        }
        t.eq(client.write(b"last"), Ok(4), &alloc::format!("{}: the last data record", what));
        t.eq(client.write(b"more"), Err(TlsError::Fatal(Reason::KeyExhausted)), &alloc::format!("{}: data refused at the limit", what));
        if let Some(r) = server.read.as_mut() {
            r.seq = limit - 1;
        }
        let opened = server.open_client(client.output());
        t.eq(
            opened,
            Some(alloc::vec![(content::APPLICATION_DATA, b"last".to_vec()), (content::ALERT, alloc::vec![2, AlertDescription::InternalError.code()])]),
            &alloc::format!("{}: internal_error alert after the last record", what),
        );
        // The receiving side: a record at sequence 2^64 - 1 cannot be opened.
        let Some((mut client, mut server)) = tls_server::connect(tls_server::Options { suite, ..tls_server::Options::default() }, 12) else { return };
        if let Some(r) = client.read_protection() {
            r.set_sequence(u64::MAX);
        }
        let rec = server.seal(content::APPLICATION_DATA, b"x");
        t.eq(client.receive(&rec), Err(TlsError::Fatal(Reason::KeyExhausted)), &alloc::format!("{}: read sequence exhausted", what));
    }
    // Secrets are dropped on failure: the client keeps no protection.
    let Some((mut client, mut server)) = tls_server::connect(tls_server::Options::default(), 13) else { return };
    let rec = server.seal(content::ALERT, &[2, 10]);
    client.receive(&rec).ok();
    t.check(client.write_protection().is_none() && client.read_protection().is_none(), "keys dropped after a failure");
}

fn sloptls_trace(_args: sloplibc::args::Args) -> i32 {
    let mut t = Tally::new();
    section3(&mut t);
    section5(&mut t);
    limits(&mut t);
    tls_cases::run(&mut t);
    tls_io_cases::run(&mut t);
    tls_limit_cases::run(&mut t);
    if t.failures == 0 {
        outln!("sloptls-trace: PASS ({} checks)", t.checks).ok();
        0
    } else {
        outln!("sloptls-trace: FAIL ({} of {} checks)", t.failures, t.checks).ok();
        1
    }
}
