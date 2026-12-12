//! Generated database text and command arguments, without filesystem effects.
use super::package_fixture as fixture;
use super::{mutate, Rng};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use spam::{
    database::{self, Database, Record, Selection},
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
    // Two versions of one name, so selections and version order are exercised.
    let mut second = record.clone();
    second.version = "1.10.0-rc.1".to_string();
    let db = Database {
        id: "g-00000000000000000000000000000000".to_string(),
        packages: alloc::vec![record, second],
        selections: alloc::vec![Selection {
            name: "fixture".to_string(),
            default: "1.2.3".to_string(),
            pinned: true,
        }],
    };
    let base = db.encode().unwrap();
    for i in 0..count {
        let mut bytes = base.clone();
        // Every fifth input is first turned into an older development format;
        // whatever the later mutation, it must never be accepted as format 3.
        let legacy = i % 5 == 0;
        if legacy {
            let mut value = json::parse(&bytes).unwrap();
            if let Json::Object(ref mut root) = value {
                root.insert("format".to_string(), Json::from_u64(1 + rng.below(2) as u64));
                root.remove("selections");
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
                    let field = match rng.below(6) {
                        0 => Json::Null,
                        1 => Json::from_u64(rng.next()),
                        2 => Json::String("../../escape".to_string()),
                        3 => Json::Array(Vec::new()),
                        4 => Json::String("1.2.3".to_string()),
                        _ => Json::String("g-00000000000000000000000000000000".to_string()),
                    };
                    if rng.chance(50) {
                        let key = ["format", "id", "packages", "selections", "unknown"][rng.below(5)];
                        root.insert(key.to_string(), field);
                    } else if let Some(Json::Array(list)) = root.get_mut("selections") {
                        if let Some(Json::Object(s)) = list.first_mut() {
                            let key = ["name", "default", "pinned", "extra"][rng.below(4)];
                            s.insert(key.to_string(), field);
                        }
                    }
                }
                bytes = json::to_string(&value).into_bytes();
            }
        }
        let first = Database::parse(&bytes);
        let second = Database::parse(&bytes);
        match (first, second) {
            (Ok(a), Ok(b)) if a == b => {
                if legacy {
                    return Err(format!("old database format accepted {}", i));
                }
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
        b"versions",
        b"current",
        b"use",
        b"pin",
        b"unpin",
        b"fixture@1",
        b"fixture@1.2.3",
        b"./fixture.slpkg",
        b"profile",
        b"create",
        b"work",
        b"--yes",
        b"cache",
        b"clean",
        b"../bad",
        b".hidden",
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
            // Stage 8 #8: an accepted command line never combines --user with
            // --system, and every --profile value is a valid profile name.
            // `--help` and `--version` end parsing early and do nothing.
            let positional = refs
                .iter()
                .position(|a| *a == b"--" || *a == b"--help" || *a == b"--version")
                .unwrap_or(refs.len());
            let options = &refs[..positional];
            if refs[positional..].first().is_some_and(|a| *a != b"--") {
                continue;
            }
            if options.contains(&&b"--user"[..]) && options.contains(&&b"--system"[..]) {
                return Err(format!("--user with --system accepted {}", i));
            }
            // Stage 8 #12 part 7 (D-138): the cache is the scope's, never a profile's.
            if options.get(1) == Some(&&b"cache"[..]) && options.contains(&&b"--profile"[..]) {
                return Err(format!("cache with --profile accepted {}", i));
            }
            for pair in options.windows(2) {
                if pair[0] == b"--profile"
                    && !core::str::from_utf8(pair[1]).is_ok_and(spam::scope::valid_profile)
                {
                    return Err(format!("invalid --profile accepted {}", i));
                }
            }
        }
    }
    Ok(())
}
