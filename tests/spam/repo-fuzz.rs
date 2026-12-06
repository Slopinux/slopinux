//! Stage 8 #9 part 1 (D-091): generated inputs for repository metadata.
//!
//! - `parsers`: COUNT inputs for each role document, each also wrapped in an envelope
//!   (field-level edits and byte mutations of valid documents). No panic, the same
//!   result twice, and an accepted value re-writes to text that parses back equal.
//! - `state`: COUNT serialised trusted states (edited and mutated) with the same
//!   invariants for `TrustedState::load`.
//! - `workflow`: COUNT update scenarios built from abstract parameters (root rotation
//!   variant, floors, clock, per-role version, signer and fault). Real signed files
//!   are generated from the parameters; an oracle written over the parameters alone
//!   (not over bytes) predicts the exact result, including progress after a root
//!   rotation, and must agree with `repo_trust::update`.
//! - `mutations`: one bit flipped in every byte of every role file of a repository
//!   in which every signature is needed; no mutation may verify.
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
    let world = World::new();
    let keys = &world.keys;
    let mut repo = world.files.clone();
    let release = fx::Release {
        signers: [vec![3], vec![4], vec![5]],
        ..fx::Release::new(1, Vec::new())
    };
    release.publish(&mut repo);
    let root_only = repo_trust::bootstrap(NAME, &keys.key(0), &mut repo, NOW).map_err(|e| format!("state fixture {:?}", e))?;
    let full = repo_trust::update(&root_only, &mut repo, NOW).map_err(|e| format!("state fixture {:?}", e.error))?;
    let bases = [root_only.to_bytes(), full.to_bytes()];
    for i in 0..count {
        let base = &bases[usize::from(i % 4 == 0)];
        let bytes = match rng.below(3) {
            0 => {
                let mut value = json::parse(base).unwrap();
                edit(rng, keys, &mut value, 0);
                json::to_string(&value).into_bytes()
            }
            1 => {
                let mut bytes = base.clone();
                mutate(rng, &mut bytes);
                bytes
            }
            _ => {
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
        };
        let one = TrustedState::load(&bytes);
        let two = TrustedState::load(&bytes);
        if one != two {
            return Err(format!("state load nondeterministic: {}", hex(&bytes)));
        }
        match one {
            Ok(state) => {
                *accepted += 1;
                if i % 8 == 0 && TrustedState::load(&state.to_bytes()).as_ref() != Ok(&state) {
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

/// Root v2 variants a scenario's repository may carry.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum RootVariant {
    None,
    Same,
    RotateTimestamp,
    RotateSnapshot,
    RotateTargets,
    RotateRoot,
    MissingOldThreshold,
    MissingOwnThreshold,
    WrongVersion,
    OtherRepository,
    IssuedInFuture,
    Expired,
}

const VARIANTS: [RootVariant; 11] = [
    RootVariant::Same,
    RootVariant::RotateTimestamp,
    RootVariant::RotateSnapshot,
    RootVariant::RotateTargets,
    RootVariant::RotateRoot,
    RootVariant::MissingOldThreshold,
    RootVariant::MissingOwnThreshold,
    RootVariant::WrongVersion,
    RootVariant::OtherRepository,
    RootVariant::IssuedInFuture,
    RootVariant::Expired,
];

/// What a role file of a scenario is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Fault {
    Ok,
    Expired,
    Future,
    OtherRepository,
    Missing,
    Binding,
    Version,
}

const FAULTS: [Fault; 6] = [Fault::Expired, Fault::Future, Fault::OtherRepository, Fault::Missing, Fault::Binding, Fault::Version];

#[derive(Clone, Copy, Debug)]
struct File {
    version: u64,
    signer: usize,
    fault: Fault,
}

#[derive(Clone, Copy, Debug)]
struct Scenario {
    floors: [u64; 3],
    now: u64,
    root: RootVariant,
    files: [File; 3],
}

/// Key numbers of the workflow world: root 0 (rotated to 8), timestamp 3 (to 10),
/// snapshot 4 (to 11), targets 5 (to 12); 9 is never listed. Thresholds are 1.
const OLD: [usize; 3] = [3, 4, 5];
const NEW: [usize; 3] = [10, 11, 12];
const ROLES: [Role; 3] = [Role::Timestamp, Role::Snapshot, Role::Targets];

fn issued(fault: Fault) -> u64 {
    match fault {
        Fault::Expired => T0 - DAY,
        Fault::Future => NOW + CLOCK_SKEW + 1,
        _ => T0,
    }
}

fn expires(fault: Fault) -> u64 {
    if fault == Fault::Expired {
        NOW
    } else {
        T0 + 30 * DAY
    }
}

/// The repository files every scenario shares, and the signed root v2 variants.
struct World {
    files: Repo,
    roots: BTreeMap<u8, Vec<u8>>,
    cache: BTreeMap<(Role, String, usize), Vec<u8>>,
    states: BTreeMap<[u64; 3], TrustedState>,
    keys: Keys,
}

fn base_root(keys: &Keys, version: u64) -> Root {
    Root {
        header: fx::header(version, T0 - 10 * DAY, T0 + 365 * DAY),
        root: keys.role(&[0], 1),
        timestamp: keys.role(&[3], 1),
        snapshot: keys.role(&[4], 1),
        targets: keys.role(&[5], 1),
    }
}

impl World {
    fn new() -> World {
        let owned = Keys::new();
        let keys = &owned;
        let mut files = Repo::default();
        fx::put_root(&mut files, &base_root(keys, 1), &[0]);
        let mut roots = BTreeMap::new();
        for (i, variant) in VARIANTS.iter().enumerate() {
            let mut root = base_root(keys, 2);
            let mut signers = vec![0];
            match variant {
                RootVariant::RotateTimestamp => root.timestamp = keys.role(&[10], 1),
                RootVariant::RotateSnapshot => root.snapshot = keys.role(&[11], 1),
                RootVariant::RotateTargets => root.targets = keys.role(&[12], 1),
                RootVariant::RotateRoot => {
                    root.root = keys.role(&[8], 1);
                    signers = vec![0, 8];
                }
                RootVariant::MissingOldThreshold => {
                    root.root = keys.role(&[8], 1);
                    signers = vec![8];
                }
                RootVariant::MissingOwnThreshold => root.root = keys.role(&[8], 1),
                RootVariant::WrongVersion => root.header.version = 3,
                RootVariant::OtherRepository => root.header.repository = "another".to_string(),
                RootVariant::IssuedInFuture => root.header.issued = NOW + CLOCK_SKEW + DAY,
                RootVariant::Expired => root.header.expires = NOW,
                RootVariant::Same | RootVariant::None => {}
            }
            roots.insert(i as u8, fx::sign(&root, &signers));
        }
        World {
            files,
            roots,
            cache: BTreeMap::new(),
            states: BTreeMap::new(),
            keys: owned,
        }
    }

    fn signed<T: Document + PartialEq>(&mut self, doc: &T, signer: usize) -> Vec<u8> {
        let text = doc.document().unwrap();
        self.cache
            .entry((T::ROLE, text, signer))
            .or_insert_with(|| fx::sign(doc, &[signer]))
            .clone()
    }

    /// A trusted state at root v1 with the given floors (issued T0 when nonzero).
    fn state(&mut self, floors: [u64; 3]) -> TrustedState {
        if let Some(state) = self.states.get(&floors) {
            return state.clone();
        }
        let root = self.files.files[&repository::root_path(1)].clone();
        let floor = |v: u64| format!("{{\"issued\":{},\"version\":{}}}", if v == 0 { 0 } else { T0 }, v);
        let mut text = String::from("{\"current\":null,\"floors\":{");
        text.push_str(&format!(
            "\"snapshot\":{},\"targets\":{},\"timestamp\":{}}},\"root\":",
            floor(floors[1]),
            floor(floors[2]),
            floor(floors[0])
        ));
        json::write_string(&mut text, core::str::from_utf8(&root).unwrap());
        text.push_str(",\"spec\":1,\"type\":\"spam-repository-state\"}");
        let state = TrustedState::load(text.as_bytes()).unwrap();
        self.states.insert(floors, state.clone());
        state
    }

    /// The signed bytes of one role file of the scenario and the reference listing it.
    fn file<T: Document + PartialEq>(&mut self, doc: T, f: &File) -> (Vec<u8>, MetaRef) {
        let bytes = self.signed(&doc, f.signer);
        let mut listing = MetaRef::describe(f.version, &bytes);
        if f.fault == Fault::Binding {
            listing.sha256[0] ^= 1;
        }
        (bytes, listing)
    }

    fn header(&self, f: &File) -> spam::repo_metadata::Header {
        let mut header = fx::header(if f.fault == Fault::Version { f.version + 3 } else { f.version }, issued(f.fault), expires(f.fault));
        if f.fault == Fault::OtherRepository {
            header.repository = "another".to_string();
        }
        header
    }

    fn repository(&mut self, s: &Scenario, packages: &[Target]) -> Repo {
        let mut repo = self.files.clone();
        if s.root != RootVariant::None {
            let i = VARIANTS.iter().position(|v| *v == s.root).unwrap() as u8;
            repo.files.insert(repository::root_path(2), self.roots[&i].clone());
        }
        let [ts, sn, tg] = s.files;
        let targets = Targets {
            header: self.header(&tg),
            packages: packages.to_vec(),
        };
        let (targets, targets_ref) = self.file(targets, &tg);
        let snapshot = Snapshot {
            header: self.header(&sn),
            targets: targets_ref,
        };
        let (snapshot, snapshot_ref) = self.file(snapshot, &sn);
        let timestamp = Timestamp {
            header: self.header(&ts),
            snapshot: snapshot_ref,
        };
        let (timestamp, _) = self.file(timestamp, &ts);
        for (f, path, bytes) in [
            (tg, repository::targets_path(tg.version), targets),
            (sn, repository::snapshot_path(sn.version), snapshot),
            (ts, repository::TIMESTAMP_PATH.to_string(), timestamp),
        ] {
            if f.fault != Fault::Missing {
                repo.files.insert(path, bytes);
            }
        }
        repo
    }
}

fn generate(rng: &mut Rng) -> Scenario {
    let root = if rng.chance(70) { RootVariant::None } else { *rng.pick(&VARIANTS) };
    let rotated = [
        root == RootVariant::RotateTimestamp,
        root == RootVariant::RotateSnapshot,
        root == RootVariant::RotateTargets,
    ];
    let mut files = [File { version: 1, signer: 0, fault: Fault::Ok }; 3];
    for (i, f) in files.iter_mut().enumerate() {
        f.version = 1 + rng.below(3) as u64;
        f.signer = if rotated[i] { NEW[i] } else { OLD[i] };
    }
    // Zero, one or two roles depart from a valid default (wrong signer or a fault),
    // so most signed files repeat and come from the cache.
    let changes = match rng.below(10) {
        0..=2 => 0,
        3..=8 => 1,
        _ => 2,
    };
    for _ in 0..changes {
        let i = rng.below(3);
        if rng.chance(35) {
            files[i].signer = if rng.chance(70) {
                if rotated[i] { OLD[i] } else { NEW[i] }
            } else {
                9
            };
        } else {
            files[i].fault = *rng.pick(&FAULTS);
        }
    }
    // The timestamp is never bound by a listing, so Binding/Version do not apply.
    if matches!(files[0].fault, Fault::Binding | Fault::Version) {
        files[0].fault = Fault::Ok;
    }
    Scenario {
        floors: [rng.below(4) as u64, rng.below(4) as u64, rng.below(4) as u64],
        now: if rng.chance(10) { T0 - CLOCK_SKEW - 1 } else { NOW },
        root,
        files,
    }
}

/// The expected outcome: floors (version, issued) after success, or the error and
/// whether the failure carries progress (and that progress's floors).
#[derive(Debug, PartialEq, Eq)]
enum Outcome {
    Accepted([(u64, u64); 3]),
    Refused(Error, Option<[(u64, u64); 3]>),
}

/// Predicts `update` from the parameters alone, following D-091's workflow rules.
fn oracle(s: &Scenario) -> Outcome {
    let mut floors: [(u64, u64); 3] = s.floors.map(|v| (v, if v == 0 { 0 } else { T0 }));
    let clock_ok = |issued: u64| s.now + CLOCK_SKEW >= issued;
    let trusted_time = floors.iter().map(|f| f.1).max().unwrap_or(0).max(T0 - 10 * DAY);
    if !clock_ok(trusted_time) {
        return Outcome::Refused(Error::Clock, None);
    }
    let mut keys = OLD;
    let mut progressed = false;
    let mut root_expires = T0 + 365 * DAY;
    match s.root {
        RootVariant::None => {}
        RootVariant::MissingOldThreshold => return Outcome::Refused(Error::RootRotation, None),
        RootVariant::MissingOwnThreshold => return Outcome::Refused(Error::Signature(Role::Root), None),
        RootVariant::WrongVersion => return Outcome::Refused(Error::Version(Role::Root), None),
        RootVariant::OtherRepository => return Outcome::Refused(Error::Repository(Role::Root), None),
        RootVariant::IssuedInFuture => {
            if !clock_ok(NOW + CLOCK_SKEW + DAY) {
                return Outcome::Refused(Error::Clock, None);
            }
            progressed = true;
        }
        variant => {
            progressed = true;
            if variant == RootVariant::Expired {
                root_expires = NOW;
            }
            let rotated = match variant {
                RootVariant::RotateTimestamp => Some(0),
                RootVariant::RotateSnapshot => Some(1),
                RootVariant::RotateTargets => Some(2),
                _ => None,
            };
            if let Some(i) = rotated {
                keys[i] = NEW[i];
                if i < 2 {
                    floors = [(0, 0); 3];
                }
            }
        }
    }
    let refuse = |e: Error, floors: [(u64, u64); 3]| Outcome::Refused(e, progressed.then_some(floors));
    if s.now >= root_expires {
        return refuse(Error::Expired(Role::Root), floors);
    }
    let [ts, sn, tg] = s.files;
    // Timestamp.
    if ts.fault == Fault::Missing {
        return refuse(Error::Missing(Role::Timestamp), floors);
    }
    if ts.signer != keys[0] {
        return refuse(Error::Signature(Role::Timestamp), floors);
    }
    if ts.fault == Fault::OtherRepository {
        return refuse(Error::Repository(Role::Timestamp), floors);
    }
    if ts.version < floors[0].0 {
        return refuse(Error::Rollback(Role::Timestamp), floors);
    }
    if sn.version < floors[1].0 {
        return refuse(Error::Rollback(Role::Snapshot), floors);
    }
    if !clock_ok(issued(ts.fault)) {
        return refuse(Error::Clock, floors);
    }
    if s.now >= expires(ts.fault) {
        return refuse(Error::Expired(Role::Timestamp), floors);
    }
    // Snapshot, then targets: the same order of checks.
    for (i, f) in [(1, sn), (2, tg)] {
        let role = ROLES[i];
        let checks = [
            (f.fault == Fault::Missing, Error::Missing(role)),
            (f.fault == Fault::Binding, Error::Binding(role)),
            (f.signer != keys[i], Error::Signature(role)),
            (f.fault == Fault::OtherRepository, Error::Repository(role)),
            (f.fault == Fault::Version, Error::Version(role)),
            (i == 1 && tg.version < floors[2].0, Error::Rollback(Role::Targets)),
            (!clock_ok(issued(f.fault)), Error::Clock),
            (s.now >= expires(f.fault), Error::Expired(role)),
        ];
        if let Some((_, e)) = checks.iter().find(|(failed, _)| *failed) {
            return refuse(*e, floors);
        }
    }
    for (i, f) in s.files.iter().enumerate() {
        floors[i] = (f.version, floors[i].1.max(issued(f.fault)));
    }
    Outcome::Accepted(floors)
}

fn observed(result: &Result<TrustedState, repo_trust::Failure>) -> Outcome {
    let floors = |s: &TrustedState| ROLES.map(|r| (s.floor(r).version, s.floor(r).issued));
    match result {
        Ok(state) => Outcome::Accepted(floors(state)),
        Err(f) => Outcome::Refused(f.error, f.progress.as_deref().map(floors)),
    }
}

pub(super) fn workflow(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let mut world = World::new();
    let packages = fx::packages(&world.keys, &mut world.files);
    for i in 0..count {
        let scenario = generate(rng);
        let state = world.state(scenario.floors);
        let mut repo = world.repository(&scenario, &packages);
        let result = repo_trust::update(&state, &mut repo, scenario.now);
        let expected = oracle(&scenario);
        let got = observed(&result);
        if got != expected {
            return Err(format!("workflow {}: {:?}: expected {:?}, got {:?}", i, scenario, expected, got));
        }
        if let Ok(new) = &result {
            *accepted += 1;
            let root_version = new.root().header.version;
            let want = if scenario.root == RootVariant::None { 1 } else { 2 };
            if root_version != want || new.targets(scenario.now).map(|t| t.packages.len()) != Ok(packages.len()) {
                return Err(format!("workflow {}: accepted state is incomplete: {:?}", i, scenario));
            }
            if i % 64 == 0 && TrustedState::load(&new.to_bytes()).as_ref() != Ok(new) {
                return Err(format!("workflow {}: accepted state does not reload: {:?}", i, scenario));
            }
        }
        if let Err(f) = &result {
            if let Some(p) = &f.progress {
                if p.root().header.version != 2 {
                    return Err(format!("workflow {}: progress without the new root: {:?}", i, scenario));
                }
            }
        }
    }
    Ok(())
}

// ------------------------------------------------------------------ mutations

/// One bit flipped in every byte of every role file; returns the number tried.
pub(super) fn mutations() -> Result<usize, String> {
    let keys = Keys::new();
    let (state, files) = fx::mutation_fixture(&keys);
    let mut tried = 0;
    for (repo, path) in &files {
        if repo_trust::update(&state, &mut repo.clone(), NOW).is_err() {
            return Err(format!("mutation fixture for {} does not verify", path));
        }
        let original = repo.files[path].clone();
        for at in 0..original.len() {
            let mut bad = repo.clone();
            let mut bytes = original.clone();
            bytes[at] ^= 1 << (at % 8);
            bad.files.insert(path.clone(), bytes);
            tried += 1;
            if repo_trust::update(&state, &mut bad, NOW).is_ok() {
                return Err(format!("mutated {} byte {} verified", path, at));
            }
        }
    }
    Ok(tried)
}
