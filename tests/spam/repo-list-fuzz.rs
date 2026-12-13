//! Stage 8 #9 part 2 (D-114): generated inputs for the repository list file
//! (`STATE/repositories/list.json`), its result codes and the repository
//! command lines. Every accepted list must re-encode to exactly its own bytes
//! and keep the list's invariants; every accepted code must be canonical; every
//! accepted command line must keep the repository options' rules.
//!
//! Stage 8 #13 part 6 (D-120): entries carry `ca` (the stored CA file of an
//! `https://` repository): generated valid, missing, on the wrong kind of
//! repository, shared, or hostile (paths, bad names and digests, wrong shapes),
//! also in hand-written format 3 files.
use super::{mutate, Rng};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use spam::{
    json::{self, Json},
    repo_config::{self, Ca, Entry, List, Retained},
    repo_metadata,
};

const NAMES: &[&str] = &["main", "extra", "r1", "R.2", "a-b_c+d", "-bad", "", ".hidden", "x y", "main"];
const URLS: &[&str] = &["/srv/repo", "/srv//repo", "/srv/repo/", "relative", "http://h/p", "https://h/p", "/a/../b", "/", "/srv/re\u{1}po",
    // Stage 8 #10 part 2 (D-118): HTTP repositories, stored and not.
    "http://h/p/", "http://H:80/p", "http://h:8080/q", "http://h/p?x", "http://h", "http://h/",
    // D-120: HTTPS repositories, stored and not.
    "https://h/p", "https://h:8443/q", "https://H:443/p", "https://h/", "HTTPS://h/p"];
/// D-120: stored CA file names, valid and not (a path, a state name, upper case).
const CA_FILES: &[&str] = &["c-0123456789abcdef0123456789abcdef", "c-fedcba9876543210fedcba9876543210",
    "c-00000000000000000000000000000000", "c-../../etc/passwd", "s-0123456789abcdef0123456789abcdef",
    "c-0123456789ABCDEF0123456789abcdef", "c-0", ""];
/// D-118: mirrors, valid and not (local, https://, the URL itself, duplicates).
const MIRRORS: &[&str] = &["http://m/p", "http://m2:81/r", "/srv/m", "https://m/p", "http://h/p", "http://m/p/",
    "https://m2:8443/r", "https://h/p"];
const RESULTS: &[&str] = &["ok", "expired:targets", "signature:timestamp", "transport:root:not-found", "transport:snapshot:io-5", "no-metadata", "clock", "package", "bogus", "rollback:snapshot", "io-5"];

fn entry(rng: &mut Rng, i: usize) -> Entry {
    let mut root = [0u8; 32];
    for b in root.iter_mut() {
        *b = rng.next() as u8;
    }
    Entry {
        name: if rng.chance(96) { format!("repo{}", i) } else { rng.pick(NAMES).to_string() },
        url: if rng.chance(96) { format!("/srv/r{}", rng.below(4)) } else { rng.pick(URLS).to_string() },
        mirrors: if rng.chance(30) {
            (0..1 + rng.below(3)).map(|_| rng.pick(MIRRORS).to_string()).collect()
        } else {
            Vec::new()
        },
        ca: None,
        root_sha256: root,
        state_sha256: [root[0] ^ 0xa5; 32],
        state: if rng.chance(98) { format!("s-{:032x}", rng.next() as u128 | ((i as u128) << 64)) } else { "s-bad".to_string() },
        checked: rng.next() >> rng.below(64),
        result: if rng.chance(60) { "ok".to_string() } else { rng.pick(RESULTS).to_string() },
    }
}

/// A `ca` for an entry: usually right for its URL, sometimes missing or on the
/// wrong kind of repository, with names that may be shared or invalid.
fn ca(rng: &mut Rng, url: &str) -> Option<Ca> {
    let wanted = repo_config::is_https(url);
    let give = if wanted { rng.chance(90) } else { rng.chance(5) };
    give.then(|| Ca {
        file: if rng.chance(85) {
            format!("c-{:032x}", rng.next() as u128 | ((rng.below(3) as u128) << 64))
        } else {
            rng.pick(CA_FILES).to_string()
        },
        sha256: [rng.next() as u8; 32],
    })
}

/// A retained state: often one that collides with a configured entry (same name
/// and root, or the same state file), which the list must refuse.
fn retained(rng: &mut Rng, entries: &[Entry], i: usize) -> Retained {
    let base = if entries.is_empty() || rng.chance(70) { None } else { Some(&entries[rng.below(entries.len())]) };
    let mut root = [0u8; 32];
    for b in root.iter_mut() {
        *b = rng.next() as u8;
    }
    Retained {
        name: match base {
            Some(e) if rng.chance(70) => e.name.clone(),
            _ if rng.chance(95) => format!("gone{}", i),
            _ => rng.pick(NAMES).to_string(),
        },
        root_sha256: match base {
            Some(e) if rng.chance(30) => e.root_sha256,
            _ => root,
        },
        state: match base {
            Some(e) if rng.chance(20) => e.state.clone(),
            _ if rng.chance(98) => format!("s-{:032x}", rng.next() as u128 | (((i + 64) as u128) << 64)),
            _ => "s-0".to_string(),
        },
        state_sha256: [root[1] ^ 0x5a; 32],
    }
}

fn retained_json(r: &Retained) -> Json {
    Json::Object(
        [
            ("name", Json::String(r.name.clone())),
            ("root_sha256", Json::String(repo_metadata::hex(&r.root_sha256))),
            ("state", Json::String(r.state.clone())),
            ("state_sha256", Json::String(repo_metadata::hex(&r.state_sha256))),
        ]
        .into_iter()
        .map(|(k, v)| (k.to_string(), v))
        .collect(),
    )
}

fn invariants(list: &List) -> Result<(), String> {
    if list.retained.len() > repo_config::MAX_RETAINED {
        return Err("more than 16 retained states accepted".to_string());
    }
    for (i, r) in list.retained.iter().enumerate() {
        if !repo_metadata::valid_name(&r.name) || !repo_config::valid_state(&r.state) {
            return Err(format!("invalid retained state accepted: {:?}", r));
        }
        if list.entries.iter().any(|e| e.state == r.state || (e.name == r.name && e.root_sha256 == r.root_sha256))
            || list.retained[..i].iter().any(|o| o.state == r.state || (o.name == r.name && o.root_sha256 == r.root_sha256))
        {
            return Err("a retained state colliding with another entry accepted".to_string());
        }
    }
    if list.entries.len() > repo_config::MAX_REPOSITORIES {
        return Err("more than 16 repositories accepted".to_string());
    }
    for (i, e) in list.entries.iter().enumerate() {
        if !repo_metadata::valid_name(&e.name)
            || repo_config::location(&e.url).ok().as_deref() != Some(e.url.as_str())
            || repo_config::mirrors(&e.url, &e.mirrors).as_ref() != Ok(&e.mirrors)
            || !repo_config::valid_state(&e.state)
            || (e.result != repo_config::OK && repo_config::parse_code(&e.result).is_none())
            || repo_config::is_https(&e.url) != e.ca.is_some()
            || e.ca.as_ref().is_some_and(|c| !repo_config::valid_ca(&c.file))
            || e.mirrors.iter().any(|m| repo_config::is_https(m) != repo_config::is_https(&e.url))
        {
            return Err(format!("invalid entry accepted: {:?}", e));
        }
        if list.entries[..i].iter().any(|o| o.name == e.name || o.state == e.state) {
            return Err("duplicate name or state accepted".to_string());
        }
        if e.ca.is_some() && list.entries[..i].iter().any(|o| o.ca.as_ref().map(|c| &c.file) == e.ca.as_ref().map(|c| &c.file)) {
            return Err("a CA file shared by two entries accepted".to_string());
        }
    }
    Ok(())
}

/// Generated lists, valid or not, then mutated bytes, truncations and edits.
pub(super) fn lists(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let n = if rng.chance(5) { 16 + rng.below(2) } else { rng.below(6) };
        let entries: Vec<Entry> = (0..n)
            .map(|k| {
                let mut e = entry(rng, k);
                e.ca = ca(rng, &e.url);
                e
            })
            .collect();
        let kept = if rng.chance(5) { 16 + rng.below(2) } else { rng.below(4) };
        let retained = (0..kept).map(|k| self::retained(rng, &entries, k)).collect();
        let list = List { entries, retained };
        let mut bytes = match list.encode() {
            Ok(b) => {
                if List::parse(&b).as_ref() != Ok(&list) {
                    return Err(format!("encoded list does not read back {}", i));
                }
                b
            }
            Err(_) => {
                invariants(&list).err().ok_or_else(|| format!("valid list not encoded {}", i))?;
                // Write it anyway, as hostile input (format 1 has no retained states).
                let old = rng.chance(20);
                let remote = !old && rng.chance(50);
                let hostile_ca = |rng: &mut Rng, e: &Entry| -> Json {
                    match (rng.below(8), &e.ca) {
                        (0, _) => Json::String("/etc/ssl/certs/ca.pem".to_string()),
                        (1, _) => Json::Bool(true),
                        (2, _) => Json::Object(
                            [("file".to_string(), Json::String(rng.pick(CA_FILES).to_string()))].into_iter().collect(),
                        ),
                        (3, _) => Json::Object(
                            [
                                ("file".to_string(), Json::String(rng.pick(CA_FILES).to_string())),
                                ("sha256".to_string(), Json::String("ab".repeat(rng.below(40)))),
                            ]
                            .into_iter()
                            .collect(),
                        ),
                        (_, Some(c)) => Json::Object(
                            [
                                ("file".to_string(), Json::String(c.file.clone())),
                                ("sha256".to_string(), Json::String(repo_metadata::hex(&c.sha256))),
                            ]
                            .into_iter()
                            .collect(),
                        ),
                        (_, None) => Json::Null,
                    }
                };
                let cas: Vec<Json> = list.entries.iter().map(|e| hostile_ca(rng, e)).collect();
                let mut value = Json::Object(
                    [
                        ("format".to_string(), Json::from_u64(if old { 1 } else if remote { 3 } else { 2 })),
                        (
                            if old { "x-retained" } else { "retained" }.to_string(),
                            Json::Array(list.retained.iter().map(retained_json).collect()),
                        ),
                        (
                            "repositories".to_string(),
                            Json::Array(
                                list.entries
                                    .iter()
                                    .zip(cas)
                                    .map(|(e, ca)| {
                                        let mut fields = alloc::vec![
                                            ("name", Json::String(e.name.clone())),
                                            ("url", Json::String(e.url.clone())),
                                            ("root_sha256", Json::String(repo_metadata::hex(&e.root_sha256))),
                                            ("state", Json::String(e.state.clone())),
                                            ("state_sha256", Json::String(repo_metadata::hex(&e.state_sha256))),
                                            ("checked", Json::from_u64(e.checked)),
                                            ("result", Json::String(e.result.clone())),
                                        ];
                                        if remote {
                                            fields.push((
                                                "mirrors",
                                                Json::Array(e.mirrors.iter().map(|m| Json::String(m.clone())).collect()),
                                            ));
                                            fields.push(("ca", ca));
                                        }
                                        Json::Object(fields.into_iter().map(|(k, v)| (k.to_string(), v)).collect())
                                    })
                                    .collect(),
                            ),
                        ),
                    ]
                    .into_iter()
                    .collect(),
                );
                if let Json::Object(top) = &mut value {
                    top.remove("x-retained");
                }
                json::to_string(&value).into_bytes()
            }
        };
        match i % 4 {
            0 => {}
            1 => mutate(rng, &mut bytes),
            2 => bytes.truncate(rng.below(bytes.len() + 1)),
            _ => {
                if let Ok(mut value) = json::parse(&bytes) {
                    if let Json::Object(top) = &mut value {
                        let field = match rng.below(5) {
                            0 => Json::Null,
                            1 => Json::from_u64(rng.next()),
                            2 => Json::String("/srv/x".to_string()),
                            3 => Json::Array(Vec::new()),
                            _ => Json::String("s-00000000000000000000000000000000".to_string()),
                        };
                        if rng.chance(30) {
                            let key = ["format", "repositories", "retained", "extra"][rng.below(4)];
                            // Formats 1, 2 and 3 as often as any other value; 3 never
                            // reads (owners' answer 175.b: format 2 only).
                            let field = if key == "format" && rng.chance(50) {
                                Json::from_u64(1 + rng.below(3) as u64)
                            } else {
                                field
                            };
                            if rng.chance(20) {
                                top.remove(key);
                            } else {
                                top.insert(key.to_string(), field);
                            }
                        } else if rng.chance(30) {
                            if let Some(Json::Array(items)) = top.get_mut("retained") {
                                if let Some(Json::Object(r)) = items.first_mut() {
                                    let key = ["name", "root_sha256", "state", "state_sha256", "x"][rng.below(5)];
                                    if rng.chance(20) {
                                        r.remove(key);
                                    } else {
                                        r.insert(key.to_string(), field);
                                    }
                                }
                            }
                        } else if let Some(Json::Array(items)) = top.get_mut("repositories") {
                            if let Some(Json::Object(e)) = items.first_mut() {
                                let key = ["name", "url", "root_sha256", "state", "state_sha256", "checked", "result", "x", "mirrors", "ca"][rng.below(10)];
                                if rng.chance(20) {
                                    e.remove(key);
                                } else {
                                    e.insert(key.to_string(), field);
                                }
                            }
                        }
                    }
                    bytes = json::to_string(&value).into_bytes();
                }
            }
        }
        let first = List::parse(&bytes);
        if first != List::parse(&bytes) {
            return Err(format!("list parse nondeterminism {}", i));
        }
        if let Ok(parsed) = first {
            *accepted += 1;
            let format = json::parse(&bytes).ok().and_then(|v| v.get("format").and_then(Json::as_u64));
            if format != Some(repo_config::FORMAT) && format != Some(repo_config::FORMAT_1) {
                return Err(format!("a list of format {:?} accepted {}", format, i));
            }
            invariants(&parsed).map_err(|e| format!("{} ({})", e, i))?;
            let again = parsed.encode().map_err(|e| format!("accepted list not re-encoded {}: {}", i, e))?;
            if List::parse(&again).as_ref() != Ok(&parsed) {
                return Err(format!("accepted list round trip {}", i));
            }
        }
    }
    Ok(())
}

/// Codes built from code fragments: an accepted code is exactly `code` of its error.
pub(super) fn codes(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    const PARTS: &[&str] = &[
        "malformed", "signature", "repository", "version", "rollback", "binding", "expired", "missing",
        "transport", "package-transport", "root", "timestamp", "snapshot", "targets", "not-found",
        "too-large", "refused", "io-", "io-5", "io-0", "4095", "clock", "anchor", ":", ":", ":", "-", "x",
    ];
    for i in 0..count {
        let mut text = String::new();
        for _ in 0..1 + rng.below(5) {
            text.push_str(rng.pick(PARTS));
        }
        if rng.chance(10) {
            let mut b = text.clone().into_bytes();
            mutate(rng, &mut b);
            text = String::from_utf8_lossy(&b).to_string();
        }
        if let Some(e) = repo_config::parse_code(&text) {
            *accepted += 1;
            if repo_config::code(e) != text {
                return Err(format!("non-canonical code accepted {}: {:?}", i, text));
            }
        }
    }
    Ok(())
}

/// Repository command lines: an accepted line keeps the option rules.
pub(super) fn arguments(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    const HEX: &str = "4c56500bca5d84bae950eaedb71cf02ef8e438cda2a58e8d665fb027ab82858e";
    let tokens: &[&[u8]] = &[
        b"repo", b"add", b"list", b"remove", b"update", b"search", b"info", b"install", b"main",
        b"/srv/repo", b"http://h/p", b"https://h/p", b"relative/dir", b"--root-sha256", HEX.as_bytes(),
        b"4C56", b"--profile", b"work", b"--dry-run", b"--json", b"--system", b"--user", b"--root",
        b"/tmp/state", b"--key", b"key.pub", b"hello", b"hello@1", b"", b"--", b"-bad", b"--with",
        // D-118: mirrors.
        b"--mirror", b"http://m/r", b"http://h/p/",
        b"--forget",
        // D-134: outdated and upgrade [NAME].
        b"upgrade", b"outdated", b"--with-optional", b"--yes",
        // D-135: lock, unlock, export FILE, import FILE.
        b"lock", b"unlock", b"export", b"import", b"list.txt",
    ];
    for i in 0..count {
        let mut args: Vec<Vec<u8>> = alloc::vec![b"spam".to_vec()];
        if rng.chance(70) {
            args.push(b"repo".to_vec());
        }
        for _ in 0..1 + rng.below(8) {
            let mut token = rng.pick(tokens).to_vec();
            if rng.chance(10) {
                mutate(rng, &mut token);
            }
            args.push(token);
        }
        let refs: Vec<&[u8]> = args.iter().map(Vec::as_slice).collect();
        let first = spam::cli::validate_arguments(&refs);
        if first != spam::cli::validate_arguments(&refs) {
            return Err(format!("argument parse nondeterminism {}", i));
        }
        if first.is_err() {
            continue;
        }
        *accepted += 1;
        let end = refs.iter().position(|a| *a == b"--" || *a == b"--help" || *a == b"--version").unwrap_or(refs.len());
        if refs[end..].first().is_some_and(|a| *a != b"--") {
            continue;
        }
        let mut words: Vec<&[u8]> = Vec::new();
        let mut k = 1;
        while k < refs.len() {
            let a = refs[k];
            if k >= end {
                if a != b"--" {
                    words.push(a);
                }
            } else if matches!(a, b"--root" | b"--key" | b"--profile" | b"--with" | b"--root-sha256" | b"--mirror") {
                k += 1;
            } else if !a.starts_with(b"-") {
                words.push(a);
            }
            k += 1;
        }
        let options = &refs[..end];
        let command = words.first().copied().unwrap_or(b"");
        let add = command == b"repo" && words.get(1).copied() == Some(b"add");
        let has = |o: &[u8]| options.contains(&o);
        if has(b"--root-sha256") && !add {
            return Err(format!("--root-sha256 accepted without repo add {}", i));
        }
        if has(b"--mirror") && !add {
            return Err(format!("--mirror accepted without repo add {}", i));
        }
        if add {
            let digest = options
                .windows(2)
                .find(|p| p[0] == b"--root-sha256")
                .and_then(|p| core::str::from_utf8(p[1]).ok())
                .and_then(repo_config::digest);
            if digest.is_none() {
                return Err(format!("repo add accepted without a valid --root-sha256 {}", i));
            }
            let url = words.get(3).and_then(|u| core::str::from_utf8(u).ok()).unwrap_or("");
            let Ok(stored) = repo_config::location(url) else {
                return Err(format!("repo add accepted with a refused URL {}: {:?}", i, url));
            };
            let given: Vec<String> = options
                .windows(2)
                .filter(|p| p[0] == b"--mirror")
                .filter_map(|p| core::str::from_utf8(p[1]).ok().map(str::to_string))
                .collect();
            if repo_config::mirrors(&stored, &given).is_err() {
                return Err(format!("repo add accepted with refused mirrors {}: {:?}", i, given));
            }
        }
        let remove = command == b"repo" && words.get(1).copied() == Some(b"remove");
        if has(b"--forget") && !remove {
            return Err(format!("--forget accepted without repo remove {}", i));
        }
        if matches!(command, b"repo" | b"update" | b"search") && (has(b"--profile") || has(b"--dry-run")) {
            return Err(format!("--profile or --dry-run accepted for a repository command {}", i));
        }
        // D-134: outdated takes no operand and changes nothing; upgrade takes at
        // most one NAME without @VERSION and none of install's options.
        if command == b"outdated" && (words.len() != 1 || has(b"--dry-run")) {
            return Err(format!("outdated accepted with an operand or --dry-run {}", i));
        }
        if command == b"upgrade" {
            if words.len() > 2 || words.get(1).is_some_and(|w| w.contains(&b'@')) {
                return Err(format!("upgrade accepted with more than one NAME or NAME@VERSION {}", i));
            }
            if has(b"--with") || has(b"--key") || has(b"--with-optional") || has(b"--forget") {
                return Err(format!("upgrade accepted an install or repository option {}", i));
            }
        }
        // D-135: lock and unlock take no operand; export and import exactly one
        // FILE; export changes no state (no --dry-run); none takes install's
        // or the repository commands' options.
        if matches!(command, b"lock" | b"unlock") && words.len() != 1 {
            return Err(format!("{} accepted with an operand {}", String::from_utf8_lossy(command), i));
        }
        if matches!(command, b"export" | b"import") && words.len() != 2 {
            return Err(format!("{} accepted without exactly one FILE {}", String::from_utf8_lossy(command), i));
        }
        if command == b"export" && has(b"--dry-run") {
            return Err(format!("export accepted --dry-run {}", i));
        }
        if matches!(command, b"lock" | b"unlock" | b"export" | b"import")
            && (has(b"--with") || has(b"--key") || has(b"--with-optional") || has(b"--forget") || has(b"--mirror"))
        {
            return Err(format!("{} accepted an install or repository option {}", String::from_utf8_lossy(command), i));
        }
    }
    Ok(())
}
