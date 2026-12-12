//! The TLS 1.3 record layer (RFC 8446 section 5): record headers, record protection
//! with the per-record nonce, the inner content type and padding, sequence numbers.
//!
//! [`Protection`] is one direction's traffic key. [`Protection::seal`] appends one
//! TLSCiphertext (5.2); [`Protection::open`] decrypts one received record body in place
//! and returns the inner content type and the content length. The connection decides
//! which record types are acceptable in which state (`client.rs`).

use alloc::vec::Vec;

use crate::crypto::{self, Aead, OpenError, Secret, NONCE_LEN, TAG_LEN};
use crate::keyschedule::{self, TrafficKeys};

/// ContentType values (RFC 8446 5.1).
pub mod content {
    pub const CHANGE_CIPHER_SPEC: u8 = 20;
    pub const ALERT: u8 = 21;
    pub const HANDSHAKE: u8 = 22;
    pub const APPLICATION_DATA: u8 = 23;
}

/// Record header length.
pub const HEADER_LEN: usize = 5;
/// Largest TLSPlaintext.fragment (2^14, 5.1).
pub const MAX_PLAINTEXT: usize = 1 << 14;
/// Largest TLSInnerPlaintext: content, type byte and padding (2^14 + 1, 5.4).
pub const MAX_INNER_PLAINTEXT: usize = MAX_PLAINTEXT + 1;
/// Largest TLSCiphertext.length (2^14 + 256, 5.2).
pub const MAX_CIPHERTEXT: usize = MAX_PLAINTEXT + 256;
/// Largest record on the wire.
pub const MAX_RECORD: usize = HEADER_LEN + MAX_CIPHERTEXT;

/// Records that may be sealed with one AES-128-GCM key before the connection stops
/// sending (RFC 8446 5.5: up to 2^24.5 full-size records keep the safety margin;
/// D-117 open question T-6: no KeyUpdate is initiated, the connection ends instead).
pub const AES_GCM_RECORD_LIMIT: u64 = 1 << 24;

/// Why a record could not be protected or deprotected.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum RecordError {
    /// The AEAD tag does not match (bad_record_mac).
    BadRecordMac,
    /// A ciphertext over 2^14 + 256 bytes or an inner plaintext over 2^14 + 1
    /// (record_overflow), or a body too short to hold a tag and a type byte
    /// (bad_record_mac: it cannot be an output of the peer's AEAD).
    Overflow,
    /// A body shorter than the tag plus the type byte.
    TooShort,
    /// The decrypted record holds only zeros: no content type (unexpected_message).
    NoContentType,
    /// The sequence number would wrap, or the key reached its usage limit (5.3, 5.5).
    Exhausted,
    /// slopcrypto failed unexpectedly.
    Crypto,
}

/// One direction's record protection: AEAD, key, IV and sequence number.
pub struct Protection {
    aead: Aead,
    keys: TrafficKeys,
    seq: u64,
    limit: u64,
    /// Test builds: the next `seal` fails before encrypting (the failure path).
    #[cfg(sloptls_test_hooks)]
    fail_seal: bool,
    /// Test builds: whether the last `seal` held plaintext in a buffer too small for
    /// the rest of the record.
    #[cfg(sloptls_test_hooks)]
    grew_with_plaintext: bool,
}

impl Protection {
    /// The protection for `traffic_secret` (7.3); the sequence number starts at 0.
    pub fn new(aead: Aead, traffic_secret: &Secret<32>) -> Result<Protection, RecordError> {
        let keys = keyschedule::traffic_keys(traffic_secret, aead.key_len()).map_err(|_| RecordError::Crypto)?;
        // The last sequence number is kept for a closing alert (5.3: never wrap).
        let limit = match aead {
            Aead::Aes128Gcm => AES_GCM_RECORD_LIMIT,
            Aead::ChaCha20Poly1305 => u64::MAX - 1,
        };
        Ok(Protection {
            aead,
            keys,
            seq: 0,
            limit,
            #[cfg(sloptls_test_hooks)]
            fail_seal: false,
            #[cfg(sloptls_test_hooks)]
            grew_with_plaintext: false,
        })
    }

    pub fn sequence(&self) -> u64 {
        self.seq
    }

    /// Whether the key may still protect application data: below the AES-GCM usage
    /// limit of 5.5 and one record short of the 64-bit sequence space, so that a
    /// closing alert can still be sent.
    pub fn may_send_data(&self) -> bool {
        self.seq < self.limit
    }

    /// Sets the sequence number (tests of the overflow and usage limits; test builds
    /// only, as reusing a sequence number reuses a nonce).
    #[cfg(sloptls_test_hooks)]
    pub fn set_sequence(&mut self, seq: u64) {
        self.seq = seq;
    }

    /// Makes the next `seal` fail before it encrypts (test builds only: the failure
    /// path cannot be reached otherwise).
    #[cfg(sloptls_test_hooks)]
    pub fn fail_next_seal(&mut self) {
        self.fail_seal = true;
    }

    /// Whether, in the last `seal`, the output buffer held the plaintext without room
    /// for the rest of the record, so that it had to grow (and could move, leaving a copy
    /// in the freed allocation) while the plaintext was in it (test builds only). This
    /// does not depend on what the allocator then does.
    #[cfg(sloptls_test_hooks)]
    pub fn grew_with_plaintext(&self) -> bool {
        self.grew_with_plaintext
    }

    /// The key and IV (test builds only).
    #[cfg(sloptls_test_hooks)]
    pub fn keys(&self) -> &TrafficKeys {
        &self.keys
    }

    /// The per-record nonce (5.3): the 64-bit sequence number, big-endian, left-padded
    /// to 12 bytes and XORed with the IV.
    pub fn nonce(&self) -> [u8; NONCE_LEN] {
        let mut nonce = self.keys.iv.0;
        let seq = self.seq.to_be_bytes();
        for i in 0..8 {
            nonce[NONCE_LEN - 8 + i] ^= seq[i];
        }
        nonce
    }

    /// Appends one TLSCiphertext carrying `content` of type `content_type`, without
    /// padding: header (application_data, 0x0303, length), then the AEAD output of
    /// TLSInnerPlaintext with the header as additional data (5.2). `content` is at most
    /// 2^14 bytes.
    pub fn seal(&mut self, content_type: u8, content: &[u8], out: &mut Vec<u8>) -> Result<(), RecordError> {
        if content.len() > MAX_PLAINTEXT {
            return Err(RecordError::Overflow);
        }
        if self.seq == u64::MAX {
            return Err(RecordError::Exhausted);
        }
        let length = content.len() + 1 + TAG_LEN;
        let start = out.len();
        // Room for the whole record before the plaintext is copied: the buffer cannot
        // grow (and move, leaving a copy in the freed allocation) while it holds the
        // plaintext (the maintainer's P2 of 2026-12-07).
        out.reserve(HEADER_LEN + length);
        out.extend_from_slice(&[content::APPLICATION_DATA, 0x03, 0x03, (length >> 8) as u8, length as u8]);
        out.extend_from_slice(content);
        #[cfg(sloptls_test_hooks)]
        {
            self.grew_with_plaintext = out.capacity() < out.len() + 1 + TAG_LEN;
        }
        out.push(content_type);
        let mut header = [0u8; HEADER_LEN];
        header.copy_from_slice(&out[start..start + HEADER_LEN]);
        let mut tag = [0u8; TAG_LEN];
        let nonce = self.nonce();
        let text = &mut out[start + HEADER_LEN..];
        #[cfg(sloptls_test_hooks)]
        let forced = core::mem::take(&mut self.fail_seal);
        #[cfg(not(sloptls_test_hooks))]
        let forced = false;
        if forced || crypto::seal(self.aead, &self.keys.key.0, &nonce, &header, text, &mut tag).is_err() {
            // The span may still hold plaintext: wiped before it leaves the vector.
            crypto::wipe(&mut out[start..]);
            out.truncate(start);
            return Err(RecordError::Crypto);
        }
        out.extend_from_slice(&tag);
        self.seq += 1;
        Ok(())
    }

    /// Decrypts a received record body (`header` is its 5-byte header, the additional
    /// data) in place. Returns the inner content type and the content length; the
    /// content is `body[..length]`. The caller has checked the outer type
    /// (application_data) and that the length is at most 2^14 + 256.
    pub fn open(&mut self, header: &[u8; HEADER_LEN], body: &mut [u8]) -> Result<(u8, usize), RecordError> {
        if body.len() > MAX_CIPHERTEXT {
            return Err(RecordError::Overflow);
        }
        if body.len() < TAG_LEN + 1 {
            return Err(RecordError::TooShort);
        }
        // 5.5 and D-117 T-6 on receive too (the maintainer's P2 of 2026-12-07): at most
        // 2^24 records under one AES-128-GCM key; ChaCha20-Poly1305 is bounded by the
        // sequence space (5.3).
        let limit = match self.aead {
            Aead::Aes128Gcm => AES_GCM_RECORD_LIMIT,
            Aead::ChaCha20Poly1305 => u64::MAX,
        };
        if self.seq >= limit {
            return Err(RecordError::Exhausted);
        }
        let text_len = body.len() - TAG_LEN;
        let (text, tag) = body.split_at_mut(text_len);
        let mut tag_bytes = [0u8; TAG_LEN];
        tag_bytes.copy_from_slice(tag);
        let nonce = self.nonce();
        match crypto::open(self.aead, &self.keys.key.0, &nonce, header, text, &tag_bytes) {
            Ok(()) => {}
            Err(OpenError::BadTag) => return Err(RecordError::BadRecordMac),
            Err(OpenError::Failure) => return Err(RecordError::Crypto),
        }
        self.seq += 1;
        if text_len > MAX_INNER_PLAINTEXT {
            return Err(RecordError::Overflow);
        }
        // 5.4: scan from the end of the decrypted text for the first non-zero byte,
        // never before its start.
        let mut i = text_len;
        while i > 0 {
            i -= 1;
            if text[i] != 0 {
                return Ok((text[i], i));
            }
        }
        Err(RecordError::NoContentType)
    }
}
