//! Stage 8 #12 part 3 (D-135): generated and mutated lockfiles (lockfile.rs)
//! and export files (export.rs). Besides "no panic": an accepted input is the
//! canonical encoding of what it parses to, within every bound, with valid,
//! strictly sorted and unique entries; a generated valid file always reads back.
use super::{mutate, Rng};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use spam::{
    database::{self, Database, Reason, Record, MAX_PACKAGES},
    export,
    lockfile::{self, Lock},
    version::Version,
};

const NAMES: &[&str] = &["a", "app", "lib-x", "x.y", "Z9", "p_q", "zz+1", "../a", "a b", "", "\u{e9}", "a@b"];
const VERSIONS: &[&str] = &["1.0.0", "10.0.0", "9.0.0", "1.0.0-rc.1", "2.0", "0.0.1+b", "1", "x", ""];

fn digest(rng: &mut Rng) -> String {
    let mut s = String::new();
    for _ in 0..64 {
        s.push(*rng.pick(&['0', '7', 'a', 'f']));
    }
    s
}

/// A database of 0 to 8 records with valid names and versions.
fn records(rng: &mut Rng) -> Database {
    let mut packages: Vec<Record> = Vec::new();
    for _ in 0..rng.below(9) {
        let name = *rng.pick(&NAMES[..7]);
        let version = *rng.pick(&VERSIONS[..6]);
        if packages.iter().any(|p| p.name == name && p.version == version) {
            continue;
        }
        packages.push(Record {
            name: name.to_string(),
            version: version.to_string(),
            archive: digest(rng),
            key: "0".repeat(64),
            reason: if rng.chance(60) { Reason::Explicit } else { Reason::Dependency },
            protected: false,
            with_optional: false,
            files: Vec::new(),
            repository: None,
        });
    }
    Database {
        strict: Default::default(),
        id: String::new(),
        packages,
        selections: Vec::new(),
    }
}

fn sorted_unique(pairs: &[(&str, &str)]) -> bool {
    pairs.windows(2).all(|w| {
        let (a, b) = (w[0], w[1]);
        a.0 < b.0
            || a.0 == b.0
                && matches!((Version::parse(a.1), Version::parse(b.1)), (Ok(x), Ok(y)) if x < y)
    })
}

/// Lockfiles: generated from random profiles, hand-built with hostile fields,
/// and mutated.
pub(super) fn lockfiles(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let db = records(rng);
        let lock = Lock::of(&db);
        let good = lock.encode();
        if Lock::parse(&good).as_ref() != Ok(&lock) {
            return Err(format!("lockfile: a generated lock does not read back: {}", super::hex(&good)));
        }
        let mut bytes = match i % 3 {
            0 => good,
            1 => {
                // Hand-built entries: any name, version and digest.
                let mut s = String::from("{\"format\":1,\"packages\":[");
                for k in 0..rng.below(4) {
                    if k > 0 {
                        s.push(',');
                    }
                    let archive = if rng.chance(70) { digest(rng) } else { "A".repeat(64) };
                    s.push_str(&format!(
                        "{{\"archive\":\"{}\",\"name\":\"{}\",\"version\":\"{}\"}}",
                        archive,
                        rng.pick(NAMES),
                        rng.pick(VERSIONS)
                    ));
                }
                s.push_str("]}\n");
                s.into_bytes()
            }
            _ => good,
        };
        if i % 3 != 1 || rng.chance(50) {
            mutate(rng, &mut bytes);
        }
        if let Ok(parsed) = Lock::parse(&bytes) {
            *accepted += 1;
            let hex = || super::hex(&bytes);
            if parsed.encode() != bytes {
                return Err(format!("lockfile: accepted a non-canonical file: {}", hex()));
            }
            if bytes.len() > lockfile::MAX_LOCK || parsed.entries.len() > MAX_PACKAGES {
                return Err(format!("lockfile: accepted beyond a bound: {}", hex()));
            }
            let pairs: Vec<(&str, &str)> =
                parsed.entries.iter().map(|e| (e.name.as_str(), e.version.as_str())).collect();
            if !sorted_unique(&pairs) {
                return Err(format!("lockfile: accepted unsorted or duplicate entries: {}", hex()));
            }
            for e in &parsed.entries {
                if !database::identifier(&e.name)
                    || Version::parse(&e.version).is_err()
                    || database::unhex32(&e.archive).is_err()
                    || !parsed.allows(&e.name, &e.version, &e.archive)
                {
                    return Err(format!("lockfile: accepted an invalid entry: {}", hex()));
                }
            }
        }
    }
    Ok(())
}

/// Export files: generated from random profiles, hand-built, and mutated.
pub(super) fn exports(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let db = records(rng);
        let lines = export::lines(&db);
        let good = export::encode(&lines);
        if export::parse(&good).as_ref() != Ok(&lines) {
            return Err(format!("export: a generated file does not read back: {}", super::hex(&good)));
        }
        if lines.iter().any(|l| !db.packages.iter().any(|r| r.name == l.name && r.version == l.version && r.reason == Reason::Explicit)) {
            return Err("export: a line that is not an explicit record".to_string());
        }
        let mut bytes = if i % 3 == 1 {
            let mut s = String::from(export::HEADER);
            for _ in 0..rng.below(4) {
                s.push_str(&format!("{}@{}\n", rng.pick(NAMES), rng.pick(VERSIONS)));
            }
            s.into_bytes()
        } else {
            good
        };
        if i % 3 != 1 || rng.chance(50) {
            mutate(rng, &mut bytes);
        }
        if let Ok(parsed) = export::parse(&bytes) {
            *accepted += 1;
            let hex = || super::hex(&bytes);
            if export::encode(&parsed) != bytes {
                return Err(format!("export: accepted a non-canonical file: {}", hex()));
            }
            if bytes.len() > export::MAX_EXPORT || parsed.len() > MAX_PACKAGES {
                return Err(format!("export: accepted beyond a bound: {}", hex()));
            }
            let pairs: Vec<(&str, &str)> = parsed.iter().map(|l| (l.name.as_str(), l.version.as_str())).collect();
            if !sorted_unique(&pairs) {
                return Err(format!("export: accepted unsorted or duplicate lines: {}", hex()));
            }
            if parsed.iter().any(|l| !database::identifier(&l.name) || Version::parse(&l.version).is_err()) {
                return Err(format!("export: accepted an invalid line: {}", hex()));
            }
        }
    }
    Ok(())
}
