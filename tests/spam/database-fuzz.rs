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
        strict: Default::default(),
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
/// Finds the command token as `cli::parse` does: the first token that is not
/// an option or an option's value, with `--` ending option parsing and
/// `--help`/`--version` ending the parse. Also whether `--profile` is set.
fn command_and_profile<'a>(args: &[&'a [u8]]) -> (Option<&'a [u8]>, bool) {
    const VALUE_OPTIONS: &[&[u8]] = &[
        b"--root",
        b"--key",
        b"--profile",
        b"--with",
        b"--sign-key",
        b"--output",
        b"--option",
        b"--time-limit",
        b"--root-sha256",
        b"--mirror",
        b"--ca",
    ];
    let mut command = None;
    let mut profile = false;
    let mut positional = false;
    let mut i = 1;
    while i < args.len() {
        let word = args[i];
        i += 1;
        if !positional && word == b"--" {
            positional = true;
            continue;
        }
        if !positional && word.first() == Some(&b'-') {
            if word == b"--help" || word == b"--version" {
                return (None, false);
            }
            if word == b"--profile" {
                profile = true;
            }
            if VALUE_OPTIONS.contains(&word) {
                i += 1;
            }
            continue;
        }
        if command.is_none() && !word.is_empty() {
            command = Some(word);
            if positional {
                break;
            }
        }
    }
    (command, profile)
}

pub(super) fn arguments(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for (line, ok) in [
        ("spam --yes cache clean --profile work", false),
        ("spam --profile work cache clean", false),
        ("spam cache --profile work clean", false),
        ("spam --yes cache clean", true),
    ] {
        let args: Vec<&[u8]> = line.split(' ').map(str::as_bytes).collect();
        if spam::cli::validate_arguments(&args).is_ok() != ok {
            return Err(format!("unexpected cache argument result: {}", line));
        }
    }
    // The scanner must find the command after leading options and after an
    // option's value, and only count --profile before `--` (#200).
    if command_and_profile(&[b"spam", b"--yes", b"cache", b"clean", b"--profile", b"work"])
        != (Some(&b"cache"[..]), true)
        || command_and_profile(&[b"spam", b"", b"cache", b"--profile", b"work"]) != (Some(&b"cache"[..]), true)
        || command_and_profile(&[b"spam", b"--root", b"cache", b"list", b"--profile", b"work"])
            != (Some(&b"list"[..]), true)
        || command_and_profile(&[b"spam", b"--profile", b"cache", b"clean"]) != (Some(&b"clean"[..]), true)
        || command_and_profile(&[b"spam", b"--", b"cache", b"clean"]) != (Some(&b"cache"[..]), false)
    {
        return Err(String::from("argument scanner self-check failed"));
    }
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
        b"history",
        b"transaction",
        b"list",
        b"rollback",
        b"clean",
        b"g-0123456789abcdef0123456789abcdef",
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
            let (command, profile) = command_and_profile(&refs);
            if command == Some(&b"cache"[..]) && profile {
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

/// Stage 8 #12 part 1 (D-131): generated `previous.json` history records. The
/// parser never panics; a record it accepts names a well-formed generation (or
/// none) and SPAM's own encoding of that answer parses back to it.
pub(super) fn previous(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    use spam::history::{encode_previous, parse_previous};
    let id = "g-0123456789abcdef0123456789abcdef";
    let bases = [
        encode_previous(None),
        encode_previous(Some(id)),
        format!(" {{ \"previous\" : \"{}\" , \"format\" : 1 }}", id).into_bytes(),
    ];
    for i in 0..count {
        let mut bytes = bases[rng.below(bases.len())].clone();
        if i % 4 != 0 {
            mutate(rng, &mut bytes);
        }
        let first = parse_previous(&bytes);
        let again = parse_previous(&bytes);
        if format!("{:?}", first) != format!("{:?}", again) {
            return Err(format!("history record nondeterminism {}", i));
        }
        if let Ok(answer) = first {
            *accepted += 1;
            if answer.as_deref().is_some_and(|g| !database::generation(g)) {
                return Err(format!("history record with a malformed generation accepted {}", i));
            }
            if bytes.len() > spam::history::MAX_PREVIOUS {
                return Err(format!("oversized history record accepted {}", i));
            }
            if parse_previous(&encode_previous(answer.as_deref())).ok() != Some(answer) {
                return Err(format!("history record round trip {}", i));
            }
        }
    }
    Ok(())
}
