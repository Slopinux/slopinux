//! Stage 8 #8 (D-093) generated inputs: profile names and HOME-derived paths,
//! link planning against an independently written set-based oracle with an
//! applied-state check, and the link record codec (encode/parse property).
use super::{mutate, Rng};
use alloc::{
    collections::{BTreeMap, BTreeSet},
    format,
    string::{String, ToString},
    vec::Vec,
};
use spam::{
    links::{self, Entry},
    scope::{self, Kind, Target},
};

/// Independent profile-name rule: first byte in [0-9A-Za-z], every byte in that
/// set or one of `.`, `_`, `-`, length 1..=64.
fn oracle_profile(name: &[u8]) -> bool {
    const ALNUM: &[u8] = b"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    let class = |b: u8| ALNUM.contains(&b);
    (1..=64).contains(&name.len())
        && class(name[0])
        && name.iter().all(|&b| class(b) || b == b'.' || b == b'_' || b == b'-')
}

pub(super) fn profiles(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let pieces = ["default", "work", "a", "Z9", ".", "-", "_", "..", "/", "é", " ", "x", "py3.12", "\n", ":"];
    for i in 0..count {
        let mut text = Vec::new();
        for _ in 0..1 + rng.below(4) {
            text.extend_from_slice(rng.pick(&pieces).as_bytes());
        }
        if rng.chance(10) {
            text = "x".repeat(60 + rng.below(10)).into_bytes();
        }
        if rng.chance(40) {
            mutate(rng, &mut text);
        }
        let Ok(name) = core::str::from_utf8(&text) else {
            continue;
        };
        let valid = scope::valid_profile(name);
        if valid != oracle_profile(&text) {
            return Err(format!("profile name disagrees with oracle {}: {:?}", i, name));
        }
        let target = Target::new(Kind::User, Some("/state"), name, None);
        if target.is_ok() != valid {
            return Err(format!("Target accepts an invalid profile {}: {:?}", i, name));
        }
        if valid {
            *accepted += 1;
            let t = target.map_err(|e| format!("{:?}", e))?;
            if t.shown_profile() != format!("/state/profiles/{}", name) || t.bin.is_some() {
                return Err(format!("profile path {}: {:?}", i, t));
            }
        }
        // HOME-derived user paths: absolute HOME with a non-slash component.
        let home_text = format!("{}{}", if rng.chance(80) { "/" } else { "" }, name);
        let user = Target::new(Kind::User, None, "default", Some(&home_text));
        let home_ok = home_text.starts_with('/') && home_text.bytes().any(|b| b != b'/');
        match user {
            Ok(t) => {
                let base = scope::normal(&home_text);
                if !home_ok
                    || t.state != format!("{}/.local/share/spam", base)
                    || t.bin != Some(format!("{}/.local/bin", base))
                {
                    return Err(format!("home paths {}: {:?}", i, home_text));
                }
            }
            Err(_) if home_ok => return Err(format!("valid HOME refused {}: {:?}", i, home_text)),
            Err(_) => {}
        }
    }
    Ok(())
}

const UNIVERSE: [&str; 6] = ["a", "b", "c", "d", "e", "f"];

/// Independent oracle and applied-state check for `links::decide` (D-093
/// answers a and b, item 2): random created (L) and pending (P) names, the
/// names the active (C) and resulting (D) generations provide, and what
/// occupies each name.
pub(super) fn link_plans(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let mut record = links::Record::default();
        let (mut current, mut desired) = (BTreeSet::new(), BTreeSet::new());
        let mut observed = BTreeMap::new();
        for name in UNIVERSE {
            let n = name.to_string();
            match rng.below(5) {
                0 | 1 => {
                    record.links.insert(n.clone());
                }
                2 => {
                    record.pending.insert(n.clone());
                }
                _ => {}
            }
            if rng.chance(45) {
                current.insert(n.clone());
            }
            if rng.chance(45) {
                desired.insert(n.clone());
            }
            let entry = match rng.below(10) {
                0..=3 => Entry::Missing,
                4..=7 => Entry::Ours,
                _ => Entry::Other,
            };
            if entry != Entry::Missing || rng.chance(50) {
                observed.insert(n, entry);
            }
        }
        let got = links::decide(&record, &current, &desired, &observed);
        let look = |n: &String| observed.get(n).copied().unwrap_or(Entry::Missing);
        // Refused exactly when a name D newly provides (not in C) is occupied by
        // a foreign entry; the smallest such name is named.
        let first = desired
            .iter()
            .filter(|n| !current.contains(*n) && look(n) == Entry::Other)
            .min();
        let plan = match (first, got) {
            (Some(n), Err(links::Refusal::Foreign(m))) if *n == m => continue,
            (None, Ok(plan)) => plan,
            (_, got) => return Err(format!("link decision disagrees with oracle {}: {:?}", i, got)),
        };
        *accepted += 1;
        let intent = plan.intent(&current);
        let result = plan.result();
        // Model: apply the removals and additions to the directory.
        let mut model = observed.clone();
        for n in &plan.remove {
            if model.remove(n) != Some(Entry::Ours) {
                return Err(format!("removed an entry that is not SPAM's {}", i));
            }
        }
        for n in &plan.add {
            if model.insert(n.clone(), Entry::Ours).is_some_and(|e| e != Entry::Missing) {
                return Err(format!("replaced an existing entry {}", i));
            }
        }
        for name in UNIVERSE {
            let n = name.to_string();
            let (before, after) = (look(&n), model.get(&n).copied().unwrap_or(Entry::Missing));
            let held = record.links.contains(&n)
                || (record.pending.contains(&n) && current.contains(&n) && before == Entry::Ours);
            // A foreign entry is never touched, recorded or reported as SPAM's.
            if before == Entry::Other {
                if after != Entry::Other || result.links.contains(&n) || intent.links.contains(&n) || intent.pending.contains(&n) {
                    return Err(format!("touched or recorded a foreign entry {} at {}", i, n));
                }
                let released = plan.release.iter().find(|(m, _)| *m == n).map(|(_, why)| *why);
                let expected = if record.links.contains(&n) {
                    Some(links::Release::Replaced)
                } else if record.pending.contains(&n) {
                    Some(links::Release::Occupied)
                } else {
                    None
                };
                if released != expected || plan.occupied.contains(&n) != desired.contains(&n) {
                    return Err(format!("release or occupied report {} at {}", i, n));
                }
                continue;
            }
            // Every desired name is SPAM's link afterwards and recorded.
            if desired.contains(&n) {
                if after != Entry::Ours || !result.links.contains(&n) {
                    return Err(format!("desired name not linked and recorded {} at {}", i, n));
                }
            } else if result.links.contains(&n) {
                return Err(format!("recorded an unwanted name {} at {}", i, n));
            }
            // SPAM's own unwanted links are removed; other unwanted links stay.
            if !desired.contains(&n) && before == Entry::Ours && (after == Entry::Ours) == held {
                return Err(format!("unwanted link handling {} at {}", i, n));
            }
            // Write-ahead: every link SPAM has or creates is in the intent.
            let has = (before == Entry::Ours && held) || plan.add.contains(&n);
            if has && !intent.links.contains(&n) && !intent.pending.contains(&n) {
                return Err(format!("intent misses a SPAM link {} at {}", i, n));
            }
            // A link SPAM did not create is recorded as created before the
            // commit only when the active generation already provides it.
            if before == Entry::Ours && !held && intent.links.contains(&n) && !current.contains(&n) {
                return Err(format!("adopted ahead of the commit {} at {}", i, n));
            }
        }
        if !intent.links.is_disjoint(&intent.pending) || !result.pending.is_empty() {
            return Err(format!("record shape {}", i));
        }
    }
    Ok(())
}

/// The link record codec: everything `encode_record` produces is accepted by
/// `parse_record` and yields the same record (property, item 3), encode
/// refuses exactly what the reader's limits would refuse, and mutated bytes
/// are never accepted with an invalid name or for another directory.
pub(super) fn records(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let pool = ["a", "b.c", "prog", "x-y", "z_1", "é", "..", "a/b", "", "\u{1}", "long"];
    let directory = "/h/.local/bin";
    for i in 0..count {
        let mut record = links::Record::default();
        // Mostly small records; sometimes close to or over the limits.
        let (n, width) = match rng.below(6000) {
            0 => (links::MAX_LINKS - 2 + rng.below(4), 4 + rng.below(8)),
            1 => (3900 + rng.below(300), 200 + rng.below(56)),
            _ => (rng.below(6), 0),
        };
        // Long names: a fixed prefix and a 4-digit number (cheap to build).
        let base = "n".repeat(width.saturating_sub(4));
        for k in 0..n {
            let name = if width == 0 {
                rng.pick(&pool).to_string()
            } else {
                let mut name = base.clone();
                name.push_str(&(1000 + k).to_string());
                name
            };
            if rng.chance(70) {
                if !record.pending.contains(&name) {
                    record.links.insert(name);
                }
            } else if !record.links.contains(&name) {
                record.pending.insert(name);
            }
        }
        let valid = record.links.iter().chain(&record.pending).all(|n| links::valid_name(n));
        match links::encode_record(directory, &record) {
            Ok(bytes) => {
                if bytes.len() > links::MAX_RECORD || record.links.len() + record.pending.len() > links::MAX_LINKS {
                    return Err(format!("encoded past the limits {}", i));
                }
                let back = links::parse_record(&bytes, directory);
                match back {
                    Ok(r) if r == record => *accepted += 1,
                    Ok(_) => return Err(format!("record round trip {}", i)),
                    Err(_) if !valid => {}
                    Err(e) => return Err(format!("written record refused {}: {:?}", i, e)),
                }
                if valid && links::parse_record(&bytes, "/elsewhere").is_ok() {
                    return Err(format!("record accepted for another directory {}", i));
                }
                if n > 64 {
                    // Large records only check the limits and the round trip.
                    continue;
                }
                let mut mutated = bytes.clone();
                mutate(rng, &mut mutated);
                let first = links::parse_record(&mutated, directory);
                if format!("{:?}", first) != format!("{:?}", links::parse_record(&mutated, directory)) {
                    return Err(format!("record nondeterminism {}", i));
                }
                if let Ok(r) = first {
                    if !r.links.iter().chain(&r.pending).all(|n| links::valid_name(n))
                        || !r.links.is_disjoint(&r.pending)
                        || r.links.len() + r.pending.len() > links::MAX_LINKS
                    {
                        return Err(format!("mutated record accepted an invalid record {}", i));
                    }
                }
            }
            Err(spam::fs::Error::Links(m)) if m == links::TOO_MANY => {
                // Refused only past a limit.
                let names = record.links.len() + record.pending.len();
                let estimate: usize = record.links.iter().chain(&record.pending).map(|n| n.len() + 3).sum();
                if names <= links::MAX_LINKS && estimate + 80 < links::MAX_RECORD {
                    return Err(format!("record refused within the limits {}", i));
                }
            }
            Err(e) => return Err(format!("unexpected encode error {}: {:?}", i, e)),
        }
    }
    Ok(())
}
