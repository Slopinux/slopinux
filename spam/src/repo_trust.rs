//! The client side of repository trust (Stage 8 #9, D-091): bootstrap from the root
//! file hash the caller supplies, the update workflow, and the trusted state the client keeps.
//!
//! Everything is a function of (trusted state, bytes from a transport, the current
//! time supplied by the caller). The workflow follows The Update Framework's client
//! workflow, implemented from its specification text:
//!
//! 1. The clock must not be earlier than trusted metadata allows (`CLOCK_SKEW`).
//! 2. Root: fetch `metadata/root/N+1.json` until one is missing. Each new root must be
//!    signed by the threshold of the previously trusted root (else `RootRotation`)
//!    and by its own threshold, be exactly version N+1 and keep the repository name.
//!    The final root must not be expired. Then fast-forward attack recovery: if a key
//!    trusted for the timestamp or snapshot role under the root the floors were last
//!    confirmed with is no longer trusted for that role, the trusted timestamp,
//!    snapshot and targets files and versions are forgotten. Adding keys resets nothing.
//! 3. Timestamp: signed by the root's timestamp threshold, not older than the trusted
//!    timestamp, not expired. A version equal to the trusted one means no change: the
//!    new file is discarded and the trusted timestamp is used. Otherwise the snapshot
//!    it names must not go backward (`forward`): not below the snapshot the latest
//!    accepted timestamp named (kept even when a root change drops that file), the
//!    trusted snapshot or the snapshot floor, and at an equal version the very same file.
//! 4. Snapshot: if the trusted snapshot is exactly the file the timestamp lists, it is
//!    used; otherwise the listed file is fetched and must have exactly the listed
//!    length and SHA-256, be signed, be exactly the listed version, not be older than
//!    trusted, and name targets that do not go backward from the targets the latest
//!    accepted snapshot named, the trusted targets or the targets floor (`forward`).
//!    It must not be expired.
//!    5. Targets likewise against the snapshot's listing.
//!
//! Every newly accepted document's `issued` time must be at most `now + CLOCK_SKEW`.
//!
//! **Persisting.** `update` always returns an `Update` whose `state` is the state to
//! persist, whatever the outcome: every step TUF persists at once (each accepted root,
//! the recovery reset, the accepted timestamp, the accepted snapshot) is in it even if
//! a later step fails, so a revocation or a raised version floor can never be lost by
//! a caller that saves only on success. `Update` and `TrustedState` are `#[must_use]`.
use crate::{
    json::{self, Json},
    package,
    repo_metadata::{
        exact, hex, integer, meta_ref, meta_ref_json, text, unhex, Document, Error, Header, Key, MetaRef, Role, Root, RoleKeys,
        Snapshot, Targets, Timestamp, MAX_ROLE_KEYS, MAX_ROOT, MAX_TIMESTAMP,
    },
    repo_sign::Envelope,
    repository::{root_path, snapshot_path, targets_path, FetchError, Transport, TIMESTAMP_PATH},
};
use alloc::{
    collections::BTreeMap,
    string::{String, ToString},
    vec::Vec,
};

/// How far `now` may lag behind a trusted `issued` time before the clock counts as
/// obviously wrong, in seconds (owner-approved, D-091).
pub const CLOCK_SKEW: u64 = 300;
/// Root versions one bootstrap or one update may fetch.
pub const MAX_ROOT_STEPS: u64 = 1024;
/// Largest serialised trusted state (it holds the trusted metadata files).
pub const MAX_STATE: usize = 24 * 1024 * 1024;
const STATE_TYPE: &str = "spam-repository-state";
/// The trusted-state format (owner answer to question 193, D-091): `references` is
/// always written; a state written by an earlier build has none and is read as
/// having the references its stored parent files name.
const STATE_SPEC: u64 = 1;
const STATE_FIELDS: [&str; 6] = ["type", "spec", "root", "recovery", "floors", "files"];
const STATE_FIELDS_REFERENCES: [&str; 7] = ["type", "spec", "root", "recovery", "floors", "files", "references"];

/// A verified metadata file: its exact bytes, their length and SHA-256, its document.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Verified<T> {
    pub bytes: Vec<u8>,
    pub doc: T,
    /// `MetaRef::describe` of `bytes` at the document's version.
    pub reference: MetaRef,
}

impl<T: Document> Verified<T> {
    fn new(bytes: Vec<u8>, doc: T) -> Verified<T> {
        let reference = MetaRef::describe(doc.header().version, &bytes);
        Verified { bytes, doc, reference }
    }
}

/// The highest version (0: none) and `issued` time trusted for one role.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Floor {
    pub version: u64,
    pub issued: u64,
}

/// The complete verified metadata of the latest successful update.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Current<'a> {
    pub timestamp: &'a Verified<Timestamp>,
    pub snapshot: &'a Verified<Snapshot>,
    pub targets: &'a Verified<Targets>,
}

/// The timestamp and snapshot keys of the root under which the version floors were
/// last confirmed: the reference of fast-forward recovery (step 2 above).
#[derive(Clone, Debug, PartialEq, Eq)]
struct RecoveryKeys {
    timestamp: Vec<Key>,
    snapshot: Vec<Key>,
}

impl RecoveryKeys {
    fn of(root: &Root) -> RecoveryKeys {
        RecoveryKeys {
            timestamp: root.timestamp.keys.clone(),
            snapshot: root.snapshot.keys.clone(),
        }
    }

    /// Whether `root` no longer trusts some key of these for the same role.
    fn removed_in(&self, root: &Root) -> bool {
        self.timestamp.iter().any(|k| !root.timestamp.keys.contains(k))
            || self.snapshot.iter().any(|k| !root.snapshot.keys.contains(k))
    }
}

/// What a client persists per repository (serialised with `to_bytes`/`load`): the
/// root, the recovery reference, per-role version floors, the latest accepted file
/// of each role and the snapshot and targets references the latest accepted timestamp
/// and snapshot named. The three files need not belong together: a failed update can
/// leave a newer timestamp and snapshot than targets (TUF persists each file on its
/// own); only a bound triple is usable (`current`). The references outlive a parent
/// file dropped after a root change and are forgotten only by the recovery reset.
#[must_use]
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct TrustedState {
    root: Verified<Root>,
    recovery: RecoveryKeys,
    timestamp: Floor,
    snapshot: Floor,
    targets: Floor,
    timestamp_file: Option<Verified<Timestamp>>,
    snapshot_file: Option<Verified<Snapshot>>,
    targets_file: Option<Verified<Targets>>,
    /// The snapshot reference of the latest accepted timestamp.
    named_snapshot: Option<MetaRef>,
    /// The targets reference of the latest accepted snapshot.
    named_targets: Option<MetaRef>,
}

/// The result of one update. `state` is always the state to persist (the previous
/// state when nothing was accepted); `result` says whether the update completed.
#[must_use = "persist `state` after every update, whatever `result` is"]
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Update {
    pub state: TrustedState,
    pub result: Result<(), Error>,
}

pub(crate) fn clock(now: u64, issued: u64) -> Result<(), Error> {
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
pub(crate) fn verify<T: Document>(bytes: Vec<u8>, keys: &RoleKeys, repository: &str) -> Result<Verified<T>, Error> {
    let envelope = Envelope::parse(&bytes, T::ROLE)?;
    if !envelope.meets(T::ROLE, keys) {
        return Err(Error::Signature(T::ROLE));
    }
    let doc = T::parse(&envelope.document)?;
    if doc.header().repository != repository {
        return Err(Error::Repository(T::ROLE));
    }
    Ok(Verified::new(bytes, doc))
}

fn fetch<T: Transport + ?Sized>(transport: &mut T, path: &str, max: usize, role: Role, bound: bool) -> Result<Vec<u8>, Error> {
    transport.fetch(path, max).map_err(|e| fetch_error(e, role, bound))
}

fn fetch_error(e: FetchError, role: Role, bound: bool) -> Error {
    match e {
        FetchError::NotFound => Error::Missing(role),
        FetchError::TooLarge if bound => Error::Binding(role),
        FetchError::TooLarge => Error::Malformed(role),
        // Only `fetch_listed` gives it: the same result as a wrong file read
        // locally, which fails the listing's check.
        FetchError::Mismatch => Error::Binding(role),
        e => Error::Transport(role, e),
    }
}

/// Accepts root version `next` after `trusted` (TUF 5.3.4–5.3.7 order).
pub(crate) fn next_root(trusted: &Root, bytes: Vec<u8>, next: u64, now: u64) -> Result<Verified<Root>, Error> {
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
    Ok(Verified::new(bytes, doc))
}

/// Bootstrap (owner decision 3 of D-091 as revised on 2026-12-06): the caller
/// supplies the repository name it configured and the SHA-256 of one specific root
/// metadata file, both obtained from a trusted place; no key comes from the caller
/// and none from the repository. Root versions are read from 1 upward and only
/// hashed until one file's SHA-256 equals `root_sha256` exactly; files before it are
/// never parsed. That file is the trust anchor: it must be the version its path
/// names (`Version`), meet its own root threshold (`Signature(Root)`), name
/// `repository` (`RepositoryName`) and not be issued in the future (`Clock`). The
/// hash fixes the anchor's whole content, so the repository can only fail the
/// bootstrap (by hiding or replacing the file: `Anchor`), never steer it to another
/// root. The anchor may be expired: `update` walks forward from it to the newest
/// root, and only that final root must be unexpired (TUF 5.3).
pub fn bootstrap<T: Transport + ?Sized>(repository: &str, root_sha256: &[u8; 32], transport: &mut T, now: u64) -> Result<TrustedState, Error> {
    for version in 1..=MAX_ROOT_STEPS {
        let bytes = match fetch(transport, &root_path(version), MAX_ROOT, Role::Root, false) {
            Err(Error::Missing(_)) => return Err(Error::Anchor),
            other => other?,
        };
        if package::sha256(&bytes) != *root_sha256 {
            continue;
        }
        let envelope = Envelope::parse(&bytes, Role::Root)?;
        let doc = Root::parse(&envelope.document)?;
        if doc.header.version != version {
            return Err(Error::Version(Role::Root));
        }
        if !envelope.meets(Role::Root, &doc.root) {
            return Err(Error::Signature(Role::Root));
        }
        if doc.header.repository != repository {
            return Err(Error::RepositoryName);
        }
        clock(now, doc.header.issued)?;
        return Ok(TrustedState::anchored(Verified::new(bytes, doc)));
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
    fn anchored(root: Verified<Root>) -> TrustedState {
        TrustedState {
            recovery: RecoveryKeys::of(&root.doc),
            root,
            timestamp: Floor::default(),
            snapshot: Floor::default(),
            targets: Floor::default(),
            timestamp_file: None,
            snapshot_file: None,
            targets_file: None,
            named_snapshot: None,
            named_targets: None,
        }
    }

    pub fn root(&self) -> &Root {
        &self.root.doc
    }

    pub fn repository(&self) -> &str {
        &self.root.doc.header.repository
    }

    /// The trusted (version, issued) of each role.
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

    /// The trusted timestamp, snapshot and targets files if they form one repository
    /// version: the timestamp lists exactly this snapshot and it this targets file.
    pub fn current(&self) -> Option<Current<'_>> {
        let current = Current {
            timestamp: self.timestamp_file.as_ref()?,
            snapshot: self.snapshot_file.as_ref()?,
            targets: self.targets_file.as_ref()?,
        };
        (current.timestamp.doc.snapshot == current.snapshot.reference
            && current.snapshot.doc.targets == current.targets.reference)
            .then_some(current)
    }

    /// The latest accepted targets document, whether or not it is still current or
    /// unexpired. For learning which names a repository listed (`repository::select`);
    /// never install from it.
    pub fn last_targets(&self) -> Option<&Targets> {
        self.targets_file.as_ref().map(|t| &t.doc)
    }

    /// The latest `issued` time of any trusted document.
    pub fn trusted_time(&self) -> u64 {
        [Role::Root, Role::Timestamp, Role::Snapshot, Role::Targets]
            .iter()
            .map(|r| self.floor(*r).issued)
            .max()
            .unwrap_or(0)
    }

    /// The verified targets of the last complete update, if the clock is plausible and
    /// none of the root, timestamp, snapshot and targets documents has expired at `now`.
    pub fn targets(&self, now: u64) -> Result<&Targets, Error> {
        clock(now, self.trusted_time())?;
        let current = self.current().ok_or(Error::NoMetadata)?;
        fresh(now, &self.root.doc.header, Role::Root)?;
        fresh(now, &current.timestamp.doc.header, Role::Timestamp)?;
        fresh(now, &current.snapshot.doc.header, Role::Snapshot)?;
        fresh(now, &current.targets.doc.header, Role::Targets)?;
        Ok(&current.targets.doc)
    }

    /// Keeps each trusted file only if it still meets its role's threshold under the
    /// (new) root; the floors and the named references stay either way.
    fn recheck_files(&mut self) {
        let root = &self.root.doc;
        let still = |bytes: &[u8], role: Role| Envelope::parse(bytes, role).is_ok_and(|e| e.meets(role, root.keys(role)));
        if self.timestamp_file.as_ref().is_some_and(|f| !still(&f.bytes, Role::Timestamp)) {
            self.timestamp_file = None;
        }
        if self.snapshot_file.as_ref().is_some_and(|f| !still(&f.bytes, Role::Snapshot)) {
            self.snapshot_file = None;
        }
        if self.targets_file.as_ref().is_some_and(|f| !still(&f.bytes, Role::Targets)) {
            self.targets_file = None;
        }
    }

    /// Fast-forward recovery against the final, unexpired root (TUF 5.3.11): forget
    /// the timestamp, snapshot and targets files, floors and named references (the
    /// only place they are forgotten) only if a key trusted for
    /// the timestamp or snapshot role under the recovery reference is no longer
    /// trusted for it. Either way the final root becomes the new reference.
    fn recover(&mut self) {
        if self.recovery.removed_in(&self.root.doc) {
            self.timestamp = Floor::default();
            self.snapshot = Floor::default();
            self.targets = Floor::default();
            self.timestamp_file = None;
            self.snapshot_file = None;
            self.targets_file = None;
            self.named_snapshot = None;
            self.named_targets = None;
        }
        self.recovery = RecoveryKeys::of(&self.root.doc);
    }

    fn check_clock(&self, now: u64) -> Result<(), Error> {
        clock(now, self.trusted_time())
    }

    /// Serialises the state: root, recovery keys, floors, the trusted files and the
    /// named references (always written).
    pub fn to_bytes(&self) -> Vec<u8> {
        let file = |bytes: Option<&[u8]>| match bytes {
            None => Json::Null,
            Some(bytes) => Json::String(String::from_utf8_lossy(bytes).into_owned()),
        };
        let floor = |f: Floor| {
            let mut m = BTreeMap::new();
            m.insert("version".to_string(), Json::from_u64(f.version));
            m.insert("issued".to_string(), Json::from_u64(f.issued));
            Json::Object(m)
        };
        let keys = |keys: &[Key]| Json::Array(keys.iter().map(|k| Json::String(hex(k))).collect());
        let mut floors = BTreeMap::new();
        floors.insert("timestamp".to_string(), floor(self.timestamp));
        floors.insert("snapshot".to_string(), floor(self.snapshot));
        floors.insert("targets".to_string(), floor(self.targets));
        let mut files = BTreeMap::new();
        files.insert("timestamp".to_string(), file(self.timestamp_file.as_ref().map(|f| &f.bytes[..])));
        files.insert("snapshot".to_string(), file(self.snapshot_file.as_ref().map(|f| &f.bytes[..])));
        files.insert("targets".to_string(), file(self.targets_file.as_ref().map(|f| &f.bytes[..])));
        let mut recovery = BTreeMap::new();
        recovery.insert("timestamp".to_string(), keys(&self.recovery.timestamp));
        recovery.insert("snapshot".to_string(), keys(&self.recovery.snapshot));
        let reference = |r: Option<&MetaRef>| r.map_or(Json::Null, meta_ref_json);
        let mut references = BTreeMap::new();
        references.insert("snapshot".to_string(), reference(self.named_snapshot.as_ref()));
        references.insert("targets".to_string(), reference(self.named_targets.as_ref()));
        let mut root = BTreeMap::new();
        root.insert("type".to_string(), Json::String(STATE_TYPE.to_string()));
        root.insert("spec".to_string(), Json::from_u64(STATE_SPEC));
        root.insert("root".to_string(), file(Some(&self.root.bytes)));
        root.insert("recovery".to_string(), Json::Object(recovery));
        root.insert("floors".to_string(), Json::Object(floors));
        root.insert("files".to_string(), Json::Object(files));
        root.insert("references".to_string(), Json::Object(references));
        let mut bytes = json::to_string(&Json::Object(root)).into_bytes();
        bytes.push(b'\n');
        bytes
    }

    /// Re-loads a serialised state (one without `references`, written by an earlier
    /// build, has the ones its stored parent files name, or none), treating it as
    /// untrusted input. Checked: the exact format and bounds; the stored root file
    /// against its OWN key list and threshold (nothing older is kept to chain it to);
    /// the recovery key lists; every stored timestamp, snapshot and targets file
    /// against the stored root's thresholds and repository name, at exactly its role's
    /// floor version and an `issued` time not above the floor; each named reference
    /// (`references`). Not checked: the clock and expiry (`targets` and `update` check
    /// those against the time they are given). Any problem is `Error::State`.
    pub fn load(bytes: &[u8]) -> Result<TrustedState, Error> {
        Self::load_inner(bytes).map_err(|_| Error::State)
    }

    fn load_inner(bytes: &[u8]) -> Result<TrustedState, Error> {
        if bytes.len() > MAX_STATE {
            return Err(Error::State);
        }
        let value = json::parse(bytes).map_err(|_| Error::State)?;
        // Only `references` may be absent (a state written by an earlier build).
        let fields: &[&str] = if value.get("references").is_some() { &STATE_FIELDS_REFERENCES } else { &STATE_FIELDS };
        let members = exact(&value, fields, Role::Root)?;
        if text(members, "type", Role::Root)? != STATE_TYPE || integer(members, "spec", Role::Root)? != STATE_SPEC {
            return Err(Error::State);
        }
        let root_bytes = text(members, "root", Role::Root)?.as_bytes().to_vec();
        let envelope = Envelope::parse(&root_bytes, Role::Root)?;
        let doc = Root::parse(&envelope.document)?;
        let recovery = exact(members.get("recovery").ok_or(Error::State)?, &["timestamp", "snapshot"], Role::Root)?;
        let key_list = |name: &str| -> Result<Vec<Key>, Error> {
            let items = recovery.get(name).and_then(Json::as_array).ok_or(Error::State)?;
            if items.is_empty() || items.len() > MAX_ROLE_KEYS {
                return Err(Error::State);
            }
            let mut out: Vec<Key> = Vec::with_capacity(items.len());
            for item in items {
                let key = item.as_str().and_then(unhex::<32>).ok_or(Error::State)?;
                if out.contains(&key) {
                    return Err(Error::State);
                }
                out.push(key);
            }
            Ok(out)
        };
        let recovery = RecoveryKeys {
            timestamp: key_list("timestamp")?,
            snapshot: key_list("snapshot")?,
        };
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
        let files = exact(members.get("files").ok_or(Error::State)?, &["timestamp", "snapshot", "targets"], Role::Root)?;
        let mut state = TrustedState {
            recovery,
            timestamp: floor("timestamp")?,
            snapshot: floor("snapshot")?,
            targets: floor("targets")?,
            timestamp_file: None,
            snapshot_file: None,
            targets_file: None,
            named_snapshot: None,
            named_targets: None,
            root: Verified::new(root_bytes, doc),
        };
        let name = state.root.doc.header.repository.clone();
        state.timestamp_file = stored(files.get("timestamp"), &name, state.timestamp)?;
        state.snapshot_file = stored(files.get("snapshot"), &name, state.snapshot)?;
        state.targets_file = stored(files.get("targets"), &name, state.targets)?;
        // The references the stored parent files name: all a state without
        // `references` (written by an earlier build) has.
        let parent_snapshot = state.timestamp_file.as_ref().map(|t| t.doc.snapshot);
        let parent_targets = state.snapshot_file.as_ref().map(|s| s.doc.targets);
        let (snapshot, targets) = match members.get("references") {
            None => (parent_snapshot, parent_targets),
            Some(value) => {
                let references = exact(value, &["snapshot", "targets"], Role::Root)?;
                let reference = |name: &str, role: Role| match references.get(name) {
                    Some(Json::Null) => Ok(None),
                    Some(value) => meta_ref(value, Role::Root, role).map(Some),
                    None => Err(Error::State),
                };
                (reference("snapshot", Role::Snapshot)?, reference("targets", Role::Targets)?)
            }
        };
        // Derived references are checked like stored ones, so a state that loads also
        // loads again after `to_bytes`.
        named(snapshot.as_ref(), parent_snapshot.as_ref(), state.timestamp, state.snapshot, state.snapshot_file.as_ref().map(|f| &f.reference))?;
        named(targets.as_ref(), parent_targets.as_ref(), state.snapshot, state.targets, state.targets_file.as_ref().map(|f| &f.reference))?;
        state.named_snapshot = snapshot;
        state.named_targets = targets;
        // Signatures last: every cheaper structural check has passed by now.
        let root = &state.root.doc;
        if !envelope.meets(Role::Root, &root.root) {
            return Err(Error::State);
        }
        let meets = |bytes: &[u8], role: Role| Envelope::parse(bytes, role).is_ok_and(|e| e.meets(role, root.keys(role)));
        if state.timestamp_file.as_ref().is_some_and(|f| !meets(&f.bytes, Role::Timestamp))
            || state.snapshot_file.as_ref().is_some_and(|f| !meets(&f.bytes, Role::Snapshot))
            || state.targets_file.as_ref().is_some_and(|f| !meets(&f.bytes, Role::Targets))
        {
            return Err(Error::State);
        }
        Ok(state)
    }
}

/// Checks a stored named reference (`stored`) against what else the state holds: a
/// stored parent file names exactly it (`parent`); it exists only once the parent
/// role has a floor (`parent_floor`) and is not below the child's floor
/// (`child_floor`); at the stored child's version it describes that very file
/// (`child`). With no stored parent and no reference the child floor may be anything:
/// a state written by an earlier build after its parent file was dropped has none.
fn named(stored: Option<&MetaRef>, parent: Option<&MetaRef>, parent_floor: Floor, child_floor: Floor, child: Option<&MetaRef>) -> Result<(), Error> {
    if parent.is_some() && parent != stored {
        return Err(Error::State);
    }
    if let Some(r) = stored {
        if parent_floor.version == 0 || r.version < child_floor.version || child.is_some_and(|c| c.version == r.version && c != r) {
            return Err(Error::State);
        }
    }
    Ok(())
}

/// Parses one stored file (or `null`) of role `T::ROLE` without its signatures,
/// which `load_inner` checks last: name, exact floor version, `issued` within floor.
fn stored<T: Document>(value: Option<&Json>, repository: &str, floor: Floor) -> Result<Option<Verified<T>>, Error> {
    let bytes = match value.ok_or(Error::State)? {
        Json::Null => return Ok(None),
        Json::String(text) => text.as_bytes().to_vec(),
        _ => return Err(Error::State),
    };
    let envelope = Envelope::parse(&bytes, T::ROLE)?;
    let doc = T::parse(&envelope.document)?;
    let header = doc.header();
    if header.repository != repository || header.version != floor.version || header.issued > floor.issued {
        return Err(Error::State);
    }
    Ok(Some(Verified::new(bytes, doc)))
}

/// One update cycle. The returned `state` is the state to persist whatever `result`
/// is (see the module documentation).
pub fn update<T: Transport + ?Sized>(state: &TrustedState, transport: &mut T, now: u64) -> Update {
    let mut kept = state.clone();
    let result = update_into(&mut kept, transport, now);
    Update { state: kept, result }
}

/// Runs the workflow, writing every step TUF persists into `kept` as it is accepted.
fn update_into<T: Transport + ?Sized>(kept: &mut TrustedState, transport: &mut T, now: u64) -> Result<(), Error> {
    kept.check_clock(now)?;
    // Root chain (TUF 5.3). Each accepted root is kept at once; the trusted files are
    // re-checked against the newest root even if the walk then fails.
    let before = kept.root.doc.header.version;
    let walked = walk(kept, transport, now);
    if kept.root.doc.header.version != before {
        kept.recheck_files();
    }
    walked?;
    fresh(now, &kept.root.doc.header, Role::Root)?;
    kept.recover();
    let root = kept.root.doc.clone();
    let name = root.header.repository.as_str();

    // Timestamp (TUF 5.4).
    let bytes = fetch(transport, TIMESTAMP_PATH, MAX_TIMESTAMP, Role::Timestamp, false)?;
    let new: Verified<Timestamp> = verify(bytes, &root.timestamp, name)?;
    if new.doc.header.version < kept.timestamp.version {
        return Err(Error::Rollback(Role::Timestamp));
    }
    let equal = new.doc.header.version == kept.timestamp.version;
    match &kept.timestamp_file {
        // An equal version is no change: the trusted file stays (TUF 5.4.3).
        Some(trusted) if equal => fresh(now, &trusted.doc.header, Role::Timestamp)?,
        _ => {
            let child = kept.snapshot_file.as_ref().map(|f| &f.reference);
            forward(&new.doc.snapshot, kept.named_snapshot.as_ref(), child, kept.snapshot, Role::Snapshot)?;
            clock(now, new.doc.header.issued)?;
            fresh(now, &new.doc.header, Role::Timestamp)?;
            kept.timestamp = raise(kept.timestamp, &new.doc.header);
            kept.named_snapshot = Some(new.doc.snapshot);
            kept.timestamp_file = Some(new);
        }
    }
    let listed = kept.timestamp_file.as_ref().map(|t| t.doc.snapshot).ok_or(Error::NoMetadata)?;

    // Snapshot (TUF 5.5), bound by the timestamp's listing.
    match &kept.snapshot_file {
        Some(trusted) if trusted.reference == listed => fresh(now, &trusted.doc.header, Role::Snapshot)?,
        _ => {
            let new: Verified<Snapshot> = bound(transport, &snapshot_path(listed.version), &listed, Role::Snapshot, &root.snapshot, name)?;
            if new.doc.header.version < kept.snapshot.version {
                return Err(Error::Rollback(Role::Snapshot));
            }
            let child = kept.targets_file.as_ref().map(|f| &f.reference);
            forward(&new.doc.targets, kept.named_targets.as_ref(), child, kept.targets, Role::Targets)?;
            clock(now, new.doc.header.issued)?;
            fresh(now, &new.doc.header, Role::Snapshot)?;
            kept.snapshot = raise(kept.snapshot, &new.doc.header);
            kept.named_targets = Some(new.doc.targets);
            kept.snapshot_file = Some(new);
        }
    }
    let listed = kept.snapshot_file.as_ref().map(|s| s.doc.targets).ok_or(Error::NoMetadata)?;

    // Targets (TUF 5.6), bound by the snapshot's listing.
    match &kept.targets_file {
        Some(trusted) if trusted.reference == listed => fresh(now, &trusted.doc.header, Role::Targets)?,
        _ => {
            let new: Verified<Targets> = bound(transport, &targets_path(listed.version), &listed, Role::Targets, &root.targets, name)?;
            if new.doc.header.version < kept.targets.version {
                return Err(Error::Rollback(Role::Targets));
            }
            clock(now, new.doc.header.issued)?;
            fresh(now, &new.doc.header, Role::Targets)?;
            kept.targets = raise(kept.targets, &new.doc.header);
            kept.targets_file = Some(new);
        }
    }
    Ok(())
}

/// TUF 5.4.3.2 and 5.5.5: the child reference a new parent names (`new`) must not go
/// backward from the reference the latest accepted parent named (`parent`, used even
/// if that parent has expired, its child never arrived or a root change dropped the
/// parent file), from the trusted child itself
/// (`child`) or from the child's version floor (`floor`, which survives a child file
/// dropped after a root change). Backward is a lower version, or the same version
/// naming another file (length or SHA-256 differs): one version of a role is one file.
/// `Rollback(role)` of the child's role otherwise.
fn forward(new: &MetaRef, parent: Option<&MetaRef>, child: Option<&MetaRef>, floor: Floor, role: Role) -> Result<(), Error> {
    let backward = |old: &MetaRef| new.version < old.version || (new.version == old.version && new != old);
    if new.version < floor.version || parent.is_some_and(backward) || child.is_some_and(backward) {
        return Err(Error::Rollback(role));
    }
    Ok(())
}

/// Walks the root chain from the trusted root, keeping each accepted root.
fn walk<T: Transport + ?Sized>(kept: &mut TrustedState, transport: &mut T, now: u64) -> Result<(), Error> {
    for _ in 0..MAX_ROOT_STEPS {
        let Some(next) = kept.root.doc.header.version.checked_add(1) else {
            return Ok(());
        };
        let bytes = match fetch(transport, &root_path(next), MAX_ROOT, Role::Root, false) {
            Err(Error::Missing(_)) => return Ok(()),
            other => other?,
        };
        kept.root = next_root(&kept.root.doc, bytes, next, now)?;
    }
    // The bound was reached: a further root exists unless the versions are exhausted.
    if kept.root.doc.header.version == u64::MAX {
        return Ok(());
    }
    match fetch(transport, &root_path(kept.root.doc.header.version + 1), MAX_ROOT, Role::Root, false) {
        Err(Error::Missing(_)) => Ok(()),
        _ => Err(Error::TooManyRoots),
    }
}

/// Fetches a file whose length, digest and version a signed listing fixes.
pub(crate) fn bound<T: Transport + ?Sized, D: Document>(
    transport: &mut T,
    path: &str,
    listed: &MetaRef,
    role: Role,
    keys: &RoleKeys,
    name: &str,
) -> Result<Verified<D>, Error> {
    usize::try_from(listed.length).map_err(|_| Error::Binding(role))?;
    let bytes = match transport.fetch_listed(path, listed.length, &listed.sha256) {
        Ok(bytes) => bytes,
        Err(e) => return Err(fetch_error(e, role, true)),
    };
    if !listed.matches(&bytes) {
        return Err(Error::Binding(role));
    }
    let verified: Verified<D> = verify(bytes, keys, name)?;
    if verified.doc.header().version != listed.version {
        return Err(Error::Version(role));
    }
    Ok(verified)
}
