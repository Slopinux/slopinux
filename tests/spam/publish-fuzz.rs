//! Stage 8 #9 part 3 (D-116): generated inputs for the publisher's own formats
//! (dates, private and public key files, the pending plan, publisher command
//! lines) and an oracle over sequences of publisher operations with injected
//! failures: after every operation, failed or not, a client that keeps its
//! trusted state across the sequence must accept the repository completely and
//! see exactly the old or the new release, and the next publisher command must
//! either finish the interrupted release (`sign`) or refuse cleanly.
use super::publish_fixture::{self as pf, Keys, T};
use super::{mutate, Rng};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use spam::{
    date,
    fs::Error,
    keyfile,
    publish::{self, Plan},
    publish_cli,
    repo_metadata::Role,
    repo_trust::TrustedState,
};

pub fn dates(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for _ in 0..count {
        let value = rng.next() % 253_402_300_800;
        let text = date::format(value);
        if date::parse(&text) != Some(value) {
            return Err(format!("date {} does not read back from {}", value, text));
        }
        let mut bytes = text.into_bytes();
        if rng.chance(80) {
            mutate(rng, &mut bytes);
        }
        let Ok(input) = core::str::from_utf8(&bytes) else { continue };
        if let Some(parsed) = date::parse(input) {
            *accepted += 1;
            if date::format(parsed) != input {
                return Err(format!("date {:?} is accepted but not canonical", input));
            }
        }
    }
    Ok(())
}

pub fn keys(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for _ in 0..count {
        let mut raw = [0u8; 32];
        for b in raw.iter_mut() {
            *b = rng.next() as u8;
        }
        let seed = keyfile::Seed::from_bytes(raw);
        let mut file = [0u8; keyfile::PRIVATE_LENGTH];
        keyfile::format_private(&seed, &mut file);
        let mut input = file.to_vec();
        if rng.chance(85) {
            mutate(rng, &mut input);
        }
        if let Some(back) = keyfile::parse_private(&input) {
            *accepted += 1;
            let mut again = [0u8; keyfile::PRIVATE_LENGTH];
            keyfile::format_private(&back, &mut again);
            if again[..] != input[..] {
                return Err("an accepted private key file is not canonical".to_string());
            }
        }
        let mut public = keyfile::format_public(&seed.public()).into_bytes();
        if rng.chance(85) {
            mutate(rng, &mut public);
        }
        if let Some(key) = keyfile::parse_public(&public) {
            let canonical = keyfile::format_public(&key);
            if public != canonical.as_bytes() && public != canonical.trim_end().as_bytes() {
                return Err("an accepted public key file is not canonical".to_string());
            }
            if keyfile::parse_private(&public).is_some() {
                return Err("a public key file read as a private key".to_string());
            }
        }
        keyfile::wipe(&mut file);
    }
    Ok(())
}

const ROLE_NAMES: &[&str] = &["root", "targets", "snapshot", "timestamp", "keys", ""];

pub fn plans(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for _ in 0..count {
        let roles: Vec<String> = if rng.chance(60) {
            let wanted: Vec<Role> = spam::publish::ORDER.iter().copied().filter(|_| rng.chance(50)).collect();
            publish::closure(&wanted).iter().map(|r| format!("\"{}\"", r.name())).collect()
        } else {
            (0..rng.below(5)).map(|_| format!("\"{}\"", rng.pick(ROLE_NAMES))).collect()
        };
        let base = if rng.chance(30) { "null".to_string() } else { format!("\"{}\"", "ab".repeat(32)) };
        let mut text = format!(
            "{{\"format\":{},\"repository\":\"{}\",\"base\":{},\"root\":{},\"roles\":[{}]}}",
            if rng.chance(95) { 1 } else { rng.below(3) },
            if rng.chance(90) { "main" } else { "-x" },
            base,
            rng.below(4),
            roles.join(",")
        )
        .into_bytes();
        if rng.chance(50) {
            mutate(rng, &mut text);
        }
        if let Some(plan) = Plan::parse(&text) {
            *accepted += 1;
            if Plan::parse(&plan.to_bytes()).as_ref() != Some(&plan) {
                return Err("an accepted plan does not re-encode to itself".to_string());
            }
            if !publish::closed(&plan.roles) || plan.base.is_none() != (plan.root == 0) {
                return Err(format!("an accepted plan breaks an invariant: {:?}", plan));
            }
        }
    }
    Ok(())
}

const WORDS: &[&str] = &[
    "repo", "key", "create", "publish", "sign", "rotate-key", "generate", "/srv/r", "relative", "a.slpkg", "k", "--json", "--verbose",
    "--name", "main", "--role-key", "root=r.pub", "timestamp=t.pub", "snapshot=s.pub", "targets=g.pub", "--threshold", "root=1",
    "targets=2", "--expires", "root=2030-01-01T00:00:00Z", "targets=2030-01-01T00:00:00Z", "snapshot=2030-01-01T00:00:00Z",
    "timestamp=2030-01-01T00:00:00Z", "targets=2030-13-01T00:00:00Z", "--signing-key", "--root-sha256", "--publisher-key", "p.pub",
    "--role", "targets", "root", "--old", "--new", "a.pub", "b.pub", "--user", "--dry-run", "--", "",
];

const TEMPLATES: &[&str] = &[
    "key generate k",
    "repo create /srv/r --name main --role-key root=r.pub --role-key timestamp=t.pub --role-key snapshot=s.pub --role-key targets=g.pub --expires root=2030-01-01T00:00:00Z --expires targets=2030-01-01T00:00:00Z --signing-key k",
    "repo publish /srv/r a.slpkg --root-sha256 HEX --publisher-key p.pub --expires targets=2030-01-01T00:00:00Z --signing-key k",
    "repo sign /srv/r --root-sha256 HEX --expires timestamp=2030-01-01T00:00:00Z --signing-key k",
    "repo rotate-key /srv/r --root-sha256 HEX --role targets --old a.pub --new b.pub --expires root=2030-01-01T00:00:00Z --expires targets=2030-01-01T00:00:00Z --signing-key k",
];

pub fn arguments(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let digest = "ab".repeat(32);
    for _ in 0..count {
        // A valid command line, then a few words replaced, dropped or added.
        let template = rng.pick(TEMPLATES).replace("HEX", &digest);
        let mut words: Vec<String> = template.split(' ').map(ToString::to_string).collect();
        for _ in 0..rng.below(4) {
            let at = rng.below(words.len() + 1);
            match rng.below(3) {
                0 if at < words.len() => {
                    words.remove(at);
                }
                1 if at < words.len() => words[at] = rng.pick(WORDS).to_string(),
                _ => words.insert(at, if rng.chance(10) { digest.clone() } else { rng.pick(WORDS).to_string() }),
            }
        }
        let mut args: Vec<&[u8]> = alloc::vec![b"spam"];
        args.extend(words.iter().map(|w| w.as_bytes()));
        if !publish_cli::wants(&args) {
            continue;
        }
        let Ok(o) = publish_cli::parse(&args) else { continue };
        *accepted += 1;
        let fail = |why: &str| Err(format!("accepted {:?}: {}", words, why));
        if o.command != publish_cli::Command::KeyGenerate && !o.operands.first().is_some_and(|d| d.starts_with('/')) {
            return fail("a relative directory");
        }
        if o.command != publish_cli::Command::KeyGenerate && o.command != publish_cli::Command::Create && o.anchor.is_none() {
            return fail("no --root-sha256");
        }
        match o.command {
            publish_cli::Command::Create if !(o.expires.contains_key(&Role::Root) && o.expires.contains_key(&Role::Targets)) => {
                return fail("create without root and targets dates")
            }
            publish_cli::Command::Publish if !o.expires.contains_key(&Role::Targets) || o.publishers.is_empty() => {
                return fail("publish without a targets date or publisher key")
            }
            publish_cli::Command::Rotate if o.role.is_none() || !o.expires.contains_key(&Role::Root) => return fail("rotate without role or root date"),
            _ => {}
        }
        if words.iter().any(|w| w == "--user" || w == "--dry-run") && !words.iter().any(|w| w == "--") {
            return fail("a state option");
        }
    }
    Ok(())
}

/// The release a sequence expects clients to see.
#[derive(Clone, Debug, PartialEq, Eq)]
struct Model {
    keys: Keys,
    packages: Vec<(String, String)>,
    /// Every entry's name, version and architectures (the oracle of the
    /// targets architecture rule, written here independently of the library).
    entries: Vec<(String, String, Vec<String>)>,
    /// Removed names and versions (`unpublish`, D-130), build metadata stripped.
    removed: Vec<(String, String)>,
    spare: Vec<usize>,
}

/// A version without its build metadata (equal precedence is equal text then,
/// for the versions the sequences use).
fn core(v: &str) -> String {
    v.split('+').next().unwrap_or(v).to_string()
}

enum Op {
    Publish(String, String, Vec<String>),
    Renew(Vec<Role>),
    /// The role, the new key, and whether the old key is lost (not given).
    Rotate(Role, usize, bool),
    /// `unpublish NAME@VERSION` (D-130).
    Unpublish(String, String),
}

fn seeds_for(model: &Model, op: &Op) -> Vec<usize> {
    let key = |r: Role| model.keys.of(r)[0];
    match op {
        Op::Publish(..) | Op::Unpublish(..) => alloc::vec![key(Role::Targets), key(Role::Snapshot), key(Role::Timestamp)],
        Op::Renew(roles) => publish::closure(roles).into_iter().map(key).collect(),
        Op::Rotate(role, new, lost) => {
            let mut s: Vec<usize> =
                publish::closure(&[Role::Root, *role]).into_iter().filter(|r| !(*lost && r == role)).map(key).collect();
            s.push(*new);
            s
        }
    }
}

fn check_client(dir: &str, anchor: &[u8; 32], state: &mut Option<TrustedState>, now: u64, allowed: &[&Model]) -> Result<usize, String> {
    let (next, names) = pf::client(dir, anchor, state.as_ref(), now).map_err(|e| format!("the client refused the repository: {:?}", e))?;
    let keys_now = |m: &Model| {
        spam::publish::ORDER.iter().all(|&r| next.root().keys(r).keys == m.keys.of(r).iter().map(|&i| pf::key(i)).collect::<Vec<_>>())
    };
    let which = allowed
        .iter()
        .position(|m| m.packages == names && keys_now(m))
        .ok_or_else(|| format!("the client sees neither release: {:?}", names))?;
    *state = Some(next);
    Ok(which)
}

/// After every step a client added afresh with the first fingerprint must accept
/// the repository.
fn fresh_client(dir: &str, anchor: &[u8; 32], now: u64, sequence: u64, step: usize) -> Result<(), String> {
    pf::client(dir, anchor, None, now)
        .map(|_| ())
        .map_err(|e| format!("sequence {} step {}: a fresh client refused the repository: {:?}", sequence, step, e))
}

/// Edits the pending release as someone without keys could; returns whether it
/// changed anything.
fn tamper(rng: &mut Rng, top: &spam::fs::Fd) -> bool {
    let Ok(pending) = top.dir("repo/pending") else { return false };
    let files: Vec<String> = pending.children(".").unwrap_or_default().into_iter().filter(|f| f != "plan.json").collect();
    let rewrite = |name: &str, bytes: &[u8]| pending.unlink(name).is_ok() && pending.write_new_mode(name, bytes, 0o644).is_ok();
    match rng.below(4) {
        0 => {
            let Some(mut plan) = pending.read("plan.json", 4096, false).ok().and_then(|b| Plan::parse(&b)) else { return false };
            let wanted: Vec<Role> = spam::publish::ORDER.iter().copied().filter(|_| rng.chance(50)).collect();
            plan.roles = if wanted.is_empty() { alloc::vec![Role::Root] } else { publish::closure(&wanted) };
            rewrite("plan.json", &plan.to_bytes())
        }
        1 if !files.is_empty() => pending.unlink(rng.pick(&files)).is_ok(),
        2 if !files.is_empty() => {
            let name = rng.pick(&files).clone();
            let Ok(mut bytes) = pending.read(&name, 1 << 24, false) else { return false };
            let at = rng.below(bytes.len().max(1));
            if let Some(b) = bytes.get_mut(at) {
                *b ^= 1 << rng.below(8);
            }
            rewrite(&name, &bytes)
        }
        _ => {
            let Some(mut plan) = pending.read("plan.json", 4096, false).ok().and_then(|b| Plan::parse(&b)) else { return false };
            plan.base = Some([rng.below(256) as u8; 32]);
            rewrite("plan.json", &plan.to_bytes())
        }
    }
}

/// The architecture rule as the oracle sees it: an entry's own list must not
/// repeat an architecture or put `any` beside others (`invalid`), and no entry
/// of the same name and version (build metadata ignored) may share an
/// architecture with it, `any` sharing every one (`exists`).
fn verdict(model: &Model, name: &str, version: &str, archs: &[String]) -> Option<&'static str> {
    let any = |list: &[String]| list.iter().any(|a| a == "any");
    let repeated = archs.iter().enumerate().any(|(i, a)| archs[..i].contains(a));
    if repeated || (any(archs) && archs.len() > 1) {
        return Some("invalid");
    }
    if model.removed.iter().any(|(n, v)| n == name && *v == core(version)) {
        return Some("exists");
    }
    let overlaps = model.entries.iter().any(|(n, v, a)| {
        n == name && core(v) == core(version) && (any(a) || any(archs) || a.iter().any(|x| archs.contains(x)))
    });
    overlaps.then_some("exists")
}

/// Sequences of publisher operations with an injected failure at a random
/// checkpoint (0: none); `count` operations in all, six per sequence. spam-fuzz
/// passes a quarter of its count: each operation does real file I/O and up to a
/// dozen signature operations (about 0.04 s under Rosetta), the parsers far less.
/// `rule` counts operations refused as the oracle said (the architecture rule,
/// a removed version published again or removed again);
/// `variants`, committed publishes of a name that already had an entry.
/// `tampered` counts pending releases edited after an interruption;
/// `removals`, committed `unpublish` operations (D-130).
pub fn sequences(rng: &mut Rng, count: u64, accepted: &mut usize, rule: &mut usize, variants: &mut usize, tampered_count: &mut usize, removals: &mut usize) -> Result<(), String> {
    let Some((top, path)) = pf::scratch("publish-sequences") else {
        return Err("scratch directory".to_string());
    };
    let dir = format!("{}/repo", path);
    let mut done = 0u64;
    let mut sequence = 0u64;
    while done < count {
        sequence += 1;
        pf::remove_tree(&top, "repo");
        let mut now = T + 60;
        let mut model = Model { keys: Keys::single(), packages: Vec::new(), entries: Vec::new(), removed: Vec::new(), spare: alloc::vec![1, 2, 6, 8, 9, 10, 11, 13, 14, 15] };
        pf::arm(0);
        let anchor = pf::create(&dir, &model.keys, &[0, 3, 4, 5], now).map_err(|e| format!("create: {:?}", e))?.root_sha256;
        let mut state: Option<TrustedState> = None;
        check_client(&dir, &anchor, &mut state, now, &[&model])?;
        for step in 0..6 {
            done += 1;
            now += 10;
            let op = match rng.below(4) {
                3 if !model.entries.is_empty() && rng.chance(80) => {
                    let (name, version, _) = rng.pick(&model.entries).clone();
                    Op::Unpublish(name, version)
                }
                3 if !model.removed.is_empty() => {
                    let (name, version) = rng.pick(&model.removed).clone();
                    Op::Unpublish(name, version)
                }
                3 => Op::Renew(alloc::vec![Role::Timestamp]),
                0 if model.entries.is_empty() || rng.chance(50) => Op::Publish(format!("p{}-{}", sequence, step), "1.0.0".to_string(), alloc::vec!["x86_64".to_string()]),
                0 => {
                    // A variant of a published name: another architecture, a build
                    // metadata twin, another version, `any`, or an invalid list.
                    let name = rng.pick(&model.entries).0.clone();
                    let version = rng.pick(&["1.0.0", "1.0.0+b1", "1.0.0+b2", "2.0.0"]).to_string();
                    let archs: &[&str] = rng.pick(&[&["x86_64"][..], &["aarch64"], &["riscv64"], &["any"], &["aarch64", "riscv64"], &["any", "x86_64"], &["x86_64", "x86_64"]]);
                    Op::Publish(name, version, archs.iter().map(|a| a.to_string()).collect())
                }
                1 => {
                    let roles: Vec<Role> = spam::publish::ORDER.iter().copied().filter(|_| rng.chance(40)).collect();
                    Op::Renew(if roles.is_empty() { alloc::vec![Role::Timestamp] } else { publish::closure(&roles) })
                }
                _ if model.spare.is_empty() => Op::Renew(alloc::vec![Role::Timestamp]),
                _ => {
                    let at = rng.below(model.spare.len());
                    Op::Rotate(*rng.pick(&spam::publish::ORDER), model.spare.remove(at), rng.chance(40))
                }
            };
            let mut next = model.clone();
            match &op {
                Op::Publish(name, version, archs) => {
                    next.packages.push((name.clone(), version.clone()));
                    next.entries.push((name.clone(), version.clone(), archs.clone()));
                }
                Op::Renew(_) => {}
                Op::Rotate(role, new, _) => next.keys.of_mut(*role)[0] = *new,
                Op::Unpublish(name, version) => {
                    next.packages.retain(|(n, v)| !(n == name && core(v) == core(version)));
                    next.entries.retain(|(n, v, _)| !(n == name && core(v) == core(version)));
                    if !next.removed.contains(&(name.clone(), core(version))) {
                        next.removed.push((name.clone(), core(version)));
                    }
                }
            }
            let fault = if rng.chance(60) { 1 + rng.below(10) } else { 0 };
            pf::arm(fault);
            let seeds = seeds_for(&model, &op);
            // The oracle's verdict on a publish under the architecture rule.
            let refusal = match &op {
                Op::Publish(name, version, archs) => verdict(&model, name, version, archs),
                // Removing a removed version again: nothing matches.
                Op::Unpublish(name, version) if !model.entries.iter().any(|(n, v, _)| n == name && core(v) == core(version)) => Some("not-found"),
                _ => None,
            };
            let result = match &op {
                Op::Publish(name, version, archs) => {
                    let list: Vec<&str> = archs.iter().map(String::as_str).collect();
                    let Some(archive) = pf::archive_for(name, version, "", &list) else {
                        // The package format refuses the list itself: nothing to publish.
                        continue;
                    };
                    pf::publish(&dir, &anchor, &[archive], &[Role::Targets, Role::Snapshot, Role::Timestamp], &seeds, now)
                }
                Op::Renew(roles) => pf::sign(&dir, &anchor, roles, &seeds, now),
                Op::Rotate(role, new, _) => {
                    let old = model.keys.of(*role)[0];
                    pf::rotate(&dir, &anchor, pf::Change { role: *role, old, new: *new }, &publish::closure(&[Role::Root, *role]), &seeds, now)
                }
                Op::Unpublish(name, version) => {
                    let operand = format!("{}@{}", name, version);
                    pf::unpublish(&dir, &anchor, &[operand.as_str()], ("fuzz removal", false), &[Role::Targets, Role::Snapshot, Role::Timestamp], &seeds, now)
                }
            };
            let injected = fault != 0 && pf::steps() >= fault;
            if let Op::Rotate(Role::Root, new, true) = op {
                // A root key is never replaced without the old root threshold
                // (TUF): the release waits, and is given up by removing pending/.
                match result {
                    Ok(r) if !r.committed => {}
                    Err(_) if injected => {}
                    other => return Err(format!("sequence {} step {}: a root rotation without the old root key gave {:?}", sequence, step, other.map(|r| r.committed))),
                }
                pf::remove_tree(&top.dir("repo").map_err(|_| "repo".to_string())?, "pending");
                model.spare.push(new);
                check_client(&dir, &anchor, &mut state, now, &[&model])?;
                fresh_client(&dir, &anchor, now, sequence, step)?;
                continue;
            }
            if let Some(code) = refusal {
                // Refused before anything is written: the code the oracle expects,
                // and the client still sees the old release.
                match result {
                    Err(Error::Repo(got, _)) if got == code && pf::steps() == 0 => *rule += 1,
                    other => return Err(format!("sequence {} step {}: expected refusal {} got {:?}", sequence, step, code, other.map(|r| r.committed))),
                }
                check_client(&dir, &anchor, &mut state, now, &[&model])?;
                continue;
            }
            match result {
                Ok(report) if report.committed && !injected => {
                    *accepted += 1;
                    if let Op::Publish(name, ..) = &op {
                        *variants += usize::from(model.entries.iter().any(|e| &e.0 == name));
                    }
                    *removals += usize::from(matches!(op, Op::Unpublish(..)));
                    check_client(&dir, &anchor, &mut state, now, &[&next])?;
                    model = next;
                    fresh_client(&dir, &anchor, now, sequence, step)?;
                }
                Ok(_) => return Err(format!("sequence {} step {}: a single-holder release was not committed", sequence, step)),
                Err(e) if !injected => return Err(format!("sequence {} step {}: failed without an injected failure: {:?}", sequence, step, e)),
                Err(_) => {
                    // Whatever the interruption left, a client sees the old or the new
                    // release. One exception, by the owners' answer on lost keys: a
                    // rotation whose role files carry only the new key's signature
                    // cannot be accepted by a client that has not yet walked to the
                    // new root, so between `repository.json` and the root file such a
                    // client's update fails; it keeps what it persisted and must
                    // recover once the release is complete (checked below).
                    if matches!(op, Op::Rotate(_, _, true)) {
                        let (kept, _) = pf::client_persisting(&dir, &anchor, state.as_ref(), now);
                        state = kept;
                    } else {
                        check_client(&dir, &anchor, &mut state, now, &[&model, &next])?;
                    }
                    // Sometimes someone without keys edits the pending release left by
                    // the interruption (review round 2, R1): the plan's roles, a file
                    // removed, a byte changed, or the plan's base.
                    let tampered = pf::failed_at_pending() && rng.chance(50) && tamper(rng, &top);
                    *tampered_count += usize::from(tampered);
                    pf::arm(0);
                    match pf::sign(&dir, &anchor, &[], &[], now) {
                        Ok(r) if r.committed => {}
                        Err(Error::Repo("usage", _)) => {}
                        // Refused, or left waiting (a deleted document is simply still to be
                        // created): nothing reaches clients, and the documented way out is
                        // to remove pending/.
                        Ok(r) if tampered && !r.committed => {
                            pf::remove_tree(&top.dir("repo").map_err(|_| "repo".to_string())?, "pending");
                        }
                        Err(_) if tampered => {
                            pf::remove_tree(&top.dir("repo").map_err(|_| "repo".to_string())?, "pending");
                        }
                        other => return Err(format!("sequence {} step {}: recovery gave {:?}", sequence, step, other.map(|r| r.committed))),
                    }
                    let seen = check_client(&dir, &anchor, &mut state, now, &[&model, &next])?;
                    if seen == 1 {
                        model = next;
                    } else if let Op::Rotate(_, new, _) = op {
                        model.spare.push(new);
                    }
                    fresh_client(&dir, &anchor, now, sequence, step)?;
                    if top.dir("repo/pending").is_ok() {
                        return Err(format!("sequence {} step {}: a pending release survived recovery", sequence, step));
                    }
                }
            }
        }
    }
    pf::remove_tree(&top, "repo");
    Ok(())
}
