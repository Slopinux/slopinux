//! Generated database text and command arguments, without filesystem effects.
use super::package_fixture as fixture;
use super::{mutate, Rng};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use spam::{
    database::{self, Database, Record},
    json::{self, Json},
    package,
};
pub(super) fn run(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let raw = package::build(fixture::METADATA, &fixture::entries(), &fixture::SEED).unwrap();
    let key = package::public_key(&fixture::SEED);
    let verified = package::verify(&raw, &key).unwrap();
    let record = Record::from_package(
        &verified,
        &database::hex(&package::sha256(&raw)),
        &database::hex(&key),
    )
    .unwrap();
    let db = Database {
        id: "g-00000000000000000000000000000000".to_string(),
        packages: alloc::vec![record],
    };
    let base = db.encode().unwrap();
    for i in 0..count {
        let mut bytes = base.clone();
        if i % 5 == 0 {
            let mut value = json::parse(&bytes).unwrap();
            if let Json::Object(ref mut root) = value {
                root.insert("format".to_string(), Json::from_u64(1));
                if let Some(Json::Array(records)) = root.get_mut("packages") {
                    for record in records {
                        if let Json::Object(fields) = record {
                            fields.remove("with_optional");
                        }
                    }
                }
            }
            bytes = json::to_string(&value).into_bytes();
        }
        match i % 4 {
            0 => {}
            1 => mutate(rng, &mut bytes),
            2 => {
                bytes.truncate(rng.below(bytes.len()));
            }
            _ => {
                let mut value = json::parse(&bytes).unwrap();
                if let Json::Object(ref mut root) = value {
                    let key = ["format", "id", "packages", "unknown"][rng.below(4)];
                    let field = match rng.below(5) {
                        0 => Json::Null,
                        1 => Json::from_u64(rng.next()),
                        2 => Json::String("../../escape".to_string()),
                        3 => Json::Array(Vec::new()),
                        _ => Json::String("g-00000000000000000000000000000000".to_string()),
                    };
                    root.insert(key.to_string(), field);
                }
                bytes = json::to_string(&value).into_bytes();
            }
        }
        let first = Database::parse(&bytes);
        let second = Database::parse(&bytes);
        match (first, second) {
            (Ok(a), Ok(b)) if a == b => {
                *accepted += 1;
                if Database::parse(
                    &a.encode()
                        .map_err(|e| format!("database encode: {:?}", e))?,
                )
                .ok()
                    != Some(a)
                {
                    return Err(format!("database round trip {}", i));
                }
            }
            (Err(a), Err(b)) if format!("{:?}", a) == format!("{:?}", b) => {}
            _ => return Err(format!("database nondeterminism {}", i)),
        }
    }
    Ok(())
}
pub(super) fn arguments(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let tokens: &[&[u8]] = &[
        b"deps",
        b"rdeps",
        b"graph",
        b"autoremove",
        b"--with",
        b"--with-optional",
        b"spam",
        b"install",
        b"remove",
        b"list",
        b"check",
        b"--json",
        b"--root",
        b"/tmp/state",
        b"--key",
        b"key.pub",
        b"fixture",
        b"--",
        b"--help",
        b"\xff",
        b"--dry-run",
        b"--profile",
        b"default",
        b"--verbose",
        b"--user",
        b"--system",
    ];
    for i in 0..count {
        let n = 1 + rng.below(10);
        let mut args: Vec<Vec<u8>> = Vec::new();
        args.push(b"spam".to_vec());
        for _ in 0..n {
            let mut token = tokens[rng.below(tokens.len())].to_vec();
            if rng.chance(25) {
                mutate(rng, &mut token);
            }
            args.push(token);
        }
        let refs: Vec<&[u8]> = args.iter().map(Vec::as_slice).collect();
        let first = spam::cli::validate_arguments(&refs);
        if first != spam::cli::validate_arguments(&refs) {
            return Err(format!("argument parse nondeterminism {}", i));
        }
        if first.is_ok() {
            *accepted += 1;
        }
    }
    Ok(())
}
