//! Stage 8 #8 (D-093) generated inputs: profile names and HOME-derived paths,
//! link planning against an independently written set-based oracle with an
//! applied-state check, and the link record parser.
use super::{mutate, Rng};
use alloc::{
    collections::{BTreeMap, BTreeSet},
    format,
    string::{String, ToString},
    vec::Vec,
};
use spam::{
    links::{self, Entry, Refusal},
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

pub(super) fn link_plans(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let mut recorded = BTreeSet::new();
        let mut desired = BTreeSet::new();
        let mut observed = BTreeMap::new();
        for name in UNIVERSE {
            if rng.chance(40) {
                recorded.insert(name.to_string());
            }
            if rng.chance(40) {
                desired.insert(name.to_string());
            }
            // Mostly consistent states, sometimes foreign or tampered entries,
            // and entries outside recorded ∪ desired that must be ignored.
            let entry = match rng.below(10) {
                0..=3 => Entry::Missing,
                4..=7 => Entry::Ours,
                _ => Entry::Other,
            };
            if entry != Entry::Missing || rng.chance(50) {
                observed.insert(name.to_string(), entry);
            }
        }
        let got = links::decide(&recorded, &desired, &observed);
        let look = |n: &String| observed.get(n).copied().unwrap_or(Entry::Missing);
        // Oracle: refusals by set formulas, the smallest name first.
        let foreign: BTreeSet<&String> =
            desired.difference(&recorded).filter(|n| look(n) != Entry::Missing).collect();
        let tampered: BTreeSet<&String> = recorded.iter().filter(|n| look(n) == Entry::Other).collect();
        let first = foreign.iter().chain(tampered.iter()).min().copied();
        match (first, &got) {
            (Some(n), Err(r)) => {
                let expected = if foreign.contains(n) {
                    Refusal::Foreign(n.clone())
                } else {
                    Refusal::Tampered(n.clone())
                };
                if *r != expected {
                    return Err(format!("link refusal {}: {:?} != {:?}", i, r, expected));
                }
            }
            (None, Ok(plan)) => {
                *accepted += 1;
                let add: Vec<String> = desired.iter().filter(|n| look(n) == Entry::Missing).cloned().collect();
                let remove: Vec<String> = recorded
                    .difference(&desired)
                    .filter(|n| look(n) == Entry::Ours)
                    .cloned()
                    .collect();
                if plan.add != add || plan.remove != remove {
                    return Err(format!("link plan {}: {:?}", i, plan));
                }
                // Apply the plan to a model directory: every desired name is
                // SPAM's afterwards, nothing recorded-but-unwanted remains, and
                // no entry SPAM does not own was touched.
                let mut model = observed.clone();
                for n in &plan.remove {
                    if model.remove(n) != Some(Entry::Ours) {
                        return Err(format!("removed a non-SPAM entry {}", i));
                    }
                }
                for n in &plan.add {
                    if model.insert(n.clone(), Entry::Ours).is_some_and(|e| e != Entry::Missing) {
                        return Err(format!("replaced an entry {}", i));
                    }
                }
                for n in UNIVERSE {
                    let n = n.to_string();
                    let after = model.get(&n).copied().unwrap_or(Entry::Missing);
                    let before = look(&n);
                    let ok = if desired.contains(&n) {
                        after == Entry::Ours
                    } else if recorded.contains(&n) {
                        after == Entry::Missing
                    } else {
                        after == before
                    };
                    if !ok {
                        return Err(format!("applied plan state {} at {}", i, n));
                    }
                }
                let mut all: Vec<&String> = plan
                    .add
                    .iter()
                    .chain(&plan.remove)
                    .chain(&plan.keep)
                    .chain(&plan.forget)
                    .collect();
                all.sort();
                let union: Vec<&String> = recorded.union(&desired).collect();
                if all != union {
                    return Err(format!("plan does not partition the names {}", i));
                }
            }
            _ => return Err(format!("link decision disagrees with oracle {}: {:?}", i, got)),
        }
    }
    Ok(())
}

pub(super) fn records(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let pool = ["a", "b.c", "prog", "x-y", "z_1", "é", "..", "a/b", "", "\u{1}", "long"];
    for i in 0..count {
        let mut names = BTreeSet::new();
        for _ in 0..rng.below(5) {
            names.insert(rng.pick(&pool).to_string());
        }
        let mut bytes = links::encode_record("/h/.local/bin", &names);
        if rng.chance(50) {
            mutate(rng, &mut bytes);
        }
        let first = links::parse_record(&bytes, "/h/.local/bin");
        if format!("{:?}", first) != format!("{:?}", links::parse_record(&bytes, "/h/.local/bin")) {
            return Err(format!("record nondeterminism {}", i));
        }
        if let Ok(parsed) = first {
            *accepted += 1;
            if !parsed.iter().all(|n| links::valid_name(n)) {
                return Err(format!("record accepted an invalid name {}", i));
            }
            let again = links::parse_record(&links::encode_record("/h/.local/bin", &parsed), "/h/.local/bin");
            if again.ok().as_ref() != Some(&parsed) {
                return Err(format!("record round trip {}", i));
            }
            if links::parse_record(&bytes, "/elsewhere").is_ok() {
                return Err(format!("record accepted for another directory {}", i));
            }
        } else if names.iter().all(|n| links::valid_name(n)) && bytes == links::encode_record("/h/.local/bin", &names) {
            return Err(format!("valid record refused {}", i));
        }
    }
    Ok(())
}
