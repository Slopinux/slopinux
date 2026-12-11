//! Stage 8 #9 part 1 (D-091): generated inputs for repository metadata.
//!
//! - `parsers`: COUNT inputs for each role document, each also wrapped in an envelope
//!   (field-level edits and byte mutations of valid documents). No panic, the same
//!   result twice, and an accepted value re-writes to text that parses back equal.
//! - `state`: COUNT serialised trusted states (with references, with a dropped
//!   parent file, and without references as earlier builds wrote them; edited,
//!   mutated, plausible floors and references)
//!   with the same invariants for `TrustedState::load`.
//! - `workflow`: COUNT scenarios, each a hash bootstrap and one to three updates over
//!   a generated root chain (up to four roots; keys added, removed and re-thresholded;
//!   thresholds above 1; duplicate, corrupt, unknown and missing signers; expired and
//!   future-issued roots) and three releases (equal and lower versions, reused files,
//!   per-file faults), with failures after each step, replays of older releases,
//!   reloads of the persisted state and update times at every expiry and clock
//!   boundary; 5% are built as an interrupted refresh, a root raising the parent's
//!   threshold and a replay of the older child (PR #109 re-review P2). An oracle
//!   written from TUF's numbered client steps over the parameters alone predicts
//!   every result and the exact persisted state (named references included) after
//!   each call.
//! - `select`: COUNT repository selections against an oracle of the owner's rules
//!   (first repository listing the name for the architecture, unavailable
//!   repositories, skipped entries); a selection never holds two entries of one
//!   version.
//! - `architectures`: COUNT targets documents with several entries per version
//!   (`any`, overlapping and disjoint sets, build-metadata twins, skipped entries);
//!   the reader must accept exactly those a pairwise reading of the rule allows.
//! - `mutations`: one bit flipped in every byte of every role file of a repository
//!   in which every signature is needed, and every byte of snapshot and targets again
//!   with the listings above re-signed; no mutation may verify.
use super::repo_fixture::{self as fx, Keys, Repo, DAY, NAME, NOW, T0};
use super::{hex, mutate, Rng};
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    json::{self, Json},
    repo_metadata::{Document, Error, MetaRef, Role, Root, Snapshot, Target, Targets, Timestamp},
    repo_sign::{self, Envelope},
    repo_trust::{self, TrustedState, CLOCK_SKEW},
    repository,
    version::Version,
};

// ------------------------------------------------------------------ parsers

const VALUES: &[&str] = &[
    "0", "1", "2", "-1", "1.5", "1e3", "18446744073709551615", "18446744073709551616", "\"\"", "\"x\"",
    "\"../a\"", "\"/abs\"", "\"http://h/p\"", "\"https://h\"", "\"1.2.3\"", "\"package\"", "\"recipe\"",
    "\"root\"", "\"targets\"", "\"snapshot\"", "\"timestamp\"", "\"slopinux-test\"", "null", "true", "[]",
    "{}", "[\"x86_64\"]", "[\"\"]", "[1]", "\"\\u0001\"", "\"\u{e9}\"",
];

fn random_value(rng: &mut Rng, keys: &Keys) -> Json {
    match rng.below(8) {
        0 => Json::String(hex(&keys.key(rng.below(16)))),
        1 => Json::Array((0..rng.below(4)).map(|_| Json::String(hex(&keys.key(rng.below(16))))).collect()),
        2 => Json::from_u64(rng.next() % 4_000_000_000),
        _ => json::parse(rng.pick(VALUES).as_bytes()).unwrap(),
    }
}

/// Replaces, removes or adds one member somewhere inside `value`.
fn edit(rng: &mut Rng, keys: &Keys, value: &mut Json, depth: usize) {
    match value {
        Json::Object(members) if !members.is_empty() => {
            let names: Vec<String> = members.keys().cloned().collect();
            let name = rng.pick(&names).clone();
            match rng.below(6) {
                0 => {
                    members.remove(&name);
                }
                1 => {
                    members.insert(format!("x{}", rng.below(3)), random_value(rng, keys));
                }
                2 | 3 if depth < 4 => {
                    if let Some(child) = members.get_mut(&name) {
                        edit(rng, keys, child, depth + 1);
                    }
                }
                _ => {
                    members.insert(name, random_value(rng, keys));
                }
            }
        }
        Json::Array(items) if !items.is_empty() => {
            let at = rng.below(items.len());
            match rng.below(4) {
                0 => {
                    items.remove(at);
                }
                1 => {
                    let copy = items[at].clone();
                    items.push(copy);
                }
                _ if depth < 4 => edit(rng, keys, &mut items[at], depth + 1),
                _ => items[at] = random_value(rng, keys),
            }
        }
        _ => *value = random_value(rng, keys),
    }
}

fn round_trip<T: Document + PartialEq + core::fmt::Debug>(text: &str, what: &str) -> Result<bool, String> {
    let one = T::parse(text);
    let two = T::parse(text);
    if one != two {
        return Err(format!("{} parse nondeterministic: {}", what, text));
    }
    let Ok(value) = one else {
        return Ok(false);
    };
    let written = value.document().map_err(|e| format!("{} accepted but not writable ({:?}): {}", what, e, text))?;
    if T::parse(&written).as_ref() != Ok(&value) {
        return Err(format!("{} re-written text parses differently: {}", what, text));
    }
    Ok(true)
}

fn one_role<T: Document + PartialEq + core::fmt::Debug>(
    rng: &mut Rng,
    keys: &Keys,
    base: &str,
    accepted: &mut usize,
) -> Result<(), String> {
    let text = if rng.chance(50) {
        let mut value = json::parse(base.as_bytes()).unwrap();
        for _ in 0..1 + rng.below(3) {
            edit(rng, keys, &mut value, 0);
        }
        json::to_string(&value)
    } else {
        let mut bytes = base.as_bytes().to_vec();
        mutate(rng, &mut bytes);
        match String::from_utf8(bytes) {
            Ok(text) => text,
            Err(e) => {
                // Not UTF-8: only the envelope (bytes in) can see it.
                let bytes = e.into_bytes();
                let one = Envelope::parse(&bytes, T::ROLE);
                if one != Envelope::parse(&bytes, T::ROLE) || one.is_ok() {
                    return Err(format!("{} envelope accepted non-UTF-8: {}", T::ROLE.name(), hex(&bytes)));
                }
                return Ok(());
            }
        }
    };
    if round_trip::<T>(&text, T::ROLE.name())? {
        *accepted += 1;
    }
    // The same text inside an envelope with one (not necessarily valid) signature.
    let mut wrapped = Envelope {
        document: text,
        signatures: vec![repo_sign::Signature {
            key: keys.key(rng.below(16)),
            sig: [rng.next() as u8; 64],
        }],
    }
    .to_bytes();
    if rng.chance(50) {
        mutate(rng, &mut wrapped);
    }
    let one = Envelope::parse(&wrapped, T::ROLE);
    if one != Envelope::parse(&wrapped, T::ROLE) {
        return Err(format!("{} envelope nondeterministic: {}", T::ROLE.name(), hex(&wrapped)));
    }
    match &one {
        Ok(envelope) if Envelope::parse(&envelope.to_bytes(), T::ROLE).as_ref() != Ok(envelope) => {
            Err(format!("{} envelope re-encoding differs: {}", T::ROLE.name(), hex(&wrapped)))
        }
        Ok(_) => Ok(()),
        Err(Error::Malformed(r)) if *r == T::ROLE => Ok(()),
        Err(e) => Err(format!("{} envelope undefined error {:?}", T::ROLE.name(), e)),
    }
}

pub(super) fn parsers(rng: &mut Rng, count: u64, accepted: &mut [usize; 4]) -> Result<(), String> {
    let keys = Keys::new();
    let mut repo = Repo::default();
    let packages = fx::packages(&keys, &mut repo);
    let release = fx::Release::new(2, packages);
    let bases = [
        fx::standard_root(&keys, 1).document().unwrap(),
        Timestamp {
            header: fx::header(2, T0, T0 + DAY),
            snapshot: MetaRef::describe(2, b"snapshot"),
        }
        .document()
        .unwrap(),
        Snapshot {
            header: fx::header(2, T0, T0 + DAY),
            targets: MetaRef::describe(2, b"targets"),
        }
        .document()
        .unwrap(),
        release.targets_doc().document().unwrap(),
    ];
    for _ in 0..count {
        one_role::<Root>(rng, &keys, &bases[0], &mut accepted[0])?;
        one_role::<Timestamp>(rng, &keys, &bases[1], &mut accepted[1])?;
        one_role::<Snapshot>(rng, &keys, &bases[2], &mut accepted[2])?;
        one_role::<Targets>(rng, &keys, &bases[3], &mut accepted[3])?;
    }
    Ok(())
}

// ------------------------------------------------------------------ trusted state

pub(super) fn state(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let keys = Keys::new();
    let (mut repo, release) = fx::standard(&keys);
    let v1 = repo.clone();
    let root_only = repo_trust::bootstrap(NAME, &fx::anchor(&repo, 1), &mut repo, NOW).map_err(|e| format!("state fixture {:?}", e))?;
    let full = fx::updated(&root_only, &mut repo, NOW).map_err(|e| format!("state fixture {:?}", e))?;
    // Partial progress: timestamp and snapshot of release 2 accepted, targets missing.
    let mut r2 = release.clone();
    r2.timestamp = 2;
    r2.snapshot = 2;
    r2.targets = 2;
    let mut partial_repo = v1;
    r2.publish(&mut partial_repo);
    partial_repo.files.remove(&repository::targets_path(2));
    let partial = repo_trust::update(&full, &mut partial_repo, NOW).state;
    if partial.floor(Role::Snapshot).version != 2 || partial.floor(Role::Targets).version != 1 {
        return Err("state fixture: no partial progress".to_string());
    }
    // A root raising the snapshot threshold drops snapshot 2 and keeps the targets
    // reference it named; and the partial state without references (earlier builds).
    let mut raised = partial_repo.clone();
    let mut root = fx::standard_root(&keys, 2);
    root.snapshot = keys.role(&[4, 11], 2);
    fx::put_root(&mut raised, &root, &fx::ROOT_SIGNERS);
    raised.files.remove(repository::TIMESTAMP_PATH);
    let dropped = repo_trust::update(&partial, &mut raised, NOW).state;
    if dropped.root().header.version != 2 || dropped.current().is_some() {
        return Err("state fixture: no dropped snapshot".to_string());
    }
    let mut earlier = json::parse(&partial.to_bytes()).unwrap();
    if let Json::Object(members) = &mut earlier {
        members.remove("references");
    }
    let sn2 = partial_repo.files[&repository::snapshot_path(2)].clone();
    let tg1 = repo.files[&repository::targets_path(1)].clone();
    let bases = [root_only.to_bytes(), full.to_bytes(), partial.to_bytes(), dropped.to_bytes(), json::to_string(&earlier).into_bytes()];
    for i in 0..count {
        let base = &bases[(i % 5) as usize];
        let bytes = match rng.below(4) {
            0 => {
                let mut value = json::parse(base).unwrap();
                edit(rng, &keys, &mut value, 0);
                json::to_string(&value).into_bytes()
            }
            1 => {
                let mut bytes = base.clone();
                mutate(rng, &mut bytes);
                bytes
            }
            2 => {
                // Plausible floors: small versions and times around T0.
                let mut value = json::parse(base).unwrap();
                if let Some(Json::Object(mut floors)) = value.get("floors").cloned() {
                    let role = *rng.pick(&["timestamp", "snapshot", "targets"]);
                    let mut f = BTreeMap::new();
                    f.insert("version".to_string(), Json::from_u64(rng.below(3) as u64));
                    f.insert("issued".to_string(), Json::from_u64(if rng.chance(50) { 0 } else { T0 + rng.below(3) as u64 - 1 }));
                    floors.insert(role.to_string(), Json::Object(f));
                    if let Json::Object(members) = &mut value {
                        members.insert("floors".to_string(), Json::Object(floors));
                    }
                }
                json::to_string(&value).into_bytes()
            }
            _ => {
                // Plausible references: small versions, real or other lengths and digests.
                let mut value = json::parse(base).unwrap();
                if let Some(Json::Object(mut references)) = value.get("references").cloned() {
                    let role = *rng.pick(&["snapshot", "targets"]);
                    let reference = if rng.chance(25) {
                        Json::Null
                    } else {
                        let real = if rng.chance(50) { &sn2 } else { &tg1 };
                        let mut r = BTreeMap::new();
                        r.insert("version".to_string(), Json::from_u64(rng.below(4) as u64));
                        r.insert("length".to_string(), Json::from_u64(real.len() as u64 + rng.below(2) as u64));
                        let digest = if rng.chance(70) { spam::package::sha256(real) } else { [rng.below(256) as u8; 32] };
                        r.insert("sha256".to_string(), Json::String(hex(&digest)));
                        Json::Object(r)
                    };
                    references.insert(role.to_string(), reference);
                    if let Json::Object(members) = &mut value {
                        members.insert("references".to_string(), Json::Object(references));
                    }
                }
                json::to_string(&value).into_bytes()
            }
        };
        let one = TrustedState::load(&bytes);
        let two = TrustedState::load(&bytes);
        if one != two {
            return Err(format!("state load nondeterministic: {}", hex(&bytes)));
        }
        match one {
            Ok(state) => {
                *accepted += 1;
                if (i % 8 == 0 || i % 5 == 4) && TrustedState::load(&state.to_bytes()).as_ref() != Ok(&state) {
                    return Err(format!("state re-serialisation differs: {}", hex(&bytes)));
                }
            }
            Err(Error::State) => {}
            Err(e) => return Err(format!("state load undefined error {:?}: {}", e, hex(&bytes))),
        }
    }
    Ok(())
}

// ------------------------------------------------------------------ workflow oracle
//
// A scenario is a root chain, three releases and a sequence of one to three updates
// (with bootstrap first), all described by abstract parameters. Real signed files are
// built from the parameters; the oracle below works on the parameters only. It follows
// the numbered steps of TUF's client workflow (5.3 root, 5.4 timestamp, 5.5 snapshot,
// 5.6 targets) plus D-091's additions (repository name, `issued` against the clock,
// hash bootstrap). Where the specification orders two checks, the oracle requires the
// first failing one; D-091's additions are not ordered by the specification, so their
// failure is accepted wherever it is detected before the file is accepted. After every
// bootstrap and update the persisted state (root version, recovery keys, floors and
// each stored file) must equal the oracle's model exactly, whatever the result.

const ROOT_POOL: [usize; 4] = [0, 1, 2, 8];
const POOLS: [[usize; 3]; 3] = [[3, 10, 13], [4, 11, 14], [5, 12, 15]];
const UNKNOWN: usize = 9;
const FAR: u64 = T0 + 30 * DAY;
const ROOT_ISSUED: u64 = T0 - 10 * DAY;
const ROLES: [Role; 3] = [Role::Timestamp, Role::Snapshot, Role::Targets];

#[derive(Clone, Debug, PartialEq, Eq)]
struct RoleSpec {
    keys: Vec<usize>,
    threshold: u64,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct Signer {
    key: usize,
    valid: bool,
}

#[derive(Clone, Debug, PartialEq, Eq)]
struct Head {
    version: u64,
    issued: u64,
    expires: u64,
    other: bool,
}

/// Roles in the order root, timestamp, snapshot, targets.
#[derive(Clone, Debug, PartialEq, Eq)]
struct RootSpec {
    head: Head,
    roles: [RoleSpec; 4],
    signers: Vec<Signer>,
}

#[derive(Clone, Debug, PartialEq, Eq)]
struct Listing<T> {
    version: u64,
    file: T,
    binding: bool,
}

#[derive(Clone, Debug, PartialEq, Eq)]
struct TgSpec {
    head: Head,
    signers: Vec<Signer>,
    packages: usize,
}

#[derive(Clone, Debug, PartialEq, Eq)]
struct SnSpec {
    head: Head,
    signers: Vec<Signer>,
    targets: Listing<TgSpec>,
}

#[derive(Clone, Debug, PartialEq, Eq)]
struct TsSpec {
    head: Head,
    signers: Vec<Signer>,
    snapshot: Listing<SnSpec>,
}

#[derive(Clone, Debug, PartialEq, Eq)]
enum FileSpec {
    Root(RootSpec),
    Ts(TsSpec),
    Sn(SnSpec),
    Tg(TgSpec),
}

#[derive(Clone, Debug)]
struct Step {
    roots: usize,
    served: Option<usize>,
    missing: Option<Role>,
    now: u64,
    reload: bool,
}

#[derive(Clone, Debug)]
struct Scenario {
    chain: Vec<RootSpec>,
    releases: Vec<TsSpec>,
    anchor: usize,
    wrong_hash: bool,
    forged: bool,
    boot_roots: usize,
    boot_now: u64,
    steps: Vec<Step>,
}

/// Distinct listed keys with at least one valid signature reach the threshold.
fn meets(signers: &[Signer], role: &RoleSpec) -> bool {
    let mut counted: Vec<usize> = Vec::new();
    for s in signers {
        if s.valid && role.keys.contains(&s.key) && !counted.contains(&s.key) {
            counted.push(s.key);
        }
    }
    counted.len() as u64 >= role.threshold
}

fn pick_keys(rng: &mut Rng, pool: &[usize], n: usize) -> Vec<usize> {
    let mut keys: Vec<usize> = Vec::new();
    while keys.len() < n {
        let k = *rng.pick(pool);
        if !keys.contains(&k) {
            keys.push(k);
        }
    }
    keys
}

fn role_spec(rng: &mut Rng, pool: &[usize]) -> RoleSpec {
    let n = 1 + rng.below(pool.len().min(3));
    let threshold = if rng.chance(50) { 1 } else { 1 + rng.below(n) as u64 };
    RoleSpec {
        keys: pick_keys(rng, pool, n),
        threshold,
    }
}

/// The next root's version of a role: keys added, removed, threshold changed.
fn evolve(rng: &mut Rng, prev: &RoleSpec, pool: &[usize]) -> RoleSpec {
    let mut role = prev.clone();
    if rng.chance(25) {
        if let Some(k) = pool.iter().find(|k| !role.keys.contains(k)) {
            role.keys.push(*k);
        }
    }
    if rng.chance(25) && role.keys.len() > 1 {
        let at = rng.below(role.keys.len());
        role.keys.remove(at);
    }
    if rng.chance(25) {
        role.threshold = 1 + rng.below(role.keys.len()) as u64;
    }
    role.threshold = role.threshold.min(role.keys.len() as u64);
    role
}

/// Exactly enough valid signers for every role in `roles`, then maybe one fault:
/// a needed signer dropped, dropped and another duplicated, a signature corrupted,
/// an unknown key added, or an unlisted pool key added.
fn signers(rng: &mut Rng, roles: &[&RoleSpec], pool: &[usize], fault: usize) -> Vec<Signer> {
    let mut out: Vec<Signer> = Vec::new();
    for role in roles {
        let mut have = out.iter().filter(|s| role.keys.contains(&s.key)).count() as u64;
        let mut candidates: Vec<usize> = role.keys.iter().copied().filter(|k| !out.iter().any(|s| s.key == *k)).collect();
        while have < role.threshold && !candidates.is_empty() {
            let k = candidates.remove(rng.below(candidates.len()));
            out.push(Signer { key: k, valid: true });
            have += 1;
        }
    }
    if rng.chance(fault) {
        match rng.below(5) {
            0 if !out.is_empty() => {
                let at = rng.below(out.len());
                out.remove(at);
            }
            1 if !out.is_empty() => {
                let at = rng.below(out.len());
                out.remove(at);
                if let Some(first) = out.first().copied() {
                    out.push(first);
                }
            }
            2 if !out.is_empty() => {
                let at = rng.below(out.len());
                out[at].valid = false;
            }
            3 => out.push(Signer { key: UNKNOWN, valid: true }),
            _ => {
                let k = *rng.pick(pool);
                if !out.iter().any(|s| s.key == k) {
                    out.push(Signer { key: k, valid: true });
                }
            }
        }
    }
    if out.len() > 1 && rng.chance(50) {
        out.swap(0, 1);
    }
    out
}

/// Times around every boundary: `issued` at `now + 300` and one second later,
/// `expires` one and two seconds after `NOW` (update times are NOW, NOW+1, NOW+2).
fn head(rng: &mut Rng, version: u64, base_issued: u64, fault: usize) -> Head {
    let mut head = Head {
        version,
        issued: base_issued,
        expires: FAR,
        other: false,
    };
    if rng.chance(fault) {
        match rng.below(4) {
            0 => head.issued = NOW + CLOCK_SKEW + rng.below(3) as u64,
            1 => head.expires = NOW + 1 + rng.below(2) as u64,
            2 => head.other = true,
            _ => head.expires = NOW,
        }
    }
    head
}

fn update_time(rng: &mut Rng) -> u64 {
    match rng.below(20) {
        0 => ROOT_ISSUED - CLOCK_SKEW - 1,
        1..=9 => NOW,
        10..=14 => NOW + 1,
        _ => NOW + 2,
    }
}

/// PR #109 re-review (P2): release 1 is accepted completely, release 2's timestamp
/// (or snapshot) is accepted but its child is missing, then root 2 raises that
/// parent's threshold without removing a key (dropping the stored parent) and release
/// 3 names release 1's child again. Rare in `generate`'s random chains, so built on
/// purpose; the oracle decides the result like any other scenario.
fn raised_after_interruption(rng: &mut Rng) -> Scenario {
    let p = 1 + rng.below(2);
    let pool = &POOLS[p - 1];
    let mut roles = [
        role_spec(rng, &ROOT_POOL),
        role_spec(rng, &POOLS[0]),
        role_spec(rng, &POOLS[1]),
        role_spec(rng, &POOLS[2]),
    ];
    // Either a key is added and required, or the threshold rises over existing keys.
    let added = rng.chance(50);
    roles[p] = RoleSpec {
        keys: if added { vec![pool[0]] } else { vec![pool[0], pool[1]] },
        threshold: 1,
    };
    let mut raised = roles.clone();
    raised[p] = RoleSpec {
        keys: vec![pool[0], pool[1]],
        threshold: 2,
    };
    let root = |rng: &mut Rng, version: u64, roles: [RoleSpec; 4]| RootSpec {
        head: head(rng, version, ROOT_ISSUED, 0),
        signers: signers(rng, &[&roles[0]], &ROOT_POOL, 0),
        roles,
    };
    let chain = vec![root(rng, 1, roles.clone()), root(rng, 2, raised.clone())];
    let tg = |rng: &mut Rng, v: u64| Listing {
        version: v,
        file: TgSpec {
            head: head(rng, v, T0, 0),
            signers: signers(rng, &[&roles[3]], &POOLS[2], 0),
            packages: rng.below(2),
        },
        binding: false,
    };
    let sn = |rng: &mut Rng, v: u64, signed: &RoleSpec, targets: Listing<TgSpec>| Listing {
        version: v,
        file: SnSpec {
            head: head(rng, v, T0, 0),
            signers: signers(rng, &[signed], &POOLS[1], 0),
            targets,
        },
        binding: false,
    };
    let ts = |rng: &mut Rng, v: u64, signed: &RoleSpec, snapshot: Listing<SnSpec>| TsSpec {
        head: head(rng, v, T0, 0),
        signers: signers(rng, &[signed], &POOLS[0], 0),
        snapshot,
    };
    let tg1 = tg(rng, 1);
    let sn1 = sn(rng, 1, &roles[2], tg1.clone());
    let release1 = ts(rng, 1, &roles[1], sn1.clone());
    let tg2 = tg(rng, 2);
    let sn2 = sn(rng, 2, &roles[2], tg2);
    let release2 = ts(rng, 2, &roles[1], sn2);
    let release3 = if p == 1 {
        ts(rng, 3, &raised[1], sn1)
    } else {
        let sn3 = sn(rng, 3, &raised[2], tg1);
        ts(rng, 3, &raised[1], sn3)
    };
    let step = |rng: &mut Rng, roots: usize, served: usize, missing: Option<Role>| Step {
        roots,
        served: Some(served),
        missing,
        now: NOW,
        reload: rng.chance(50),
    };
    let steps = vec![
        step(rng, 1, 0, None),
        step(rng, 1, 1, Some(if p == 1 { Role::Snapshot } else { Role::Targets })),
        step(rng, 2, 2, None),
    ];
    Scenario {
        chain,
        releases: vec![release1, release2, release3],
        anchor: 1,
        wrong_hash: false,
        forged: false,
        boot_roots: 1,
        boot_now: NOW,
        steps,
    }
}

fn generate(rng: &mut Rng) -> Scenario {
    if rng.chance(5) {
        return raised_after_interruption(rng);
    }
    let mut chain: Vec<RootSpec> = Vec::new();
    let count = 1 + rng.below(4);
    for v in 1..=count {
        let roles = match chain.last() {
            None => [
                role_spec(rng, &ROOT_POOL),
                role_spec(rng, &POOLS[0]),
                role_spec(rng, &POOLS[1]),
                role_spec(rng, &POOLS[2]),
            ],
            Some(prev) => [
                evolve(rng, &prev.roles[0], &ROOT_POOL),
                evolve(rng, &prev.roles[1], &POOLS[0]),
                evolve(rng, &prev.roles[2], &POOLS[1]),
                evolve(rng, &prev.roles[3], &POOLS[2]),
            ],
        };
        let signed_by: Vec<&RoleSpec> = match chain.last() {
            None => vec![&roles[0]],
            Some(prev) => vec![&prev.roles[0], &roles[0]],
        };
        let signers = signers(rng, &signed_by, &ROOT_POOL, 15);
        let mut head = head(rng, v as u64, ROOT_ISSUED, 12);
        if rng.chance(3) {
            head.version += 1;
        }
        chain.push(RootSpec { head, roles, signers });
    }
    let last = chain.last().unwrap().clone();
    let mut releases: Vec<TsSpec> = Vec::new();
    let mut versions = [0u64; 3];
    for r in 0..3 {
        // Mostly the final root's keys; sometimes an earlier root's (rotated away).
        let root = if rng.chance(75) { last.clone() } else { rng.pick(&chain).clone() };
        // Reused files come from any earlier release, so a later release can name an
        // older child again (the replay TUF 5.4.3.2 and 5.5.5 refuse).
        let prev = if releases.is_empty() { None } else { Some(rng.pick(&releases).clone()) };
        let variant = rng.below(10);
        for (i, v) in versions.iter_mut().enumerate() {
            *v = match variant {
                0 if r > 0 => v.saturating_sub(1).max(1),
                1 if r > 0 && i == 0 => *v,
                _ => *v + 1,
            };
        }
        let targets = match (&prev, variant) {
            (Some(p), 2 | 3) => p.snapshot.file.targets.clone(),
            _ => {
                let head = {
                    let mut h = head(rng, versions[2], T0, 8);
                    if rng.chance(3) {
                        h.version += 3;
                    }
                    h
                };
                Listing {
                    version: versions[2],
                    file: TgSpec {
                        head,
                        signers: signers(rng, &[&root.roles[3]], &POOLS[2], 12),
                        packages: rng.below(2),
                    },
                    binding: rng.chance(3),
                }
            }
        };
        let snapshot = match (&prev, variant) {
            (Some(p), 3) => p.snapshot.clone(),
            _ => {
                let mut h = head(rng, versions[1], T0, 8);
                if rng.chance(3) {
                    h.version += 3;
                }
                Listing {
                    version: versions[1],
                    file: SnSpec {
                        head: h,
                        signers: signers(rng, &[&root.roles[2]], &POOLS[1], 12),
                        targets,
                    },
                    binding: rng.chance(3),
                }
            }
        };
        releases.push(TsSpec {
            head: head(rng, versions[0], T0, 8),
            signers: signers(rng, &[&root.roles[1]], &POOLS[0], 12),
            snapshot,
        });
    }
    let boot_roots = 1 + rng.below(chain.len());
    let anchor = 1 + rng.below(boot_roots);
    let mut roots = boot_roots;
    let mut steps = Vec::new();
    for _ in 0..1 + rng.below(3) {
        roots += rng.below(chain.len() - roots + 1);
        steps.push(Step {
            roots,
            served: if rng.chance(3) { None } else { Some(rng.below(3)) },
            missing: match rng.below(6) {
                0 => Some(Role::Snapshot),
                1 => Some(Role::Targets),
                _ => None,
            },
            now: update_time(rng),
            reload: rng.chance(50),
        });
    }
    Scenario {
        chain,
        releases,
        anchor,
        wrong_hash: rng.chance(4),
        forged: rng.chance(4),
        boot_roots,
        boot_now: update_time(rng),
        steps,
    }
}

/// The oracle's model of the persisted state.
#[derive(Clone, Debug, PartialEq, Eq)]
struct Model {
    root: usize,
    recovery: [Vec<usize>; 2],
    floors: [(u64, u64); 3],
    ts: Option<TsSpec>,
    sn: Option<SnSpec>,
    tg: Option<TgSpec>,
    /// The snapshot and targets references the latest accepted timestamp and snapshot
    /// named: kept when a root change drops the parent file, forgotten only by the
    /// recovery reset (PR #109 re-review, P2).
    named: (Option<Listing<SnSpec>>, Option<Listing<TgSpec>>),
}

/// The repository one step serves: path → file.
type View = BTreeMap<String, FileSpec>;

fn view(s: &Scenario, roots: usize, forged: Option<&RootSpec>, step: Option<&Step>) -> View {
    let mut files = View::new();
    for (i, root) in s.chain.iter().take(roots).enumerate() {
        files.insert(repository::root_path(i as u64 + 1), FileSpec::Root(root.clone()));
    }
    if let Some(f) = forged {
        files.insert(repository::root_path(s.anchor as u64), FileSpec::Root(f.clone()));
    }
    let Some(step) = step else {
        return files;
    };
    let place = |ts: &TsSpec, files: &mut View| {
        let sn = &ts.snapshot;
        files.insert(repository::snapshot_path(sn.version), FileSpec::Sn(sn.file.clone()));
        let tg = &sn.file.targets;
        files.insert(repository::targets_path(tg.version), FileSpec::Tg(tg.file.clone()));
    };
    for ts in &s.releases {
        place(ts, &mut files);
    }
    if let Some(r) = step.served {
        let ts = &s.releases[r];
        place(ts, &mut files);
        files.insert(repository::TIMESTAMP_PATH.to_string(), FileSpec::Ts(ts.clone()));
        match step.missing {
            Some(Role::Snapshot) => {
                files.remove(&repository::snapshot_path(ts.snapshot.version));
            }
            Some(Role::Targets) => {
                files.remove(&repository::targets_path(ts.snapshot.file.targets.version));
            }
            _ => {}
        }
    }
    files
}

/// A forged replacement of the anchor: same version, one root key, self-signed.
fn forgery(s: &Scenario) -> RootSpec {
    let mut root = s.chain[s.anchor - 1].clone();
    root.roles[0] = RoleSpec {
        keys: vec![ROOT_POOL[0]],
        threshold: 1,
    };
    root.roles[1] = RoleSpec {
        keys: vec![UNKNOWN],
        threshold: 1,
    };
    root.signers = vec![Signer { key: ROOT_POOL[0], valid: true }];
    root
}

/// Errors allowed for a failed check group: those at the first failing position of
/// the specification's order, and any failing D-091 addition.
fn allowed(spec: &[Vec<Option<Error>>], extra: &[Option<Error>]) -> Option<Vec<Error>> {
    let mut out: Vec<Error> = extra.iter().flatten().copied().collect();
    if let Some(first) = spec.iter().find(|p| p.iter().any(Option::is_some)) {
        out.extend(first.iter().flatten().copied());
    }
    (!out.is_empty()).then_some(out)
}

fn when(cond: bool, e: Error) -> Option<Error> {
    cond.then_some(e)
}

/// TUF 5.4.3.2 and 5.5.5 over the parameters: a reference a new parent names goes
/// backward if its version is below the floor, below the reference the trusted parent
/// names or below the trusted child's own version, or equal to one of those two while
/// naming another file (another file, or the same file with a corrupted hash).
fn backward<T: PartialEq>(new: &Listing<T>, parent: Option<&Listing<T>>, child: Option<(&T, u64)>, floor: u64) -> bool {
    let other = |version: u64, file: &T, binding: bool| new.version == version && (new.file != *file || new.binding != binding);
    new.version < floor
        || parent.is_some_and(|p| new.version < p.version || other(p.version, &p.file, p.binding))
        || child.is_some_and(|(f, version)| new.version < version || other(version, f, false))
}

fn future(now: u64, issued: u64) -> bool {
    now + CLOCK_SKEW < issued
}

/// Bootstrap by hash (D-091): the first root whose bytes have the given hash.
fn oracle_bootstrap(s: &Scenario, files: &View) -> Result<Model, Vec<Error>> {
    let genuine = &s.chain[s.anchor - 1];
    for v in 1..=s.boot_roots {
        let Some(FileSpec::Root(root)) = files.get(&repository::root_path(v as u64)) else {
            return Err(vec![Error::Anchor]);
        };
        // The hash identifies content, wherever it is served.
        if s.wrong_hash || root != genuine {
            continue;
        }
        let errors = [
            when(root.head.version != v as u64, Error::Version(Role::Root)),
            when(!meets(&root.signers, &root.roles[0]), Error::Signature(Role::Root)),
            when(root.head.other, Error::RepositoryName),
            when(future(s.boot_now, root.head.issued), Error::Clock),
        ];
        if let Some(e) = allowed(&[], &errors) {
            return Err(e);
        }
        return Ok(Model {
            root: v,
            recovery: [root.roles[1].keys.clone(), root.roles[2].keys.clone()],
            floors: [(0, 0); 3],
            ts: None,
            sn: None,
            tg: None,
            named: (None, None),
        });
    }
    Err(vec![Error::Anchor])
}

/// One update (TUF 5.3–5.6 with D-091's additions); the model is updated in place
/// with everything that is persisted, whatever the outcome.
fn oracle_update(s: &Scenario, m: &mut Model, files: &View, now: u64) -> Result<(), Vec<Error>> {
    let trusted_time = m.floors.iter().map(|f| f.1).max().unwrap_or(0).max(s.chain[m.root - 1].head.issued);
    if future(now, trusted_time) {
        return Err(vec![Error::Clock]);
    }
    // 5.3.3–5.3.9: the root chain, each accepted root persisted.
    let before = m.root;
    let mut failed = None;
    loop {
        let v = m.root + 1;
        let Some(FileSpec::Root(new)) = files.get(&repository::root_path(v as u64)) else {
            break;
        };
        let trusted = &s.chain[m.root - 1];
        let spec = [
            vec![
                when(!meets(&new.signers, &trusted.roles[0]), Error::RootRotation),
                when(!meets(&new.signers, &new.roles[0]), Error::Signature(Role::Root)),
            ],
            vec![when(new.head.version != v as u64, Error::Version(Role::Root))],
        ];
        let extra = [when(new.head.other, Error::Repository(Role::Root)), when(future(now, new.head.issued), Error::Clock)];
        if let Some(e) = allowed(&spec, &extra) {
            failed = Some(e);
            break;
        }
        m.root = v;
    }
    let root = s.chain[m.root - 1].clone();
    if m.root != before {
        // Stored files that no longer meet the new root's thresholds are not trusted.
        if m.ts.as_ref().is_some_and(|f| !meets(&f.signers, &root.roles[1])) {
            m.ts = None;
        }
        if m.sn.as_ref().is_some_and(|f| !meets(&f.signers, &root.roles[2])) {
            m.sn = None;
        }
        if m.tg.as_ref().is_some_and(|f| !meets(&f.signers, &root.roles[3])) {
            m.tg = None;
        }
    }
    if let Some(e) = failed {
        return Err(e);
    }
    // 5.3.10: the final root must not be expired.
    if now >= root.head.expires {
        return Err(vec![Error::Expired(Role::Root)]);
    }
    // 5.3.11: fast-forward recovery when a timestamp or snapshot key was removed.
    let removed = |old: &[usize], new: &RoleSpec| old.iter().any(|k| !new.keys.contains(k));
    if removed(&m.recovery[0], &root.roles[1]) || removed(&m.recovery[1], &root.roles[2]) {
        m.floors = [(0, 0); 3];
        m.ts = None;
        m.sn = None;
        m.tg = None;
        m.named = (None, None);
    }
    m.recovery = [root.roles[1].keys.clone(), root.roles[2].keys.clone()];

    // 5.4 timestamp.
    let Some(FileSpec::Ts(ts)) = files.get(repository::TIMESTAMP_PATH) else {
        return Err(vec![Error::Missing(Role::Timestamp)]);
    };
    let spec = [
        vec![when(!meets(&ts.signers, &root.roles[1]), Error::Signature(Role::Timestamp))],
        vec![when(ts.head.version < m.floors[0].0, Error::Rollback(Role::Timestamp))],
    ];
    if let Some(e) = allowed(&spec, &[when(ts.head.other, Error::Repository(Role::Timestamp))]) {
        return Err(e);
    }
    match &m.ts {
        Some(trusted) if ts.head.version == m.floors[0].0 => {
            // 5.4.3: an equal version is no change; the trusted file stays.
            if now >= trusted.head.expires {
                return Err(vec![Error::Expired(Role::Timestamp)]);
            }
        }
        _ => {
            let spec = [
                vec![when(
                    backward(&ts.snapshot, m.named.0.as_ref(), m.sn.as_ref().map(|f| (f, f.head.version)), m.floors[1].0),
                    Error::Rollback(Role::Snapshot),
                )],
                vec![when(now >= ts.head.expires, Error::Expired(Role::Timestamp))],
            ];
            if let Some(e) = allowed(&spec, &[when(future(now, ts.head.issued), Error::Clock)]) {
                return Err(e);
            }
            m.floors[0] = (ts.head.version, m.floors[0].1.max(ts.head.issued));
            m.named.0 = Some(ts.snapshot.clone());
            m.ts = Some(ts.clone());
        }
    }

    // 5.5 snapshot, listed by the trusted timestamp.
    let listed = m.ts.as_ref().map(|t| t.snapshot.clone()).unwrap();
    let matches = |stored: &SnSpec| *stored == listed.file && !listed.binding && stored.head.version == listed.version;
    match &m.sn {
        Some(stored) if matches(stored) => {
            if now >= stored.head.expires {
                return Err(vec![Error::Expired(Role::Snapshot)]);
            }
        }
        _ => {
            let Some(FileSpec::Sn(sn)) = files.get(&repository::snapshot_path(listed.version)) else {
                return Err(vec![Error::Missing(Role::Snapshot)]);
            };
            let spec = [
                vec![when(*sn != listed.file || listed.binding, Error::Binding(Role::Snapshot))],
                vec![when(!meets(&sn.signers, &root.roles[2]), Error::Signature(Role::Snapshot))],
                vec![when(sn.head.version != listed.version, Error::Version(Role::Snapshot))],
                vec![
                    when(sn.head.version < m.floors[1].0, Error::Rollback(Role::Snapshot)),
                    when(
                        backward(&sn.targets, m.named.1.as_ref(), m.tg.as_ref().map(|f| (f, f.head.version)), m.floors[2].0),
                        Error::Rollback(Role::Targets),
                    ),
                ],
                vec![when(now >= sn.head.expires, Error::Expired(Role::Snapshot))],
            ];
            let extra = [when(sn.head.other, Error::Repository(Role::Snapshot)), when(future(now, sn.head.issued), Error::Clock)];
            if let Some(e) = allowed(&spec, &extra) {
                return Err(e);
            }
            m.floors[1] = (sn.head.version, m.floors[1].1.max(sn.head.issued));
            m.named.1 = Some(sn.targets.clone());
            m.sn = Some(sn.clone());
        }
    }

    // 5.6 targets, listed by the trusted snapshot.
    let listed = m.sn.as_ref().map(|t| t.targets.clone()).unwrap();
    let matches = |stored: &TgSpec| *stored == listed.file && !listed.binding && stored.head.version == listed.version;
    match &m.tg {
        Some(stored) if matches(stored) => {
            if now >= stored.head.expires {
                return Err(vec![Error::Expired(Role::Targets)]);
            }
        }
        _ => {
            let Some(FileSpec::Tg(tg)) = files.get(&repository::targets_path(listed.version)) else {
                return Err(vec![Error::Missing(Role::Targets)]);
            };
            let spec = [
                vec![when(*tg != listed.file || listed.binding, Error::Binding(Role::Targets))],
                vec![when(!meets(&tg.signers, &root.roles[3]), Error::Signature(Role::Targets))],
                vec![when(tg.head.version != listed.version, Error::Version(Role::Targets))],
                vec![when(tg.head.version < m.floors[2].0, Error::Rollback(Role::Targets))],
                vec![when(now >= tg.head.expires, Error::Expired(Role::Targets))],
            ];
            let extra = [when(tg.head.other, Error::Repository(Role::Targets)), when(future(now, tg.head.issued), Error::Clock)];
            if let Some(e) = allowed(&spec, &extra) {
                return Err(e);
            }
            m.floors[2] = (tg.head.version, m.floors[2].1.max(tg.head.issued));
            m.tg = Some(tg.clone());
        }
    }
    Ok(())
}

/// Builds the real signed files of the parameters (cached within one scenario).
struct Builder {
    keys: Keys,
    packages: Vec<Target>,
    signatures: BTreeMap<(Role, String, usize), repo_sign::Signature>,
    files: BTreeMap<String, Vec<u8>>,
}

impl Builder {
    fn header(h: &Head) -> spam::repo_metadata::Header {
        let mut header = fx::header(h.version, h.issued, h.expires);
        if h.other {
            header.repository = "another".to_string();
        }
        header
    }

    fn role(&self, r: &RoleSpec) -> spam::repo_metadata::RoleKeys {
        self.keys.role(&r.keys, r.threshold)
    }

    fn envelope<T: Document + PartialEq>(&mut self, doc: &T, signers: &[Signer]) -> Vec<u8> {
        let document = doc.document().unwrap();
        let mut envelope = Envelope {
            document: document.clone(),
            signatures: Vec::new(),
        };
        for s in signers {
            let mut signature = self
                .signatures
                .entry((T::ROLE, document.clone(), s.key))
                .or_insert_with(|| Envelope::parse(&fx::sign(doc, &[s.key]), T::ROLE).unwrap().signatures[0].clone())
                .clone();
            if !s.valid {
                signature.sig[7] ^= 0x10;
            }
            envelope.signatures.push(signature);
        }
        envelope.to_bytes()
    }

    fn bytes(&mut self, file: &FileSpec) -> Vec<u8> {
        let key = format!("{:?}", file);
        if let Some(bytes) = self.files.get(&key) {
            return bytes.clone();
        }
        let bytes = match file {
            FileSpec::Root(r) => {
                let doc = Root {
                    header: Self::header(&r.head),
                    root: self.role(&r.roles[0]),
                    timestamp: self.role(&r.roles[1]),
                    snapshot: self.role(&r.roles[2]),
                    targets: self.role(&r.roles[3]),
                };
                self.envelope(&doc, &r.signers)
            }
            FileSpec::Tg(t) => {
                let doc = Targets {
                    header: Self::header(&t.head),
                    packages: self.packages[..1 + t.packages].to_vec(),
                    unread: Vec::new(),
                    removed: Vec::new(),
                };
                self.envelope(&doc, &t.signers)
            }
            FileSpec::Sn(sn) => {
                let doc = Snapshot {
                    header: Self::header(&sn.head),
                    targets: self.listing(&FileSpec::Tg(sn.targets.file.clone()), sn.targets.version, sn.targets.binding),
                };
                self.envelope(&doc, &sn.signers)
            }
            FileSpec::Ts(ts) => {
                let doc = Timestamp {
                    header: Self::header(&ts.head),
                    snapshot: self.listing(&FileSpec::Sn(ts.snapshot.file.clone()), ts.snapshot.version, ts.snapshot.binding),
                };
                self.envelope(&doc, &ts.signers)
            }
        };
        self.files.insert(key, bytes.clone());
        bytes
    }

    fn listing(&mut self, file: &FileSpec, version: u64, binding: bool) -> MetaRef {
        let bytes = self.bytes(file);
        let mut listing = MetaRef::describe(version, &bytes);
        if binding {
            listing.sha256[0] ^= 1;
        }
        listing
    }

    fn repo(&mut self, files: &View) -> Repo {
        let mut repo = Repo::default();
        for (path, file) in files {
            let bytes = self.bytes(file);
            repo.files.insert(path.clone(), bytes);
        }
        repo
    }
}

/// Root version, recovery keys (hex), floors, the stored files' bytes and the named
/// snapshot and targets references (JSON text).
type Persisted = (u64, [Vec<String>; 2], [(u64, u64); 3], [Option<Vec<u8>>; 3], [Option<String>; 2]);

/// A reference as `to_bytes` writes it.
fn reference_text(r: &MetaRef) -> String {
    let mut m = BTreeMap::new();
    m.insert("version".to_string(), Json::from_u64(r.version));
    m.insert("length".to_string(), Json::from_u64(r.length));
    m.insert("sha256".to_string(), Json::String(hex(&r.sha256)));
    json::to_string(&Json::Object(m))
}

/// The persisted state as the model describes it.
fn persisted(b: &mut Builder, m: &Model) -> Persisted {
    (
        m.root as u64,
        [m.recovery[0].iter().map(|k| hex(&b.keys.key(*k))).collect(), m.recovery[1].iter().map(|k| hex(&b.keys.key(*k))).collect()],
        m.floors,
        [
            m.ts.clone().map(|f| b.bytes(&FileSpec::Ts(f))),
            m.sn.clone().map(|f| b.bytes(&FileSpec::Sn(f))),
            m.tg.clone().map(|f| b.bytes(&FileSpec::Tg(f))),
        ],
        [
            m.named.0.clone().map(|l| reference_text(&b.listing(&FileSpec::Sn(l.file), l.version, l.binding))),
            m.named.1.clone().map(|l| reference_text(&b.listing(&FileSpec::Tg(l.file), l.version, l.binding))),
        ],
    )
}

/// The persisted state as `to_bytes` writes it.
fn observed_state(state: &TrustedState) -> Persisted {
    let value = json::parse(&state.to_bytes()).unwrap();
    let keys = |role: &str| -> Vec<String> {
        value
            .get("recovery")
            .and_then(|r| r.get(role))
            .and_then(Json::as_array)
            .map(|a| a.iter().filter_map(Json::as_str).map(ToString::to_string).collect())
            .unwrap_or_default()
    };
    let file = |role: &str| value.get("files").and_then(|f| f.get(role)).and_then(Json::as_str).map(|t| t.as_bytes().to_vec());
    (
        state.root().header.version,
        [keys("timestamp"), keys("snapshot")],
        ROLES.map(|r| (state.floor(r).version, state.floor(r).issued)),
        [file("timestamp"), file("snapshot"), file("targets")],
        ["snapshot", "targets"].map(|r| value.get("references").and_then(|v| v.get(r)).filter(|v| **v != Json::Null).map(json::to_string)),
    )
}

pub(super) fn workflow(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let keys = Keys::new();
    let mut scratch = Repo::default();
    let packages = fx::packages(&keys, &mut scratch);
    let mut b = Builder {
        keys,
        packages,
        signatures: BTreeMap::new(),
        files: BTreeMap::new(),
    };
    for i in 0..count {
        // Per-scenario caches: sloplibc's first-fit allocator slows down as a heap
        // with many live blocks grows, so nothing is kept across scenarios.
        b.signatures.clear();
        b.files.clear();
        let s = generate(rng);
        let forged = s.forged.then(|| forgery(&s));
        let boot_view = view(&s, s.boot_roots, forged.as_ref(), None);
        let mut repo = b.repo(&boot_view);
        let hash = if s.wrong_hash {
            [7u8; 32]
        } else {
            let genuine = b.bytes(&FileSpec::Root(s.chain[s.anchor - 1].clone()));
            spam::package::sha256(&genuine)
        };
        let expected = oracle_bootstrap(&s, &boot_view);
        let got = repo_trust::bootstrap(NAME, &hash, &mut repo, s.boot_now);
        let (mut state, mut model) = match (got, expected) {
            (Ok(state), Ok(model)) => (state, model),
            (Err(e), Err(allowed)) if allowed.contains(&e) => continue,
            (got, expected) => {
                return Err(format!("workflow {} bootstrap: {:?}: expected {:?}, got {:?}", i, s, expected, got.map(|_| ())));
            }
        };
        if observed_state(&state) != persisted(&mut b, &model) {
            return Err(format!("workflow {} bootstrap state differs: {:?}", i, s));
        }
        for (n, step) in s.steps.iter().enumerate() {
            let files = view(&s, step.roots, None, Some(step));
            let mut repo = b.repo(&files);
            let update = repo_trust::update(&state, &mut repo, step.now);
            let expected = oracle_update(&s, &mut model, &files, step.now);
            let agree = match (&update.result, &expected) {
                (Ok(()), Ok(())) => true,
                (Err(e), Err(allowed)) => allowed.contains(e),
                _ => false,
            };
            if !agree {
                return Err(format!("workflow {} step {}: {:?}: expected {:?}, got {:?}", i, n, s, expected, update.result));
            }
            let want = persisted(&mut b, &model);
            if observed_state(&update.state) != want {
                return Err(format!(
                    "workflow {} step {}: {:?}: persisted state differs: expected {:?}, got {:?}",
                    i,
                    n,
                    s,
                    model,
                    observed_state(&update.state)
                ));
            }
            state = update.state;
            if update.result.is_ok() {
                *accepted += 1;
                if state.current().is_none() || state.targets(step.now).is_err() {
                    return Err(format!("workflow {} step {}: accepted state is incomplete: {:?}", i, n, s));
                }
            }
            if step.reload {
                let reloaded = TrustedState::load(&state.to_bytes());
                if reloaded.as_ref() != Ok(&state) {
                    return Err(format!("workflow {} step {}: persisted state does not reload: {:?}", i, n, s));
                }
            }
        }
    }
    Ok(())
}

// ------------------------------------------------------------------ selection

const SELECT_NAMES: [&str; 4] = ["alpha", "beta", "gamma", "delta"];
const SELECT_ARCHES: [&str; 3] = ["x86_64", "aarch64", "any"];

/// Candidate entries: per name and version up to two entries (versions sometimes
/// spelled with SemVer build metadata), each with a random nonempty architecture set
/// that may list `any` together with others or overlap another entry.
fn arch_candidate(rng: &mut Rng, base: &Target) -> Vec<Target> {
    let mut packages = Vec::new();
    for name in &SELECT_NAMES[..3] {
        for version in ["1.0.0", "2.0.0"] {
            for _ in 0..2 {
                if rng.chance(30) {
                    let mut t = base.clone();
                    t.name = name.to_string();
                    t.version = if rng.chance(20) { format!("{}+x", version) } else { version.to_string() };
                    t.architecture = ARCH_POOL.iter().filter(|_| rng.chance(30)).map(|a| a.to_string()).collect();
                    if t.architecture.is_empty() {
                        t.architecture.push(rng.pick(&ARCH_POOL).to_string());
                    }
                    if rng.chance(5) {
                        let again = t.architecture[0].clone();
                        t.architecture.push(again);
                    }
                    packages.push(t);
                }
            }
        }
    }
    if packages.len() > 1 && rng.chance(50) {
        packages.swap(0, 1);
    }
    packages
}

const ARCH_POOL: [&str; 4] = ["x86_64", "aarch64", "any", "riscv64"];

/// The architecture rule written from its text (D-091, docs/spam/README.md), pairwise: for one
/// name and version of equal precedence, architecture sets are disjoint and `any`
/// overlaps everything; within an entry no architecture twice and `any` only alone.
fn arch_rule(packages: &[Target]) -> bool {
    let any = |t: &Target| t.architecture.iter().any(|a| a == "any");
    for (i, a) in packages.iter().enumerate() {
        if any(a) && a.architecture.len() > 1 {
            return false;
        }
        if a.architecture.iter().enumerate().any(|(j, x)| a.architecture[..j].contains(x)) {
            return false;
        }
        let va = Version::parse(&a.version).unwrap();
        for b in &packages[..i] {
            let same = a.name == b.name && va.precedence(&Version::parse(&b.version).unwrap()).is_eq();
            if same && (any(a) || any(b) || a.architecture.iter().any(|x| b.architecture.contains(x))) {
                return false;
            }
        }
    }
    true
}

/// The removed-list rules written from their text (D-130): at least one record;
/// records keep the architecture rule among themselves; no package entry has the
/// name and version (equal precedence) of a record.
fn removed_rule(packages: &[Target], records: &[Target]) -> bool {
    let same = |a: &Target, b: &Target| a.name == b.name && Version::parse(&a.version).unwrap().precedence(&Version::parse(&b.version).unwrap()).is_eq();
    !records.is_empty() && arch_rule(records) && !packages.iter().any(|p| records.iter().any(|r| same(p, r)))
}

/// A removal record of `t` as JSON (the reason given raw, so a JSON escape in it
/// reaches the reader).
fn removed_value(t: &Target, reason: &str) -> Json {
    let text = format!(
        "{{\"name\":\"{}\",\"version\":\"{}\",\"architecture\":[{}],\"sha256\":\"{}\",\"reason\":\"{}\"}}",
        t.name,
        t.version,
        t.architecture.iter().map(|a| format!("\"{}\"", a)).collect::<Vec<_>>().join(","),
        spam::repo_metadata::hex(&t.sha256),
        reason
    );
    json::parse(text.as_bytes()).unwrap()
}

/// Parses a targets document of `packages` (written without the writer's check) and
/// sometimes a skipped `recipe` entry; the reader must accept exactly the documents
/// the rule allows.
fn arch_parse(rng: &mut Rng, packages: Vec<Target>) -> Result<Option<Targets>, String> {
    let mut allowed = arch_rule(&packages);
    // Sometimes a `removed` member (D-130), drawn from the same pools, with an
    // invalid reason now and then; written into the JSON value directly so an
    // empty member can be tried too.
    let mut removed: Option<Vec<Target>> = None;
    let mut reason = "withdrawn";
    if rng.chance(40) {
        let base = packages.first().cloned();
        let records = base.map(|b| arch_candidate(rng, &b)).unwrap_or_default();
        if rng.chance(10) {
            reason = if rng.chance(50) { "" } else { "a\\u0007b" };
        }
        allowed = allowed && removed_rule(&packages, &records) && !reason.is_empty() && !reason.contains('\\');
        removed = Some(records);
    }
    let targets = Targets {
        header: fx::header(1, T0, FAR),
        packages,
        unread: Vec::new(),
        removed: Vec::new(),
    };
    let mut value = targets.to_json();
    if let (Some(records), Json::Object(members)) = (&removed, &mut value) {
        let items = records.iter().map(|t| removed_value(t, reason)).collect();
        members.insert("removed".to_string(), Json::Array(items));
    }
    if rng.chance(20) {
        if let Json::Object(members) = &mut value {
            if let Some(Json::Array(items)) = members.get_mut("packages") {
                let name = *rng.pick(&SELECT_NAMES);
                let arch = *rng.pick(&ARCH_POOL);
                items.push(json::parse(format!("{{\"kind\":\"recipe\",\"name\":\"{}\",\"version\":\"1.0.0\",\"architecture\":[\"{}\"]}}", name, arch).as_bytes()).unwrap());
            }
        }
    }
    let text = json::to_string(&value);
    match (Targets::parse(&text), allowed) {
        (Ok(t), true) => Ok(Some(t)),
        (Err(Error::Malformed(Role::Targets)), false) => Ok(None),
        (got, allowed) => Err(format!("targets architectures: rule says {}, reader gave {:?}: {}", allowed, got.map(|t| t.packages.len()), text)),
    }
}

/// COUNT generated targets documents against the architecture rule.
pub(super) fn architectures(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let keys = Keys::new();
    let mut scratch = Repo::default();
    let base = fx::packages(&keys, &mut scratch).remove(0);
    for _ in 0..count {
        let packages = arch_candidate(rng, &base);
        if arch_parse(rng, packages)?.is_some() {
            *accepted += 1;
        }
    }
    Ok(())
}

/// Random accepted targets for selection (candidates the reader refuses are drawn
/// again, after the reader's verdict was checked against the rule).
fn select_targets(rng: &mut Rng, base: &Target) -> Result<Targets, String> {
    loop {
        let packages = arch_candidate(rng, base);
        if let Some(t) = arch_parse(rng, packages)? {
            return Ok(t);
        }
    }
}

/// The owner's selection rules (D-091), written from their text, with D-130's
/// removal records (the agent's choice, awaiting the owners).
fn oracle_select<'a>(sources: &[repository::Source<'a>], name: &str, arch: &str) -> repository::Selection<'a> {
    use repository::{Selection, Source};
    let usable = |t: &Target| t.name == name && t.architecture.iter().any(|a| a == arch || a == "any");
    let recipe = |t: &Targets| t.unread.iter().any(|u| u.name.as_deref() == Some(name));
    for (i, source) in sources.iter().enumerate() {
        match source {
            Source::Verified(t) => {
                let mut found: Vec<&Target> = t.packages.iter().filter(|p| usable(p)).collect();
                if !found.is_empty() {
                    // Newest first; the generator gives each version one entry.
                    found.sort_by(|a, b| b.version.cmp(&a.version));
                    return Selection::Found(i, found);
                }
                if recipe(t) {
                    return Selection::Unsupported(i);
                }
                // D-130 (review finding P2-2): a removal record of the name, on any
                // architecture, keeps the name in this repository.
                let gone: Vec<_> = t.removed.iter().filter(|r| r.name == name).collect();
                if !gone.is_empty() {
                    return Selection::Removed(i, gone);
                }
            }
            Source::Unavailable { reason, last } => match last {
                None => return Selection::Unavailable(i, *reason),
                Some(t) if t.packages.iter().any(&usable) || recipe(t) => return Selection::Unavailable(i, *reason),
                Some(_) => {}
            },
        }
    }
    Selection::Absent
}

pub(super) fn select(rng: &mut Rng, count: u64, found: &mut usize) -> Result<(), String> {
    use repository::{Selection, Source};
    let keys = Keys::new();
    let mut scratch = Repo::default();
    let base = fx::packages(&keys, &mut scratch).remove(0);
    for i in 0..count {
        let all: Vec<Targets> = (0..4).map(|_| select_targets(rng, &base)).collect::<Result<_, _>>()?;
        let n = 1 + rng.below(4);
        let sources: Vec<Source> = (0..n)
            .map(|j| match rng.below(6) {
                0 => Source::Unavailable { reason: Error::Missing(Role::Targets), last: None },
                1 => Source::Unavailable { reason: Error::Expired(Role::Timestamp), last: Some(&all[j]) },
                _ => Source::Verified(&all[j]),
            })
            .collect();
        let name = *rng.pick(&SELECT_NAMES);
        let arch = *rng.pick(&SELECT_ARCHES[..2]);
        let got = repository::select(&sources, name, arch);
        let want = oracle_select(&sources, name, arch);
        if got != want {
            return Err(format!("select {}: {} for {}: {:?}: expected {:?}, got {:?}", i, name, arch, sources, want, got));
        }
        // Never two entries for one identity (name, version of equal precedence).
        if let Selection::Found(_, entries) = &got {
            let versions: Vec<Version> = entries.iter().map(|t| Version::parse(&t.version).unwrap()).collect();
            if versions.iter().enumerate().any(|(j, v)| versions[..j].iter().any(|w| w.precedence(v).is_eq())) {
                return Err(format!("select {}: two entries for one version: {:?}", i, entries));
            }
        }
        if matches!(got, Selection::Found(..)) {
            *found += 1;
        }
    }
    Ok(())
}

// ------------------------------------------------------------------ mutations

/// One bit flipped in every byte of every role file; then, for snapshot and targets,
/// the same with every listing above re-signed so that only their own signatures can
/// refuse the change. Returns the number tried.
pub(super) fn mutations() -> Result<usize, String> {
    let keys = Keys::new();
    let (state, files) = fx::mutation_fixture(&keys);
    let mut tried = 0;
    for (repo, path) in &files {
        if fx::updated(&state, &mut repo.clone(), NOW).is_err() {
            return Err(format!("mutation fixture for {} does not verify", path));
        }
        let original = repo.files[path].clone();
        for at in 0..original.len() {
            let mut bad = repo.clone();
            let mut bytes = original.clone();
            bytes[at] ^= 1 << (at % 8);
            bad.files.insert(path.clone(), bytes);
            tried += 1;
            if fx::updated(&state, &mut bad, NOW).is_ok() {
                return Err(format!("mutated {} byte {} verified", path, at));
            }
        }
    }
    for (repo, path) in files.iter().skip(2) {
        let original = repo.files[path].clone();
        for at in 0..original.len() {
            let mut bytes = original.clone();
            bytes[at] ^= 1 << (at % 8);
            let mut bad = fx::relisted(repo, path, bytes);
            tried += 1;
            if fx::updated(&state, &mut bad, NOW).is_ok() {
                return Err(format!("re-listed mutated {} byte {} verified", path, at));
            }
        }
    }
    Ok(tried)
}
