//! The client side of repository trust (Stage 8 #9, D-091): bootstrap from a root key
//! the caller supplies, the update workflow, and the trusted state the client keeps.
//!
//! Everything is a function of (trusted state, bytes from a transport, the current
//! time supplied by the caller). The workflow follows The Update Framework's client
//! workflow, implemented from its specification text:
//!
//! 1. The clock must not be earlier than trusted metadata allows (`CLOCK_SKEW`).
//! 2. Root: fetch `metadata/root/N+1.json` until one is missing. Each new root must be
//!    signed by the threshold of the previously trusted root (else `RootRotation`)
//!    and by its own threshold, be exactly version N+1 and keep the repository name.
//!    Rotating the timestamp or snapshot keys forgets the trusted timestamp, snapshot
//!    and targets versions (fast-forward attack recovery). The final root must not be
//!    expired.
//! 3. Timestamp: signed by the root's timestamp threshold, not older than the trusted
//!    timestamp, listing a snapshot not older than the trusted one, not expired.
//! 4. Snapshot: exactly the listed length and SHA-256, signed, exactly the listed
//!    version, not older than trusted, listing targets not older than trusted, not
//!    expired. 5. Targets likewise against the snapshot's listing.
//!
//! Every accepted document's `issued` time must be at most `now + CLOCK_SKEW`. A
//! failure after a new root was accepted returns that progress, which the caller
//! should persist (as TUF persists each new root at once): a revocation then stays
//! in effect even if the rest of the update fails.
use crate::{
    json::{self, Json},
    repo_metadata::{
        exact, integer, text, Document, Error, Header, Key, MetaRef, Role, Root, RoleKeys,
        Snapshot, Targets, Timestamp, MAX_ROOT, MAX_TIMESTAMP,
    },
    repo_sign::Envelope,
    repository::{root_path, snapshot_path, targets_path, FetchError, Transport, TIMESTAMP_PATH},
};
use alloc::{
    boxed::Box,
    collections::BTreeMap,
    string::{String, ToString},
    vec::Vec,
};

/// How far `now` may lag behind a trusted `issued` time before the clock counts as
/// obviously wrong, in seconds.
pub const CLOCK_SKEW: u64 = 300;
/// Root versions one bootstrap or one update may fetch.
pub const MAX_ROOT_STEPS: u64 = 1024;
/// Largest serialised trusted state (it holds the current metadata files).
pub const MAX_STATE: usize = 24 * 1024 * 1024;
const STATE_TYPE: &str = "spam-repository-state";
const STATE_SPEC: u64 = 1;

/// A verified metadata file: its exact bytes and its document.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Verified<T> {
    pub bytes: Vec<u8>,
    pub doc: T,
}

/// The highest version (0: none) and `issued` time trusted for one role.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Floor {
    pub version: u64,
    pub issued: u64,
}

/// The complete verified metadata of the latest successful update.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Current {
    pub timestamp: Verified<Timestamp>,
    pub snapshot: Verified<Snapshot>,
    pub targets: Verified<Targets>,
}

/// What a client persists per repository (serialised with `to_bytes`/`load`).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct TrustedState {
    root: Verified<Root>,
    timestamp: Floor,
    snapshot: Floor,
    targets: Floor,
    current: Option<Current>,
}

/// A failed update. `progress` is a newer state to persist when roots were accepted
/// before the failure; `None` means the previous state stays as it was.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Failure {
    pub error: Error,
    pub progress: Option<Box<TrustedState>>,
}

fn clock(now: u64, issued: u64) -> Result<(), Error> {
    if now.saturating_add(CLOCK_SKEW) < issued {
        Err(Error::Clock)
    } else {
        Ok(())
    }
}

fn fresh(now: u64, header: &Header, role: Role) -> Result<(), Error> {
    if now >= header.expires {
        Err(Error::Expired(role))
    } else {
        Ok(())
    }
}

/// Parses a file of `T::ROLE`, checks its signatures against `keys` and its
/// repository name. Signatures are checked before the document is interpreted.
fn verify<T: Document>(bytes: Vec<u8>, keys: &RoleKeys, repository: &str) -> Result<Verified<T>, Error> {
    let envelope = Envelope::parse(&bytes, T::ROLE)?;
    if !envelope.meets(T::ROLE, keys) {
        return Err(Error::Signature(T::ROLE));
    }
    let doc = T::parse(&envelope.document)?;
    if doc.header().repository != repository {
        return Err(Error::Repository(T::ROLE));
    }
    Ok(Verified { bytes, doc })
}

fn fetch<T: Transport + ?Sized>(transport: &mut T, path: &str, max: usize, role: Role, bound: bool) -> Result<Vec<u8>, Error> {
    match transport.fetch(path, max) {
        Ok(bytes) => Ok(bytes),
        Err(FetchError::NotFound) => Err(Error::Missing(role)),
        Err(FetchError::TooLarge) if bound => Err(Error::Binding(role)),
        Err(FetchError::TooLarge) => Err(Error::Malformed(role)),
        Err(e) => Err(Error::Transport(role, e)),
    }
}

/// Accepts root version `next` after `trusted` (TUF 5.3.4–5.3.7 order).
fn next_root(trusted: &Root, bytes: Vec<u8>, next: u64, now: u64) -> Result<Verified<Root>, Error> {
    let envelope = Envelope::parse(&bytes, Role::Root)?;
    if !envelope.meets(Role::Root, &trusted.root) {
        return Err(Error::RootRotation);
    }
    let doc = Root::parse(&envelope.document)?;
    if !envelope.meets(Role::Root, &doc.root) {
        return Err(Error::Signature(Role::Root));
    }
    if doc.header.version != next {
        return Err(Error::Version(Role::Root));
    }
    if doc.header.repository != trusted.header.repository {
        return Err(Error::Repository(Role::Root));
    }
    clock(now, doc.header.issued)?;
    Ok(Verified { bytes, doc })
}

/// Bootstrap (decision 3 of D-091): the first root version, scanning upward from 1,
/// that lists `key` in its root role, carries a valid signature by `key` and meets
/// its own root threshold becomes the trust anchor; it must name `repository`, the
/// repository the caller configured (`RepositoryName` otherwise). The key always
/// comes from the caller, never from the repository. Earlier versions are read only to find it.
/// Run `update` next to walk forward to the newest root and fetch metadata.
pub fn bootstrap<T: Transport + ?Sized>(repository: &str, key: &Key, transport: &mut T, now: u64) -> Result<TrustedState, Error> {
    for version in 1..=MAX_ROOT_STEPS {
        let bytes = match fetch(transport, &root_path(version), MAX_ROOT, Role::Root, false) {
            Err(Error::Missing(_)) => return Err(Error::Anchor),
            other => other?,
        };
        let envelope = Envelope::parse(&bytes, Role::Root)?;
        let doc = Root::parse(&envelope.document)?;
        if doc.header.version != version {
            return Err(Error::Version(Role::Root));
        }
        if !doc.root.keys.contains(key) || !envelope.signed_by(Role::Root, key) {
            continue;
        }
        if !envelope.meets(Role::Root, &doc.root) {
            return Err(Error::Signature(Role::Root));
        }
        if doc.header.repository != repository {
            return Err(Error::RepositoryName);
        }
        clock(now, doc.header.issued)?;
        return Ok(TrustedState {
            root: Verified { bytes, doc },
            timestamp: Floor::default(),
            snapshot: Floor::default(),
            targets: Floor::default(),
            current: None,
        });
    }
    Err(Error::TooManyRoots)
}

fn raise(floor: Floor, header: &Header) -> Floor {
    Floor {
        version: header.version,
        issued: floor.issued.max(header.issued),
    }
}

impl TrustedState {
    pub fn root(&self) -> &Root {
        &self.root.doc
    }

    pub fn repository(&self) -> &str {
        &self.root.doc.header.repository
    }

    /// The trusted (version, issued) of the timestamp, snapshot and targets roles.
    pub fn floor(&self, role: Role) -> Floor {
        match role {
            Role::Root => Floor {
                version: self.root.doc.header.version,
                issued: self.root.doc.header.issued,
            },
            Role::Timestamp => self.timestamp,
            Role::Snapshot => self.snapshot,
            Role::Targets => self.targets,
        }
    }

    pub fn current(&self) -> Option<&Current> {
        self.current.as_ref()
    }

    /// The latest `issued` time of any trusted document.
    pub fn trusted_time(&self) -> u64 {
        [Role::Root, Role::Timestamp, Role::Snapshot, Role::Targets]
            .iter()
            .map(|r| self.floor(*r).issued)
            .max()
            .unwrap_or(0)
    }

    /// The verified targets of the last update, if the clock is plausible and none of
    /// the root, timestamp, snapshot and targets documents has expired at `now`.
    pub fn targets(&self, now: u64) -> Result<&Targets, Error> {
        clock(now, self.trusted_time())?;
        let current = self.current.as_ref().ok_or(Error::NoMetadata)?;
        fresh(now, &self.root.doc.header, Role::Root)?;
        fresh(now, &current.timestamp.doc.header, Role::Timestamp)?;
        fresh(now, &current.snapshot.doc.header, Role::Snapshot)?;
        fresh(now, &current.targets.doc.header, Role::Targets)?;
        Ok(&current.targets.doc)
    }

    /// Accepts a verified next root: rotation of the timestamp or snapshot keys
    /// forgets the timestamp, snapshot and targets floors (fast-forward recovery);
    /// current metadata stays only if it still verifies under the new root.
    fn rotate(&mut self, new: Verified<Root>) {
        let old = &self.root.doc;
        if old.timestamp.key_set() != new.doc.timestamp.key_set()
            || old.snapshot.key_set() != new.doc.snapshot.key_set()
        {
            self.timestamp = Floor::default();
            self.snapshot = Floor::default();
            self.targets = Floor::default();
            self.current = None;
        }
        self.root = new;
        if let Some(current) = self.current.take() {
            let root = &self.root.doc;
            self.current = check_current(root, current.timestamp.bytes, current.snapshot.bytes, current.targets.bytes, self)
                .and_then(|c| c.check_signatures(root).map(|()| c))
                .ok();
        }
    }

    fn check_clock(&self, now: u64) -> Result<(), Error> {
        clock(now, self.trusted_time())
    }

    /// Serialises the state: the root file, the floors and the current files.
    pub fn to_bytes(&self) -> Vec<u8> {
        let file = |bytes: &[u8]| Json::String(String::from_utf8_lossy(bytes).into_owned());
        let floor = |f: Floor| {
            let mut m = BTreeMap::new();
            m.insert("version".to_string(), Json::from_u64(f.version));
            m.insert("issued".to_string(), Json::from_u64(f.issued));
            Json::Object(m)
        };
        let mut floors = BTreeMap::new();
        floors.insert("timestamp".to_string(), floor(self.timestamp));
        floors.insert("snapshot".to_string(), floor(self.snapshot));
        floors.insert("targets".to_string(), floor(self.targets));
        let current = match &self.current {
            None => Json::Null,
            Some(c) => {
                let mut m = BTreeMap::new();
                m.insert("timestamp".to_string(), file(&c.timestamp.bytes));
                m.insert("snapshot".to_string(), file(&c.snapshot.bytes));
                m.insert("targets".to_string(), file(&c.targets.bytes));
                Json::Object(m)
            }
        };
        let mut root = BTreeMap::new();
        root.insert("type".to_string(), Json::String(STATE_TYPE.to_string()));
        root.insert("spec".to_string(), Json::from_u64(STATE_SPEC));
        root.insert("root".to_string(), file(&self.root.bytes));
        root.insert("floors".to_string(), Json::Object(floors));
        root.insert("current".to_string(), current);
        let mut bytes = json::to_string(&Json::Object(root)).into_bytes();
        bytes.push(b'\n');
        bytes
    }

    /// Re-loads a serialised state and re-validates all of it: the root must meet
    /// its own threshold; current files must verify under that root, bind to each
    /// other and match the floors. Expiry is checked on use, not here. Any problem is
    /// `Error::State`.
    pub fn load(bytes: &[u8]) -> Result<TrustedState, Error> {
        Self::load_inner(bytes).map_err(|_| Error::State)
    }

    fn load_inner(bytes: &[u8]) -> Result<TrustedState, Error> {
        if bytes.len() > MAX_STATE {
            return Err(Error::State);
        }
        let value = json::parse(bytes).map_err(|_| Error::State)?;
        let members = exact(&value, &["type", "spec", "root", "floors", "current"], Role::Root)?;
        if text(members, "type", Role::Root)? != STATE_TYPE || integer(members, "spec", Role::Root)? != STATE_SPEC {
            return Err(Error::State);
        }
        let root_bytes = text(members, "root", Role::Root)?.as_bytes().to_vec();
        let envelope = Envelope::parse(&root_bytes, Role::Root)?;
        let doc = Root::parse(&envelope.document)?;
        let floors = exact(members.get("floors").ok_or(Error::State)?, &["timestamp", "snapshot", "targets"], Role::Root)?;
        let floor = |name: &str| -> Result<Floor, Error> {
            let f = exact(floors.get(name).ok_or(Error::State)?, &["version", "issued"], Role::Root)?;
            let floor = Floor {
                version: integer(f, "version", Role::Root)?,
                issued: integer(f, "issued", Role::Root)?,
            };
            if floor.version == 0 && floor.issued != 0 {
                return Err(Error::State);
            }
            Ok(floor)
        };
        let mut state = TrustedState {
            root: Verified { bytes: root_bytes, doc },
            timestamp: floor("timestamp")?,
            snapshot: floor("snapshot")?,
            targets: floor("targets")?,
            current: None,
        };
        match members.get("current") {
            Some(Json::Null) => {}
            Some(current) => {
                let files = exact(current, &["timestamp", "snapshot", "targets"], Role::Root)?;
                let file = |name: &str| text(files, name, Role::Root).map(|t| t.as_bytes().to_vec());
                state.current = Some(check_current(
                    &state.root.doc,
                    file("timestamp")?,
                    file("snapshot")?,
                    file("targets")?,
                    &state,
                )?);
            }
            None => return Err(Error::State),
        }
        // Signatures last: every cheaper structural check has passed by now.
        if !envelope.meets(Role::Root, &state.root.doc.root) {
            return Err(Error::State);
        }
        if let Some(current) = &state.current {
            current.check_signatures(&state.root.doc)?;
        }
        Ok(state)
    }
}

/// Checks a set of current files' structure, bindings and floors against `root` and
/// `state`; the caller then checks their signatures (`Current::check_signatures`).
fn check_current(root: &Root, timestamp: Vec<u8>, snapshot: Vec<u8>, targets: Vec<u8>, state: &TrustedState) -> Result<Current, Error> {
    let current = Current {
        timestamp: unverified(timestamp, &root.header.repository)?,
        snapshot: unverified(snapshot, &root.header.repository)?,
        targets: unverified(targets, &root.header.repository)?,
    };
    let snapshot_ref = current.timestamp.doc.snapshot;
    let targets_ref = current.snapshot.doc.targets;
    let consistent = |doc: &Header, floor: Floor| doc.version == floor.version && doc.issued <= floor.issued;
    if !snapshot_ref.matches(&current.snapshot.bytes)
        || !targets_ref.matches(&current.targets.bytes)
        || current.snapshot.doc.header.version != snapshot_ref.version
        || current.targets.doc.header.version != targets_ref.version
        || !consistent(&current.timestamp.doc.header, state.timestamp)
        || !consistent(&current.snapshot.doc.header, state.snapshot)
        || !consistent(&current.targets.doc.header, state.targets)
    {
        return Err(Error::State);
    }
    Ok(current)
}

/// Parses a stored file without checking its signatures yet.
fn unverified<T: Document>(bytes: Vec<u8>, repository: &str) -> Result<Verified<T>, Error> {
    let envelope = Envelope::parse(&bytes, T::ROLE)?;
    let doc = T::parse(&envelope.document)?;
    if doc.header().repository != repository {
        return Err(Error::Repository(T::ROLE));
    }
    Ok(Verified { bytes, doc })
}

impl Current {
    fn check_signatures(&self, root: &Root) -> Result<(), Error> {
        let ok = |bytes: &[u8], role: Role| Envelope::parse(bytes, role).map(|e| e.meets(role, root.keys(role)));
        for (bytes, role) in [
            (&self.timestamp.bytes, Role::Timestamp),
            (&self.snapshot.bytes, Role::Snapshot),
            (&self.targets.bytes, Role::Targets),
        ] {
            if !ok(bytes, role)? {
                return Err(Error::Signature(role));
            }
        }
        Ok(())
    }
}

/// One update cycle. On success the returned state holds the newest root and the
/// complete current metadata; persist it. On failure, persist `progress` if present.
pub fn update<T: Transport + ?Sized>(state: &TrustedState, transport: &mut T, now: u64) -> Result<TrustedState, Failure> {
    state.check_clock(now).map_err(|error| Failure { error, progress: None })?;
    let mut work = state.clone();
    let result = update_inner(&mut work, transport, now);
    match result {
        Ok(()) => Ok(work),
        Err(error) => {
            // Only root acceptance (and the floor resets it causes) is kept on failure.
            let progress = (work.root != state.root).then(|| Box::new(work));
            Err(Failure { error, progress })
        }
    }
}

fn update_inner<T: Transport + ?Sized>(work: &mut TrustedState, transport: &mut T, now: u64) -> Result<(), Error> {
    // Root chain (TUF 5.3).
    for _ in 0..MAX_ROOT_STEPS {
        let Some(next) = work.root.doc.header.version.checked_add(1) else {
            break;
        };
        let bytes = match fetch(transport, &root_path(next), MAX_ROOT, Role::Root, false) {
            Err(Error::Missing(_)) => {
                return finish(work, transport, now);
            }
            other => other?,
        };
        let new = next_root(&work.root.doc, bytes, next, now)?;
        work.rotate(new);
    }
    // The walk ended by version exhaustion or the step bound: a further root exists
    // only in the second case.
    if work.root.doc.header.version != u64::MAX {
        return Err(Error::TooManyRoots);
    }
    finish(work, transport, now)
}

fn finish<T: Transport + ?Sized>(work: &mut TrustedState, transport: &mut T, now: u64) -> Result<(), Error> {
    let root = work.root.doc.clone();
    let name = root.header.repository.as_str();
    fresh(now, &root.header, Role::Root)?;

    // Timestamp (TUF 5.4).
    let bytes = fetch(transport, TIMESTAMP_PATH, MAX_TIMESTAMP, Role::Timestamp, false)?;
    let timestamp: Verified<Timestamp> = verify(bytes, &root.timestamp, name)?;
    let ts = &timestamp.doc;
    if ts.header.version < work.timestamp.version {
        return Err(Error::Rollback(Role::Timestamp));
    }
    if ts.snapshot.version < work.snapshot.version {
        return Err(Error::Rollback(Role::Snapshot));
    }
    clock(now, ts.header.issued)?;
    fresh(now, &ts.header, Role::Timestamp)?;

    // Snapshot (TUF 5.5), bound by the timestamp's listing.
    let listed = ts.snapshot;
    let snapshot: Verified<Snapshot> = bound(transport, &snapshot_path(listed.version), &listed, Role::Snapshot, &root.snapshot, name)?;
    let sn = &snapshot.doc;
    if sn.header.version < work.snapshot.version {
        return Err(Error::Rollback(Role::Snapshot));
    }
    if sn.targets.version < work.targets.version {
        return Err(Error::Rollback(Role::Targets));
    }
    clock(now, sn.header.issued)?;
    fresh(now, &sn.header, Role::Snapshot)?;

    // Targets (TUF 5.6), bound by the snapshot's listing.
    let listed = sn.targets;
    let targets: Verified<Targets> = bound(transport, &targets_path(listed.version), &listed, Role::Targets, &root.targets, name)?;
    let tg = &targets.doc;
    if tg.header.version < work.targets.version {
        return Err(Error::Rollback(Role::Targets));
    }
    clock(now, tg.header.issued)?;
    fresh(now, &tg.header, Role::Targets)?;

    work.timestamp = raise(work.timestamp, &timestamp.doc.header);
    work.snapshot = raise(work.snapshot, &snapshot.doc.header);
    work.targets = raise(work.targets, &targets.doc.header);
    work.current = Some(Current {
        timestamp,
        snapshot,
        targets,
    });
    Ok(())
}

/// Fetches a file whose length, digest and version a signed listing fixes.
fn bound<T: Transport + ?Sized, D: Document>(
    transport: &mut T,
    path: &str,
    listed: &MetaRef,
    role: Role,
    keys: &RoleKeys,
    name: &str,
) -> Result<Verified<D>, Error> {
    let max = usize::try_from(listed.length).map_err(|_| Error::Binding(role))?;
    let bytes = fetch(transport, path, max, role, true)?;
    if !listed.matches(&bytes) {
        return Err(Error::Binding(role));
    }
    let verified: Verified<D> = verify(bytes, keys, name)?;
    if verified.doc.header().version != listed.version {
        return Err(Error::Version(role));
    }
    Ok(verified)
}
