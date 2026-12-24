//! Generated signed and unsigned .slpkg inputs. Signing test mutations is essential:
//! otherwise the fuzz suite would exercise only the signature refusal path.
use super::{hex, mutate, Rng};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use slopcrypto::slop_ed25519_sign;
use spam::{
    json::{self, Json},
    package,
};
use super::package_fixture as fixture;
fn sign(bytes: &mut Vec<u8>) {
    bytes.truncate(bytes.len() - 64);
    let mut message = b"Slopinux .slpkg v1\0".to_vec();
    message.extend_from_slice(&package::sha256(bytes));
    let mut sig = [0; 64];
    // SAFETY: all arrays and slices match the C API's sizes.
    unsafe {
        slop_ed25519_sign(
            fixture::SEED.as_ptr(),
            message.as_ptr().cast(),
            message.len(),
            sig.as_mut_ptr(),
        );
    }
    bytes.extend_from_slice(&sig);
}
pub(super) fn run(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let base = package::build(fixture::METADATA, &fixture::entries(), &fixture::SEED).unwrap();
    let key = package::public_key(&fixture::SEED);
    let index_len = u64::from_le_bytes(base[16..24].try_into().unwrap()) as usize;
    for i in 0..count {
        let mut bytes = base.clone();
        match i % 6 {
            0 => {}
            1 => mutate(rng, &mut bytes),
            2 => {
                let at = 32 + index_len + rng.below(base.len() - 64 - 32 - index_len);
                bytes[at] ^= 1 << rng.below(8);
                sign(&mut bytes);
            }
            3 | 4 => {
                let mut index = base[32..32 + index_len].to_vec();
                if i % 6 == 3 {
                    mutate(rng, &mut index);
                } else {
                    let mut v = json::parse(&index).unwrap();
                    if let Json::Object(ref mut root) = v {
                        if let Some(Json::Array(files)) = root.get_mut("files") {
                            let at = rng.below(files.len());
                            if let Json::Object(ref mut entry) = files[at] {
                                let fields = [
                                    "path", "kind", "size", "length", "offset", "mode", "target",
                                    "sha256",
                                ];
                                let field = fields[rng.below(fields.len())];
                                let value = match rng.below(5) {
                                    0 => Json::from_u64(rng.next()),
                                    1 => Json::Null,
                                    _ => Json::String(
                                        [
                                            "../escape",
                                            "/absolute",
                                            "bin",
                                            "bin/hello",
                                            "hardlink",
                                            "symlink",
                                            ".",
                                            "",
                                            "0",
                                            "../../outside",
                                        ][rng.below(10)]
                                        .to_string(),
                                    ),
                                };
                                entry.insert(field.to_string(), value);
                            }
                        }
                    }
                    index = json::to_string(&v).into_bytes();
                }
                bytes.truncate(32);
                bytes[16..24].copy_from_slice(&(index.len() as u64).to_le_bytes());
                bytes.extend_from_slice(&index);
                bytes.extend_from_slice(&base[32 + index_len..]);
                sign(&mut bytes);
            }
            _ => {
                let mut entries = fixture::entries();
                let data: Vec<u8> = (0..rng.below(128)).map(|_| rng.next() as u8).collect();
                entries[1].content = package::Content::File(data);
                bytes = package::build(fixture::METADATA, &entries, &fixture::SEED).unwrap();
            }
        }
        let one = package::verify(&bytes, &key);
        let two = package::verify(&bytes, &key);
        match (one, two) {
            (Err(a), Err(b)) if a == b => {}
            (Ok(a), Ok(b)) if a.entries() == b.entries() && a.metadata() == b.metadata() => {
                *accepted += 1;
                let rebuilt = package::build(a.metadata(), a.entries(), &fixture::SEED)
                    .map_err(|e| format!("package rebuild {}: {:?}", i, e))?;
                let checked = package::verify(&rebuilt, &key)
                    .map_err(|e| format!("rebuilt verify {}: {:?}", i, e))?;
                if a.entries() != checked.entries() || a.metadata() != checked.metadata() {
                    return Err(format!(
                        "package re-encode invariant {}: {}",
                        i,
                        hex(&bytes)
                    ));
                }
            }
            _ => return Err(format!("package nondeterministic {}: {}", i, hex(&bytes))),
        }
    }
    Ok(())
}
