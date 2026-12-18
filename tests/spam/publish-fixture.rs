//! Shared by spam-unit and spam-fuzz (Stage 8 #9 part 3, D-116): publishing a
//! repository in a scratch directory with the library's publisher functions,
//! a fault hook that fails at the N-th checkpoint, and a client that verifies
//! the directory with the real client workflow (bootstrap and update over
//! `LocalDirectory`). Seeds are the fixed test seeds of repo-fixture.rs.
// Each program that includes this module uses a different part of it.
#![allow(dead_code)]
use super::repo_fixture as fx;
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
    vec::Vec,
};
use core::sync::atomic::{AtomicUsize, Ordering};
use spam::{
    fs::{self, Error, Fd},
    keyfile::Seed,
    package,
    publish_repo::{self, KeyChange, NewRoles, Report, Signing},
    repo_metadata::{Key, Role, Target},
    repo_trust::{self, TrustedState},
    repository::LocalDirectory,
};

pub const NAME: &str = "pub-test";
pub const T: u64 = fx::T0;
pub const FAR: u64 = fx::T0 + 400 * fx::DAY;

static STEP: AtomicUsize = AtomicUsize::new(0);
static FAIL: AtomicUsize = AtomicUsize::new(0);
static FAILED_AT_PENDING: core::sync::atomic::AtomicBool = core::sync::atomic::AtomicBool::new(false);
static FAIL_AFTER_TIMESTAMP: core::sync::atomic::AtomicBool = core::sync::atomic::AtomicBool::new(false);
/// The checkpoint `arm_at` fails at: an index into `LABELS` plus one (0: none).
static FAIL_LABEL: AtomicUsize = AtomicUsize::new(0);
const LABELS: [&str; 6] = ["pending-written", "targets-written", "snapshot-written", "timestamp-written", "root-written", "pending-retired"];

/// The hook: counts checkpoints and fails at the armed one (0: never).
pub fn hook(_label: &str) -> fs::Result<()> {
    let n = STEP.fetch_add(1, Ordering::Relaxed) + 1;
    if _label == "timestamp-written" && FAIL_AFTER_TIMESTAMP.swap(false, Ordering::Relaxed) {
        return Err(Error::Invalid("injected failure"));
    }
    let armed = FAIL_LABEL.load(Ordering::Relaxed);
    if armed != 0 && LABELS.get(armed - 1) == Some(&_label) {
        FAIL_LABEL.store(0, Ordering::Relaxed);
        return Err(Error::Invalid("injected failure"));
    }
    if FAIL.load(Ordering::Relaxed) == n {
        FAILED_AT_PENDING.store(_label == "pending-written", Ordering::Relaxed);
        return Err(Error::Invalid("injected failure"));
    }
    Ok(())
}

pub fn arm(at: usize) {
    FAILED_AT_PENDING.store(false, Ordering::Relaxed);
    FAIL_AFTER_TIMESTAMP.store(false, Ordering::Relaxed);
    FAIL_LABEL.store(0, Ordering::Relaxed);
    STEP.store(0, Ordering::Relaxed);
    FAIL.store(at, Ordering::Relaxed);
}

/// Arms one failure at the `timestamp-written` checkpoint: the new
/// repository.json is in place, a new root file of the release is not yet.
pub fn arm_after_timestamp() {
    arm(0);
    FAIL_AFTER_TIMESTAMP.store(true, Ordering::Relaxed);
}

/// Arms one failure at the first checkpoint named `label` (one of `LABELS`).
pub fn arm_at(label: &str) {
    arm(0);
    if let Some(i) = LABELS.iter().position(|l| *l == label) {
        FAIL_LABEL.store(i + 1, Ordering::Relaxed);
    }
}

/// Whether the armed failure hit right after the pending release was written
/// (nothing of it is in place yet).
pub fn failed_at_pending() -> bool {
    FAILED_AT_PENDING.load(Ordering::Relaxed)
}

pub fn steps() -> usize {
    STEP.load(Ordering::Relaxed)
}

pub fn seed(i: usize) -> Seed {
    Seed::from_bytes(fx::seed(i))
}

pub fn key(i: usize) -> Key {
    seed(i).public()
}

/// A scratch directory below the working directory (the runners confine it to
/// build/), recreated empty.
pub fn scratch(name: &str) -> Option<(Fd, String)> {
    let mut cwd = [0u8; 4096];
    // SAFETY: the buffer is writable for exactly its length; getcwd terminates it.
    if unsafe { sloplibc::ffi::getcwd(cwd.as_mut_ptr().cast(), cwd.len()) }.is_null() {
        return None;
    }
    let end = cwd.iter().position(|&b| b == 0)?;
    let cwd = core::str::from_utf8(&cwd[..end]).ok()?.trim_end_matches('/').to_string();
    let here = fs::absolute(if cwd.is_empty() { "/" } else { &cwd }, false).ok()?;
    let dir = here.mkdir_mode(name, 0o700).ok()?;
    Some((dir, format!("{}/{}", cwd, name)))
}

/// Removes a directory tree created by these tests (no symbolic links followed).
pub fn remove_tree(parent: &Fd, name: &str) {
    if let Ok(dir) = parent.dir(name) {
        for child in dir.children(".").unwrap_or_default() {
            let is_dir = fs::lstat(&dir, &child).map(|s| s.st_mode & sloplibc::ffi::S_IFMT == sloplibc::ffi::S_IFDIR).unwrap_or(false);
            if is_dir {
                remove_tree(&dir, &child);
            } else {
                let _ = dir.unlink(&child);
            }
        }
        if let Ok(c) = fs::cstr(name) {
            // SAFETY: terminated leaf name; removes an empty directory only.
            unsafe { sloplibc::ffi::unlinkat(parent.0, c.as_ptr(), sloplibc::ffi::AT_REMOVEDIR) };
        }
    }
}

/// The current key index of every role (one key per role, threshold 1 unless
/// `create_with` says otherwise).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Keys {
    pub root: Vec<usize>,
    pub timestamp: Vec<usize>,
    pub snapshot: Vec<usize>,
    pub targets: Vec<usize>,
    pub thresholds: [u64; 4],
}

impl Keys {
    pub fn single() -> Keys {
        Keys { root: alloc::vec![0], timestamp: alloc::vec![3], snapshot: alloc::vec![4], targets: alloc::vec![5], thresholds: [1; 4] }
    }

    pub fn of(&self, role: Role) -> &Vec<usize> {
        match role {
            Role::Root => &self.root,
            Role::Timestamp => &self.timestamp,
            Role::Snapshot => &self.snapshot,
            Role::Targets => &self.targets,
        }
    }

    pub fn of_mut(&mut self, role: Role) -> &mut Vec<usize> {
        match role {
            Role::Root => &mut self.root,
            Role::Timestamp => &mut self.timestamp,
            Role::Snapshot => &mut self.snapshot,
            Role::Targets => &mut self.targets,
        }
    }

    fn threshold(&self, role: Role) -> u64 {
        match role {
            Role::Root => self.thresholds[0],
            Role::Timestamp => self.thresholds[1],
            Role::Snapshot => self.thresholds[2],
            Role::Targets => self.thresholds[3],
        }
    }
}

pub fn expires(roles: &[Role], at: u64) -> BTreeMap<Role, u64> {
    roles.iter().map(|r| (*r, at)).collect()
}

pub fn run_with(seeds: &[usize], f: impl FnOnce(&[&Seed]) -> fs::Result<Report>) -> fs::Result<Report> {
    let owned: Vec<Seed> = seeds.iter().map(|&i| seed(i)).collect();
    let refs: Vec<&Seed> = owned.iter().collect();
    f(&refs)
}

/// `create` with `keys`, every document dated `FAR`, signed by `seeds`.
pub fn create(dir: &str, keys: &Keys, seeds: &[usize], now: u64) -> fs::Result<Report> {
    let repo = publish_repo::open(dir, true)?;
    let mut roles = BTreeMap::new();
    for role in spam::publish::ORDER {
        roles.insert(role, (keys.of(role).iter().map(|&i| key(i)).collect(), keys.threshold(role)));
    }
    let all = expires(&spam::publish::ORDER, FAR);
    run_with(seeds, |s| publish_repo::create(&repo, NAME, &NewRoles { keys: roles }, &Signing { expires: &all, seeds: s, now, hook }))
}

/// A signed archive `NAME VERSION` (publisher seed `fx::PUBLISHER`).
pub fn archive(name: &str, version: &str, depends: &str) -> Vec<u8> {
    archive_for(name, version, depends, &["x86_64"]).unwrap()
}

/// A signed archive for the given architecture list; None if the package
/// format itself refuses the list.
pub fn archive_for(name: &str, version: &str, depends: &str, architectures: &[&str]) -> Option<Vec<u8>> {
    let list: Vec<String> = architectures.iter().map(|a| format!("'{}'", a)).collect();
    let metadata = format!(
        "[package]\nname = '{}'\nversion = '{}'\narchitecture = [{}]\ndescription = 'Publish test {}'\nlicense = 'MIT'\nmaintainer = 'Slopinux tests'\n[dependencies]\nruntime = [{}]\nbuild = []\noptional = []\n",
        name, version, list.join(", "), name, depends
    );
    let entries = alloc::vec![package::Entry {
        path: format!("{}-{}", name, version),
        mode: 0o644,
        content: package::Content::File(format!("{} {}\n", name, version).into_bytes()),
    }];
    package::build(&metadata, &entries, &fx::seed(fx::PUBLISHER)).ok()
}

pub fn publish(dir: &str, anchor: &[u8; 32], archives: &[Vec<u8>], roles: &[Role], seeds: &[usize], now: u64) -> fs::Result<Report> {
    publish_dated(dir, anchor, archives, &expires(roles, FAR), seeds, now)
}

/// `publish` with an expiry date of its own for each document it creates.
pub fn publish_dated(dir: &str, anchor: &[u8; 32], archives: &[Vec<u8>], dates: &BTreeMap<Role, u64>, seeds: &[usize], now: u64) -> fs::Result<Report> {
    let repo = publish_repo::open(dir, false)?;
    let mut entries = Vec::new();
    for a in archives {
        entries.push((publish_repo::entry_for(a, &[key(fx::PUBLISHER)])?, a.clone()));
    }
    run_with(seeds, |s| publish_repo::publish(&repo, anchor, entries, &Signing { expires: dates, seeds: s, now, hook }))
}

pub fn sign(dir: &str, anchor: &[u8; 32], roles: &[Role], seeds: &[usize], now: u64) -> fs::Result<Report> {
    let repo = publish_repo::open(dir, false)?;
    run_with(seeds, |s| publish_repo::sign(&repo, anchor, &Signing { expires: &expires(roles, FAR), seeds: s, now, hook }))
}

/// `unpublish` (D-130) of the operands (`NAME` or `NAME@VERSION`) with
/// `(reason, dependents)`, `dependents` being `--ignore-dependents`.
pub fn unpublish(dir: &str, anchor: &[u8; 32], operands: &[&str], (reason, dependents): (&str, bool), roles: &[Role], seeds: &[usize], now: u64) -> fs::Result<Report> {
    let repo = publish_repo::open(dir, false)?;
    let list: Vec<spam::publish::Unpublish> = operands.iter().filter_map(|o| spam::publish::Unpublish::parse(o)).collect();
    let removal = publish_repo::Removal { operands: &list, reason, dependents };
    run_with(seeds, |s| publish_repo::unpublish(&repo, anchor, &removal, &Signing { expires: &expires(roles, FAR), seeds: s, now, hook }))
}

/// `repo clean` (D-130).
pub fn clean(dir: &str, anchor: &[u8; 32], now: u64) -> fs::Result<publish_repo::Cleaned> {
    let repo = publish_repo::open(dir, false)?;
    publish_repo::clean(&repo, anchor, now, hook)
}

/// The client's current targets (after `client`), with the removal records.
pub fn targets(dir: &str, anchor: &[u8; 32], now: u64) -> Option<spam::repo_metadata::Targets> {
    let (state, _) = client(dir, anchor, None, now).ok()?;
    state.targets(now).ok().cloned()
}

/// A key change by seed index: in `role`, seed `old`'s key is replaced by seed `new`'s.
#[derive(Clone, Copy)]
pub struct Change {
    pub role: Role,
    pub old: usize,
    pub new: usize,
}

pub fn rotate(dir: &str, anchor: &[u8; 32], change: Change, roles: &[Role], seeds: &[usize], now: u64) -> fs::Result<Report> {
    rotate_until(dir, anchor, change, roles, seeds, now, FAR)
}

/// `rotate` with every new document dated to expire at `until`.
pub fn rotate_until(dir: &str, anchor: &[u8; 32], change: Change, roles: &[Role], seeds: &[usize], now: u64, until: u64) -> fs::Result<Report> {
    let repo = publish_repo::open(dir, false)?;
    run_with(seeds, |s| {
        let change = KeyChange { role: change.role, old: key(change.old), new: key(change.new) };
        publish_repo::rotate(&repo, anchor, &change, &Signing { expires: &expires(roles, until), seeds: s, now, hook })
    })
}

/// The client: bootstraps from `anchor` (or continues from `state`) and updates;
/// returns the new state and the (name, version) of every targets entry.
pub fn client(dir: &str, anchor: &[u8; 32], state: Option<&TrustedState>, now: u64) -> Result<(TrustedState, Vec<(String, String)>), spam::repo_metadata::Error> {
    let mut t = LocalDirectory::open(dir).map_err(|e| spam::repo_metadata::Error::Transport(Role::Root, e))?;
    let start = match state {
        Some(s) => s.clone(),
        None => repo_trust::bootstrap(NAME, anchor, &mut t, now)?,
    };
    let update = repo_trust::update(&start, &mut t, now);
    update.result?;
    let names = update.state.targets(now)?.packages.iter().map(|p: &Target| (p.name.clone(), p.version.clone())).collect();
    Ok((update.state, names))
}

/// One update as a real client does it: the state to persist is kept whatever
/// the result (D-091 "Persisting").
pub fn client_persisting(dir: &str, anchor: &[u8; 32], state: Option<&TrustedState>, now: u64) -> (Option<TrustedState>, Result<(), spam::repo_metadata::Error>) {
    let Ok(mut t) = LocalDirectory::open(dir) else {
        return (state.cloned(), Err(spam::repo_metadata::Error::Missing(Role::Root)));
    };
    let start = match state {
        Some(s) => s.clone(),
        None => match repo_trust::bootstrap(NAME, anchor, &mut t, now) {
            Ok(s) => s,
            Err(e) => return (None, Err(e)),
        },
    };
    let update = repo_trust::update(&start, &mut t, now);
    let result = update.result;
    (Some(update.state), result)
}
