//! Signature envelopes of repository metadata files (D-091, docs/spam/README.md).
//!
//! A metadata file is the JSON object `{"signatures":[...],"signed":"DOCUMENT"}` with
//! exactly these two fields. `signed` is the document's text as a JSON string; the
//! signed bytes are that string's decoded UTF-8 bytes exactly, never a re-serialised
//! value, so there is no canonicalisation step. Each signature is plain RFC 8032
//! Ed25519 over the ASCII domain `Slopinux repository metadata v1`, a NUL, the role
//! name, a NUL and the 32-byte SHA-256 of the signed bytes.
//!
//! Thresholds count distinct keys of the role with at least one valid signature:
//! a key is counted once however often it appears, keys the role does not list are
//! ignored, and an invalid signature by a listed key simply does not count.
use crate::{
    json::{self, Json},
    package,
    repo_metadata::{exact, hex, text, unhex, Document, Error, Key, Role, RoleKeys, MAX_SIGNATURES},
};
use alloc::{string::String, vec::Vec};
use slopcrypto::{slop_ed25519_sign, slop_ed25519_verify};

const DOMAIN: &[u8] = b"Slopinux repository metadata v1\0";

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Signature {
    pub key: Key,
    pub sig: [u8; 64],
}

/// A parsed but not yet verified envelope.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Envelope {
    pub document: String,
    pub signatures: Vec<Signature>,
}

/// The exact message each key signs for a document of `role`.
pub fn message(role: Role, document: &str) -> Vec<u8> {
    let mut out = DOMAIN.to_vec();
    out.extend_from_slice(role.name().as_bytes());
    out.push(0);
    out.extend_from_slice(&package::sha256(document.as_bytes()));
    out
}

fn verify_one(key: &Key, message: &[u8], sig: &[u8; 64]) -> bool {
    // SAFETY: key and signature have the C API's fixed sizes; message is a valid slice.
    unsafe { slop_ed25519_verify(key.as_ptr(), message.as_ptr().cast(), message.len(), sig.as_ptr()) == 1 }
}

impl Envelope {
    /// Parses a metadata file of `role`: size bound, UTF-8 JSON, exact fields.
    pub fn parse(bytes: &[u8], role: Role) -> Result<Envelope, Error> {
        if bytes.len() > role.max_size() {
            return Err(Error::Malformed(role));
        }
        let value = json::parse(bytes).map_err(|_| Error::Malformed(role))?;
        let members = exact(&value, &["signatures", "signed"], role)?;
        let list = members
            .get("signatures")
            .and_then(Json::as_array)
            .ok_or(Error::Malformed(role))?;
        if list.len() > MAX_SIGNATURES {
            return Err(Error::Malformed(role));
        }
        let mut signatures = Vec::with_capacity(list.len());
        for item in list {
            let entry = exact(item, &["key", "sig"], role)?;
            signatures.push(Signature {
                key: unhex::<32>(text(entry, "key", role)?).ok_or(Error::Malformed(role))?,
                sig: unhex::<64>(text(entry, "sig", role)?).ok_or(Error::Malformed(role))?,
            });
        }
        Ok(Envelope {
            document: String::from(text(members, "signed", role)?),
            signatures,
        })
    }

    /// The number of distinct keys of `keys` with a valid signature, stopping early
    /// once `stop_at` is reached.
    fn count(&self, role: Role, keys: &[Key], stop_at: u64) -> u64 {
        let message = message(role, &self.document);
        let mut counted: Vec<&Key> = Vec::new();
        for s in &self.signatures {
            if counted.len() as u64 >= stop_at {
                break;
            }
            if !keys.contains(&s.key) || counted.contains(&&s.key) {
                continue;
            }
            if verify_one(&s.key, &message, &s.sig) {
                counted.push(&s.key);
            }
        }
        counted.len() as u64
    }

    /// Whether at least `keys.threshold` distinct keys of the role signed validly.
    pub fn meets(&self, role: Role, keys: &RoleKeys) -> bool {
        self.count(role, &keys.keys, keys.threshold) >= keys.threshold
    }

    /// Whether `key` itself made a valid signature.
    pub fn signed_by(&self, role: Role, key: &Key) -> bool {
        self.count(role, core::slice::from_ref(key), 1) == 1
    }

    /// The file bytes: compact JSON and a final newline.
    pub fn to_bytes(&self) -> Vec<u8> {
        let mut root = alloc::collections::BTreeMap::new();
        root.insert(
            String::from("signatures"),
            Json::Array(
                self.signatures
                    .iter()
                    .map(|s| {
                        let mut entry = alloc::collections::BTreeMap::new();
                        entry.insert(String::from("key"), Json::String(hex(&s.key)));
                        entry.insert(String::from("sig"), Json::String(hex(&s.sig)));
                        Json::Object(entry)
                    })
                    .collect(),
            ),
        );
        root.insert(String::from("signed"), Json::String(self.document.clone()));
        let mut bytes = json::to_string(&Json::Object(root)).into_bytes();
        bytes.push(b'\n');
        bytes
    }
}

/// The public key of an Ed25519 seed.
pub fn public_key(seed: &[u8; 32]) -> Key {
    package::public_key(seed)
}

fn sign_one(role: Role, document: &str, seed: &[u8; 32]) -> Signature {
    let message = message(role, document);
    let mut sig = [0u8; 64];
    // SAFETY: seed and signature sizes match the C API; message is a valid slice.
    unsafe {
        slop_ed25519_sign(seed.as_ptr(), message.as_ptr().cast(), message.len(), sig.as_mut_ptr());
    }
    Signature {
        key: public_key(seed),
        sig,
    }
}

/// Writes `doc` as a metadata file signed by every seed, in order. The seeds are the
/// caller's key material; nothing is stored. Fails if the document breaks a rule, a
/// seed repeats, or the file would exceed the role's bound.
pub fn sign<T: Document + PartialEq>(doc: &T, seeds: &[[u8; 32]]) -> Result<Vec<u8>, Error> {
    let document = doc.document()?;
    let mut envelope = Envelope {
        document,
        signatures: Vec::new(),
    };
    for seed in seeds {
        add(&mut envelope, T::ROLE, seed)?;
    }
    finish(envelope, T::ROLE)
}

/// Adds one more signature to an existing metadata file of `role` (several key
/// holders signing one document in turn).
pub fn add_signature(bytes: &[u8], role: Role, seed: &[u8; 32]) -> Result<Vec<u8>, Error> {
    let mut envelope = Envelope::parse(bytes, role)?;
    add(&mut envelope, role, seed)?;
    finish(envelope, role)
}

fn add(envelope: &mut Envelope, role: Role, seed: &[u8; 32]) -> Result<(), Error> {
    let signature = sign_one(role, &envelope.document, seed);
    if envelope.signatures.len() >= MAX_SIGNATURES || envelope.signatures.iter().any(|s| s.key == signature.key) {
        return Err(Error::Malformed(role));
    }
    envelope.signatures.push(signature);
    Ok(())
}

fn finish(envelope: Envelope, role: Role) -> Result<Vec<u8>, Error> {
    let bytes = envelope.to_bytes();
    if bytes.len() > role.max_size() || Envelope::parse(&bytes, role).as_ref() != Ok(&envelope) {
        return Err(Error::Malformed(role));
    }
    Ok(bytes)
}
