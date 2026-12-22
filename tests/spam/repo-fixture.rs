//! Shared repository-metadata test data (D-091): fixed test seeds that are never
//! production keys, an in-memory transport and builders for signed repositories.
#![allow(dead_code)]
use alloc::{
    collections::BTreeMap,
    string::{String, ToString},
    vec::Vec,
};
use spam::{
    package,
    repo_trust::{self, TrustedState},
    repo_metadata::{Document, Error, Header, Key, MetaRef, Role, RoleKeys, Root, Snapshot, Target, Targets, Timestamp},
    repo_sign,
    repository::{self, FetchError, Transport},
};

/// 2027-01-15, a fixed reference time; documents are issued at T0 unless stated.
pub const T0: u64 = 1_800_000_000;
pub const DAY: u64 = 86_400;
pub const NOW: u64 = T0 + 3600;
pub const NAME: &str = "slopinux-test";

/// Test seed number `i` (test data only).
pub fn seed(i: usize) -> [u8; 32] {
    let mut s = [0x5cu8; 32];
    s[0] = 0xa7;
    s[1] = i as u8;
    s
}

/// Public keys of seeds 0..16, derived once.
pub struct Keys(Vec<Key>);

impl Keys {
    pub fn new() -> Keys {
        Keys((0..16).map(|i| repo_sign::public_key(&seed(i))).collect())
    }

    pub fn key(&self, i: usize) -> Key {
        self.0[i]
    }

    pub fn role(&self, idx: &[usize], threshold: u64) -> RoleKeys {
        RoleKeys {
            keys: idx.iter().map(|&i| self.0[i]).collect(),
            threshold,
        }
    }
}

/// An in-memory repository; counts fetches so tests can see what was read.
#[derive(Clone, Default)]
pub struct Repo {
    pub files: BTreeMap<String, Vec<u8>>,
    pub fetches: usize,
}

impl Transport for Repo {
    fn fetch(&mut self, path: &str, max: usize) -> Result<Vec<u8>, FetchError> {
        self.fetches += 1;
        match self.files.get(path) {
            None => Err(FetchError::NotFound),
            Some(bytes) if bytes.len() > max => Err(FetchError::TooLarge),
            Some(bytes) => Ok(bytes.clone()),
        }
    }
}

/// One update as success-or-error: the new state, or the error (the state to persist
/// after a failure is checked where a test needs it, through `repo_trust::update`).
pub fn updated<T: Transport + ?Sized>(state: &TrustedState, transport: &mut T, now: u64) -> Result<TrustedState, Error> {
    let update = repo_trust::update(state, transport, now);
    update.result.map(|()| update.state)
}

/// The SHA-256 of root version `version` in `repo`: what a user gets out of band.
pub fn anchor(repo: &Repo, version: u64) -> [u8; 32] {
    package::sha256(&repo.files[&repository::root_path(version)])
}

pub fn header(version: u64, issued: u64, expires: u64) -> Header {
    Header {
        repository: NAME.to_string(),
        version,
        issued,
        expires,
    }
}

pub fn sign<T: Document + PartialEq>(doc: &T, signers: &[usize]) -> Vec<u8> {
    let seeds: Vec<[u8; 32]> = signers.iter().map(|&i| seed(i)).collect();
    repo_sign::sign(doc, &seeds).unwrap()
}

/// The standard root: root keys {0,1,2} threshold 2, timestamp {3}, snapshot {4},
/// targets {5,6} threshold 1. Publisher key 7; 8–15 are spare or unknown keys.
pub fn standard_root(keys: &Keys, version: u64) -> Root {
    Root {
        header: header(version, T0 - 10 * DAY, T0 + 365 * DAY),
        root: keys.role(&[0, 1, 2], 2),
        timestamp: keys.role(&[3], 1),
        snapshot: keys.role(&[4], 1),
        targets: keys.role(&[5, 6], 1),
    }
}

pub const ROOT_SIGNERS: [usize; 2] = [0, 1];
pub const PUBLISHER: usize = 7;

pub const METADATA: &str = "[package]\nname = 'fixture'\nversion = '1.2.3'\narchitecture = ['x86_64']\ndescription = 'Test package'\nlicense = 'MIT'\nmaintainer = 'Slopinux tests'\nprovides = ['greeting@1.0.0']\n[dependencies]\nruntime = ['libgreet@>=1.0.0']\nbuild = []\noptional = []\n";

/// A signed test archive of `fixture` at `version`, signed by seed `signer`.
pub fn archive(version: &str, signer: usize) -> Vec<u8> {
    let metadata = METADATA.replace("'1.2.3'", &alloc::format!("'{}'", version));
    let entries = alloc::vec![package::Entry {
        path: "hello".to_string(),
        mode: 0o644,
        content: package::Content::File(alloc::format!("fixture {}\n", version).into_bytes()),
    }];
    package::build(&metadata, &entries, &seed(signer)).unwrap()
}

pub fn package_path(version: &str) -> String {
    alloc::format!("packages/fixture-{}.slpkg", version)
}

/// Archives of fixture 1.0.0 and 1.2.3 in `repo` and their targets entries.
pub fn packages(keys: &Keys, repo: &mut Repo) -> Vec<Target> {
    let mut out = Vec::new();
    for version in ["1.0.0", "1.2.3"] {
        let bytes = archive(version, PUBLISHER);
        let path = package_path(version);
        out.push(repository::describe(&bytes, &path, &[keys.key(PUBLISHER)]).unwrap());
        repo.files.insert(path, bytes);
    }
    out
}

/// One published repository version.
#[derive(Clone)]
pub struct Release {
    pub timestamp: u64,
    pub snapshot: u64,
    pub targets: u64,
    pub issued: u64,
    pub expires: [u64; 3],
    pub signers: [Vec<usize>; 3],
    pub packages: Vec<Target>,
}

impl Release {
    pub fn new(version: u64, packages: Vec<Target>) -> Release {
        Release {
            timestamp: version,
            snapshot: version,
            targets: version,
            issued: T0,
            expires: [T0 + DAY, T0 + 7 * DAY, T0 + 30 * DAY],
            signers: [alloc::vec![3], alloc::vec![4], alloc::vec![5]],
            packages,
        }
    }

    pub fn targets_doc(&self) -> Targets {
        Targets {
            header: header(self.targets, self.issued, self.expires[2]),
            packages: self.packages.clone(),
            recipes: Vec::new(),
            unread: Vec::new(),
            removed: Vec::new(),
        }
    }

    /// Writes targets, snapshot and timestamp files; returns their bytes.
    pub fn publish(&self, repo: &mut Repo) -> [Vec<u8>; 3] {
        let targets = sign(&self.targets_doc(), &self.signers[2]);
        let snapshot = sign(
            &Snapshot {
                header: header(self.snapshot, self.issued, self.expires[1]),
                targets: MetaRef::describe(self.targets, &targets),
            },
            &self.signers[1],
        );
        let timestamp = sign(
            &Timestamp {
                header: header(self.timestamp, self.issued, self.expires[0]),
                snapshot: MetaRef::describe(self.snapshot, &snapshot),
            },
            &self.signers[0],
        );
        repo.files.insert(repository::targets_path(self.targets), targets.clone());
        repo.files.insert(repository::snapshot_path(self.snapshot), snapshot.clone());
        repo.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp.clone());
        [timestamp, snapshot, targets]
    }
}

pub fn put_root(repo: &mut Repo, root: &Root, signers: &[usize]) -> Vec<u8> {
    let bytes = sign(root, signers);
    repo.files.insert(repository::root_path(root.header.version), bytes.clone());
    bytes
}

/// A repository with the standard root v1 and release 1 of both packages.
pub fn standard(keys: &Keys) -> (Repo, Release) {
    let mut repo = Repo::default();
    put_root(&mut repo, &standard_root(keys, 1), &ROOT_SIGNERS);
    let release = Release::new(1, packages(keys, &mut repo));
    release.publish(&mut repo);
    (repo, release)
}

/// Re-encodes `bytes` (an envelope of `role`) with its document text changed by `f`
/// but the original signatures kept.
pub fn tamper(bytes: &[u8], role: Role, f: impl Fn(&str) -> String) -> Vec<u8> {
    let mut envelope = repo_sign::Envelope::parse(bytes, role).unwrap();
    envelope.document = f(&envelope.document);
    envelope.to_bytes()
}

/// A trusted state at release 1 and the role files a mutation test corrupts, each in
/// a repository that differs from the trusted one by that file's change only, and in
/// which every signature of that file is needed: root v2 signed by exactly the root
/// threshold (2 of {0,1,2}), a timestamp role {3,8} with threshold 2 signed by both,
/// snapshot and targets of release 2 bound by that timestamp.
pub fn mutation_fixture(keys: &Keys) -> (TrustedState, Vec<(Repo, String)>) {
    let mut root = standard_root(keys, 1);
    root.timestamp = keys.role(&[3, 8], 2);
    let mut repo = Repo::default();
    put_root(&mut repo, &root, &ROOT_SIGNERS);
    let mut release = Release::new(1, packages(keys, &mut repo));
    release.signers[0] = alloc::vec![3, 8];
    release.publish(&mut repo);
    let mut base = repo.clone();
    let state = repo_trust::bootstrap(NAME, &anchor(&base, 1), &mut base, NOW).unwrap();
    let state = updated(&state, &mut base, NOW).unwrap();
    let mut rooted = repo.clone();
    root.header.version = 2;
    put_root(&mut rooted, &root, &ROOT_SIGNERS);
    let mut released = repo;
    release.timestamp = 2;
    release.snapshot = 2;
    release.targets = 2;
    release.publish(&mut released);
    let files = alloc::vec![
        (rooted, repository::root_path(2)),
        (released.clone(), repository::TIMESTAMP_PATH.to_string()),
        (released.clone(), repository::snapshot_path(2)),
        (released, repository::targets_path(2)),
    ];
    (state, files)
}

/// `repo` (a `mutation_fixture` release-2 repository) with the snapshot or targets
/// file at `path` replaced by `bytes` and every listing above it re-signed by the
/// legitimate keys, so that only that file's own signatures can refuse it.
pub fn relisted(repo: &Repo, path: &str, bytes: Vec<u8>) -> Repo {
    let mut out = repo.clone();
    let mut snapshot = bytes.clone();
    if path == repository::targets_path(2) {
        snapshot = sign(
            &Snapshot {
                header: header(2, T0, T0 + 7 * DAY),
                targets: MetaRef::describe(2, &bytes),
            },
            &[4],
        );
        out.files.insert(repository::snapshot_path(2), snapshot.clone());
    }
    let timestamp = sign(
        &Timestamp {
            header: header(2, T0, T0 + DAY),
            snapshot: MetaRef::describe(2, &snapshot),
        },
        &[3, 8],
    );
    out.files.insert(path.to_string(), bytes);
    out.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp);
    out
}
