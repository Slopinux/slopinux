//! Stage 8 #13 part 4 (D-117): the TLS codec, the key schedule and the record layer of
//! sloptls, checked against the published values of RFC 8448 sections 3 and 5 (the
//! official TLS 1.3 example handshakes; `rfc8448-trace.rs` is extracted mechanically
//! from the RFC text). These checks use only the production library; the full
//! client replay of the traces is in `sloptls-trace.rs`.

use alloc::vec::Vec;

use sloptls::codec::{Reader, Writer};
use sloptls::crypto::{self, Aead, Secret};
use sloptls::keyschedule;
use sloptls::record::{content, Protection, RecordError, MAX_CIPHERTEXT};

use crate::support::{unhex, Tally};

#[path = "rfc8448-trace.rs"]
pub mod trace;

/// A value of the RFC 8448 trace by section, step and label. A value the extraction
/// does not have is reported and comes back as one byte 0xee, which equals nothing
/// the checks compare it with.
pub fn tv(section: &[trace::Value], step: &str, label: &str) -> Vec<u8> {
    for v in section {
        if v.1 == step && v.2 == label {
            return unhex(v.3);
        }
    }
    sloplibc::errln!("FAIL: RFC 8448 value missing: {} / {}", step, label).ok();
    alloc::vec![0xee]
}

fn secret(bytes: &[u8]) -> Secret<32> {
    let mut s = Secret::<32>::zero();
    if bytes.len() == 32 {
        s.0.copy_from_slice(bytes);
    }
    s
}

fn codec(t: &mut Tally) {
    let data = [1, 0, 2, 0, 0, 3, 2, 0xaa, 0xbb, 0, 0, 1, 0xcc];
    let mut r = Reader::new(&data);
    t.eq(r.u8(), Ok(1), "codec u8");
    t.eq(r.u16(), Ok(2), "codec u16");
    t.eq(r.u24(), Ok(3), "codec u24");
    t.eq(r.vec8(), Ok(&[0xaa, 0xbb][..]), "codec vec8");
    t.eq(r.vec24(), Ok(&[0xcc][..]), "codec vec24");
    t.eq(r.finish(), Ok(()), "codec finish");
    t.check(r.u8().is_err(), "codec read past the end");
    let mut r = Reader::new(&[0, 5, 1, 2]);
    t.check(r.vec16().is_err(), "codec vec16 length beyond the input");
    let mut r = Reader::new(&[0xff, 0xff, 0xff]);
    t.check(r.vec24().is_err(), "codec vec24 huge length");
    let mut r = Reader::new(&[1, 2]);
    r.u8().ok();
    t.check(r.finish().is_err(), "codec finish with bytes left");
    let mut out = Vec::new();
    let mut w = Writer::new(&mut out);
    let s = w.begin(2);
    w.bytes(&[9; 300]);
    t.eq(w.end(s), Ok(()), "codec writer 2-byte prefix");
    t.eq(&out[..2], &[1, 44][..], "codec writer length 300");
    let mut out = Vec::new();
    let mut w = Writer::new(&mut out);
    let s = w.begin(1);
    w.bytes(&[0; 256]);
    t.check(w.end(s).is_err(), "codec writer 1-byte prefix overflow");
}

/// RFC 8446 7.1 for RFC 8448 section 3 (X25519, TLS_AES_128_GCM_SHA256).
fn key_schedule_section3(t: &mut Tally) {
    let s3 = trace::SECTION_3;
    let ch = tv(s3, "{client} construct a ClientHello handshake message", "ClientHello");
    let sh = tv(s3, "{server} construct a ServerHello handshake message", "ServerHello");
    let ee = tv(s3, "{server} construct an EncryptedExtensions handshake message", "EncryptedExtensions");
    let ct = tv(s3, "{server} construct a Certificate handshake message", "Certificate");
    let cv = tv(s3, "{server} construct a CertificateVerify handshake message", "CertificateVerify");
    let sf = tv(s3, "{server} construct a Finished handshake message", "Finished");
    let cf = tv(s3, "{client} construct a Finished handshake message", "Finished");

    // X25519 (RFC 7748 through slopcrypto) gives the trace's IKM from either side.
    let cpriv = secret(&tv(s3, "{client} create an ephemeral x25519 key pair", "private key"));
    let spub = tv(s3, "{server} create an ephemeral x25519 key pair", "public key");
    let ikm = tv(s3, "{server} extract secret \"handshake\"", "IKM");
    let mut peer = [0u8; 32];
    peer.copy_from_slice(&spub);
    let shared = crypto::x25519(&cpriv, &peer).ok();
    t.check(shared.as_ref().is_some_and(|s| s.0[..] == ikm[..]), "RFC 8448 3: X25519 shared secret = IKM");
    let cpub = crypto::x25519_public(&cpriv).ok();
    t.check(cpub.is_some_and(|p| p[..] == tv(s3, "{client} create an ephemeral x25519 key pair", "public key")[..]), "RFC 8448 3: client X25519 public key");

    let early = keyschedule::early_secret().ok();
    t.check(early.as_ref().is_some_and(|e| e.0[..] == tv(s3, "{server} extract secret \"early\"", "secret")[..]), "RFC 8448 3: early secret");
    t.eq(keyschedule::empty_hash().to_vec(), tv(s3, "{server} derive secret for handshake \"tls13 derived\"", "hash"), "RFC 8448 3: SHA-256 of the empty string");
    let derived = early.as_ref().and_then(|e| keyschedule::derive_secret(&e.0, b"derived", &keyschedule::empty_hash()).ok());
    t.check(derived.is_some_and(|d| d.0[..] == tv(s3, "{server} derive secret for handshake \"tls13 derived\"", "expanded")[..]), "RFC 8448 3: derived (early)");
    let hs = keyschedule::handshake_secret(&secret(&ikm)).ok();
    t.check(hs.as_ref().is_some_and(|h| h.0[..] == tv(s3, "{server} extract secret \"handshake\"", "secret")[..]), "RFC 8448 3: handshake secret");
    let Some(hs) = hs else { return };

    let h_sh = crypto::sha256(&[&ch[..], &sh].concat());
    t.eq(h_sh.to_vec(), tv(s3, "{server} derive secret \"tls13 c hs traffic\"", "hash"), "RFC 8448 3: transcript hash ClientHello..ServerHello");
    let c_hs = keyschedule::derive_secret(&hs.0, b"c hs traffic", &h_sh).unwrap_or_else(|_| secret(&[]));
    let s_hs = keyschedule::derive_secret(&hs.0, b"s hs traffic", &h_sh).unwrap_or_else(|_| secret(&[]));
    t.eq(c_hs.0.to_vec(), tv(s3, "{server} derive secret \"tls13 c hs traffic\"", "expanded"), "RFC 8448 3: client handshake traffic secret");
    t.eq(s_hs.0.to_vec(), tv(s3, "{server} derive secret \"tls13 s hs traffic\"", "expanded"), "RFC 8448 3: server handshake traffic secret");
    let master = keyschedule::master_secret(&hs).unwrap_or_else(|_| secret(&[]));
    t.eq(master.0.to_vec(), tv(s3, "{server} extract secret \"master\"", "secret"), "RFC 8448 3: master secret");

    // 7.3 traffic keys.
    for (sec, step, what) in [
        (&s_hs, "{server} derive write traffic keys for handshake data", "server handshake"),
        (&c_hs, "{server} derive read traffic keys for handshake data", "client handshake"),
    ] {
        let keys = keyschedule::traffic_keys(sec, 16).ok();
        t.check(keys.as_ref().is_some_and(|k| k.key.0[..16] == tv(s3, step, "key expanded")[..]), &alloc::format!("RFC 8448 3: {} key", what));
        t.check(keys.as_ref().is_some_and(|k| k.iv.0[..] == tv(s3, step, "iv expanded")[..]), &alloc::format!("RFC 8448 3: {} iv", what));
    }

    // 4.4.4 Finished.
    let fk = keyschedule::finished_key(&s_hs).ok();
    t.check(fk.is_some_and(|k| k.0[..] == tv(s3, "{server} calculate finished \"tls13 finished\"", "expanded")[..]), "RFC 8448 3: server finished key");
    let h_cv = crypto::sha256(&[&ch[..], &sh, &ee, &ct, &cv].concat());
    t.eq(keyschedule::verify_data(&s_hs, &h_cv).ok().map(|v| v.to_vec()), Some(tv(s3, "{server} calculate finished \"tls13 finished\"", "finished")), "RFC 8448 3: server verify_data");
    t.eq(sf[4..].to_vec(), tv(s3, "{server} calculate finished \"tls13 finished\"", "finished"), "RFC 8448 3: server Finished body");
    let h_sf = crypto::sha256(&[&ch[..], &sh, &ee, &ct, &cv, &sf].concat());
    t.eq(h_sf.to_vec(), tv(s3, "{server} derive secret \"tls13 c ap traffic\"", "hash"), "RFC 8448 3: transcript hash ClientHello..server Finished");
    t.eq(keyschedule::verify_data(&c_hs, &h_sf).ok().map(|v| v.to_vec()), Some(cf[4..].to_vec()), "RFC 8448 3: client verify_data");
    let fk = keyschedule::finished_key(&c_hs).ok();
    t.check(fk.is_some_and(|k| k.0[..] == tv(s3, "{client} calculate finished \"tls13 finished\"", "expanded")[..]), "RFC 8448 3: client finished key");

    let c_ap = keyschedule::derive_secret(&master.0, b"c ap traffic", &h_sf).unwrap_or_else(|_| secret(&[]));
    let s_ap = keyschedule::derive_secret(&master.0, b"s ap traffic", &h_sf).unwrap_or_else(|_| secret(&[]));
    t.eq(c_ap.0.to_vec(), tv(s3, "{server} derive secret \"tls13 c ap traffic\"", "expanded"), "RFC 8448 3: client application traffic secret");
    t.eq(s_ap.0.to_vec(), tv(s3, "{server} derive secret \"tls13 s ap traffic\"", "expanded"), "RFC 8448 3: server application traffic secret");
    for (sec, step, what) in [
        (&s_ap, "{server} derive write traffic keys for application data", "server application"),
        (&c_ap, "{client} derive write traffic keys for application data", "client application"),
    ] {
        let keys = keyschedule::traffic_keys(sec, 16).ok();
        t.check(keys.as_ref().is_some_and(|k| k.key.0[..16] == tv(s3, step, "key expanded")[..]), &alloc::format!("RFC 8448 3: {} key", what));
        t.check(keys.as_ref().is_some_and(|k| k.iv.0[..] == tv(s3, step, "iv expanded")[..]), &alloc::format!("RFC 8448 3: {} iv", what));
    }

    records_section3(t, &s_hs, &c_hs, &s_ap, &c_ap);
}

fn record_body(record: &[u8]) -> ([u8; 5], Vec<u8>) {
    let mut header = [0u8; 5];
    if record.len() >= 5 {
        header.copy_from_slice(&record[..5]);
    }
    (header, record.get(5..).unwrap_or(&[]).to_vec())
}

/// Opens a recorded TLSCiphertext and returns (inner type, content).
pub fn open(p: &mut Protection, record: &[u8]) -> Result<(u8, Vec<u8>), RecordError> {
    let (header, mut body) = record_body(record);
    let (ty, n) = p.open(&header, &mut body)?;
    Ok((ty, body[..n].to_vec()))
}

/// RFC 8446 5.2/5.3 against the section 3 records: every record decrypts (in order,
/// so the sequence numbers 0, 1, 2 under one key are exercised) and every record the
/// client sends is reproduced byte for byte.
fn records_section3(t: &mut Tally, s_hs: &Secret<32>, c_hs: &Secret<32>, s_ap: &Secret<32>, c_ap: &Secret<32>) {
    let s3 = trace::SECTION_3;
    let aes = Aead::Aes128Gcm;
    let Ok(mut p) = Protection::new(aes, s_hs) else { return t.check(false, "protection") };
    let rec = tv(s3, "{server} send handshake record (#2)", "complete record");
    t.eq(open(&mut p, &rec), Ok((content::HANDSHAKE, tv(s3, "{server} send handshake record (#2)", "payload"))), "RFC 8448 3: server handshake flight decrypts");

    let Ok(mut p) = Protection::new(aes, c_hs) else { return };
    let mut out = Vec::new();
    p.seal(content::HANDSHAKE, &tv(s3, "{client} send handshake record (#2)", "payload"), &mut out).ok();
    t.eq(out, tv(s3, "{client} send handshake record (#2)", "complete record"), "RFC 8448 3: client Finished record");

    let Ok(mut p) = Protection::new(aes, s_ap) else { return };
    for (step, ty, what) in [
        ("{server} send handshake record (#3)", content::HANDSHAKE, "NewSessionTicket record (sequence 0)"),
        ("{server} send application_data record", content::APPLICATION_DATA, "application data record (sequence 1)"),
        ("{server} send alert record", content::ALERT, "alert record (sequence 2)"),
    ] {
        t.eq(open(&mut p, &tv(s3, step, "complete record")), Ok((ty, tv(s3, step, "payload"))), &alloc::format!("RFC 8448 3: server {}", what));
    }

    let Ok(mut p) = Protection::new(aes, c_ap) else { return };
    let mut out = Vec::new();
    p.seal(content::APPLICATION_DATA, &tv(s3, "{client} send application_data record", "payload"), &mut out).ok();
    t.eq(out, tv(s3, "{client} send application_data record", "complete record"), "RFC 8448 3: client application data record (sequence 0)");
    let mut out = Vec::new();
    p.seal(content::ALERT, &tv(s3, "{client} send alert record", "payload"), &mut out).ok();
    t.eq(out, tv(s3, "{client} send alert record", "complete record"), "RFC 8448 3: client alert record (sequence 1)");

    // A record decrypted out of order fails: the nonce depends on the sequence number.
    let Ok(mut p) = Protection::new(aes, s_ap) else { return };
    t.eq(open(&mut p, &tv(s3, "{server} send application_data record", "complete record")).map(|_| ()), Err(RecordError::BadRecordMac), "RFC 8448 3: sequence 1 record under sequence 0 fails");
}

/// RFC 8448 section 5: P-256 after a HelloRetryRequest, with the message_hash
/// transcript of RFC 8446 4.4.1.
fn key_schedule_section5(t: &mut Tally) {
    let s5 = trace::SECTION_5;
    let ch1 = tv(s5, "{client} construct a ClientHello handshake message", "ClientHello");
    let hrr = tv(s5, "{server} construct a ServerHello handshake message", "ServerHello");
    let ch2 = tv(s5, "{client} construct a ClientHello handshake message (#2)", "ClientHello");
    let sh = tv(s5, "{server} construct a ServerHello handshake message (#2)", "ServerHello");
    let cpriv = secret(&tv(s5, "{client} create an ephemeral P-256 key pair", "private key"));
    let spub = tv(s5, "{server} create an ephemeral P-256 key pair", "public key");
    let ikm = tv(s5, "{server} extract secret \"handshake\"", "IKM");
    t.check(crypto::p256_public(&cpriv).is_ok_and(|p| p[..] == tv(s5, "{client} create an ephemeral P-256 key pair", "public key")[..]), "RFC 8448 5: client P-256 public key");
    let mut peer = [0u8; 65];
    if spub.len() == 65 {
        peer.copy_from_slice(&spub);
    }
    t.check(crypto::p256_ecdh(&cpriv, &peer).is_ok_and(|s| s.0[..] == ikm[..]), "RFC 8448 5: P-256 ECDH shared secret = IKM");

    let mut synthetic = alloc::vec![254u8, 0, 0, 32];
    synthetic.extend_from_slice(&crypto::sha256(&ch1));
    let h = crypto::sha256(&[&synthetic[..], &hrr, &ch2, &sh].concat());
    t.eq(h.to_vec(), tv(s5, "{server} derive secret \"tls13 c hs traffic\"", "hash"), "RFC 8448 5: transcript hash with message_hash(ClientHello1)");
    let Ok(hs) = keyschedule::handshake_secret(&secret(&ikm)) else { return };
    t.eq(hs.0.to_vec(), tv(s5, "{server} extract secret \"handshake\"", "secret"), "RFC 8448 5: handshake secret");
    let c_hs = keyschedule::derive_secret(&hs.0, b"c hs traffic", &h).unwrap_or_else(|_| secret(&[]));
    let s_hs = keyschedule::derive_secret(&hs.0, b"s hs traffic", &h).unwrap_or_else(|_| secret(&[]));
    t.eq(c_hs.0.to_vec(), tv(s5, "{server} derive secret \"tls13 c hs traffic\"", "expanded"), "RFC 8448 5: client handshake traffic secret");
    t.eq(s_hs.0.to_vec(), tv(s5, "{server} derive secret \"tls13 s hs traffic\"", "expanded"), "RFC 8448 5: server handshake traffic secret");
    let Ok(mut p) = Protection::new(Aead::Aes128Gcm, &s_hs) else { return };
    let rec = tv(s5, "{server} send handshake record (#3)", "complete record");
    t.eq(open(&mut p, &rec), Ok((content::HANDSHAKE, tv(s5, "{server} send handshake record (#3)", "payload"))), "RFC 8448 5: server handshake flight decrypts");
    let Ok(mut p) = Protection::new(Aead::Aes128Gcm, &c_hs) else { return };
    let mut out = Vec::new();
    p.seal(content::HANDSHAKE, &tv(s5, "{client} send handshake record (#3)", "payload"), &mut out).ok();
    t.eq(out, tv(s5, "{client} send handshake record (#3)", "complete record"), "RFC 8448 5: client Finished record");
}

/// RFC 8446 5.2, 5.4 limits and failures of the record layer.
fn record_limits(t: &mut Tally) {
    let key = secret(&[0x11; 32]);
    for aead in [Aead::Aes128Gcm, Aead::ChaCha20Poly1305] {
        let (Ok(mut w), Ok(mut r)) = (Protection::new(aead, &key), Protection::new(aead, &key)) else { return };
        let mut out = Vec::new();
        t.check(w.seal(content::APPLICATION_DATA, &[0u8; 1 << 14], &mut out).is_ok(), "record: 2^14 bytes seal");
        t.eq(out.len(), 5 + (1 << 14) + 1 + 16, "record: full record size");
        t.eq(open(&mut r, &out).map(|(ty, c)| (ty, c.len())), Ok((content::APPLICATION_DATA, 1 << 14)), "record: full record opens");
        t.eq(w.seal(content::APPLICATION_DATA, &[0u8; (1 << 14) + 1], &mut out), Err(RecordError::Overflow), "record: 2^14 + 1 bytes refused");
        // A tag flipped: bad_record_mac.
        let mut out = Vec::new();
        w.seal(content::APPLICATION_DATA, b"abc", &mut out).ok();
        let last = out.len() - 1;
        out[last] ^= 1;
        t.eq(open(&mut r, &out).map(|_| ()), Err(RecordError::BadRecordMac), "record: flipped tag");
        // Too short for a tag and a type byte.
        let (Ok(w), Ok(mut r)) = (Protection::new(aead, &key), Protection::new(aead, &key)) else { return };
        t.eq(open(&mut r, &[23, 3, 3, 0, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]).map(|_| ()), Err(RecordError::TooShort), "record: 16-byte body");
        // Raw AEAD records with chosen inner plaintexts.
        let raw = |w: &Protection, inner: &[u8]| -> Vec<u8> {
            let len = inner.len() + 16;
            let mut rec = alloc::vec![23, 3, 3, (len >> 8) as u8, len as u8];
            let mut header = [0u8; 5];
            header.copy_from_slice(&rec);
            let mut text = inner.to_vec();
            let mut tag = [0u8; 16];
            let mut k = [0u8; 32];
            let keys = keyschedule::traffic_keys(&key, aead.key_len()).ok();
            if let Some(keys) = keys {
                k.copy_from_slice(&keys.key.0);
            }
            crypto::seal(aead, &k, &w.nonce(), &header, &mut text, &mut tag).ok();
            rec.extend_from_slice(&text);
            rec.extend_from_slice(&tag);
            rec
        };
        let rec = raw(&w, &[0; 40]);
        t.eq(open(&mut r, &rec).map(|_| ()), Err(RecordError::NoContentType), "record: all-zero inner plaintext");
        let (Ok(w), Ok(mut r)) = (Protection::new(aead, &key), Protection::new(aead, &key)) else { return };
        let mut inner = alloc::vec![7u8; 10];
        inner.push(content::HANDSHAKE);
        inner.extend_from_slice(&[0; 100]);
        let rec = raw(&w, &inner);
        t.eq(open(&mut r, &rec), Ok((content::HANDSHAKE, alloc::vec![7u8; 10])), "record: padding removed");
        let (Ok(w), Ok(mut r)) = (Protection::new(aead, &key), Protection::new(aead, &key)) else { return };
        let mut inner = alloc::vec![1u8; 1 << 14];
        inner.push(content::APPLICATION_DATA);
        inner.push(0);
        let rec = raw(&w, &inner);
        t.eq(open(&mut r, &rec).map(|_| ()), Err(RecordError::Overflow), "record: inner plaintext 2^14 + 2");
        let mut big = alloc::vec![23u8, 3, 3, ((MAX_CIPHERTEXT + 1) >> 8) as u8, (MAX_CIPHERTEXT + 1) as u8];
        big.resize(5 + MAX_CIPHERTEXT + 1, 0);
        let (Ok(mut r),) = (Protection::new(aead, &key),) else { return };
        t.eq(open(&mut r, &big).map(|_| ()), Err(RecordError::Overflow), "record: ciphertext 2^14 + 257");
    }
}

pub fn run(t: &mut Tally) {
    codec(t);
    key_schedule_section3(t);
    key_schedule_section5(t);
    record_limits(t);
}
