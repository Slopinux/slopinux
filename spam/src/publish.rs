//! Releases of a signed repository (Stage 8 #9 part 3, D-116): what the
//! publisher commands `spam repo create|publish|sign|rotate-key` produce, as a
//! pure model over metadata documents (no file access; `publish_repo.rs` does the
//! I/O).
//!
//! A *release* is the set of new metadata files one command adds to a repository:
//! a subset of root N+1, targets, snapshot and timestamp (each the base version
//! plus one, or version 1 for `create`). The set is closed under the references
//! clients follow: new targets need a new snapshot, a new snapshot a new
//! timestamp. Every file is signed with `repo_sign`, so it is exactly what the
//! reader accepts (D-091).
//!
//! Required signatures. Each file must meet the threshold of its role under the
//! new root (the release's root, or the base root). When the release changes a
//! role's keys (root rotation, or a key rotation of another role), the file must
//! ALSO meet that role's threshold under the base root: a new root as TUF
//! requires (old and new threshold), and a timestamp, snapshot or targets file
//! signed by the old and the new keys so that a client that has not yet seen the
//! new root accepts it as well as one that has. This is what keeps every
//! intermediate state of the repository directory acceptable (see the write
//! order in `publish_repo.rs`).
//!
//! Key holders sign separately: a release whose thresholds are not all met is
//! kept as a pending release (`DIR/pending/`) and completed by later
//! `spam repo sign` runs. A document is created by the run that is given its
//! expiry date (owner decision 3 of D-116: dates are always explicit) and whose
//! predecessor is complete (a snapshot can only name a complete targets file,
//! since the reference covers its signatures); later runs only add signatures
//! to documents that are not yet complete, so a complete document never changes.
use crate::{
    fs::{Error, Result},
    json::{self, Json},
    package,
    repo_metadata::{disjoint_architectures, hex, unhex, valid_description, valid_name, Document, Header, Key, MetaRef, RecipeTarget, Removed, Role, RoleKeys, Root, Snapshot, Target, Targets, Timestamp},
    repo_sign::{self, Envelope},
    repo_trust::Verified,
    version::Version,
};
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
    vec::Vec,
};

/// The roles in the order documents are created and checked.
pub const ORDER: [Role; 4] = [Role::Root, Role::Targets, Role::Snapshot, Role::Timestamp];
/// The largest `pending/plan.json`.
pub const MAX_PLAN: usize = 4096;
const PLAN_FORMAT: u64 = 1;

fn refuse(code: &'static str, message: String) -> Error {
    Error::Repo(code, message)
}

/// A role name as the publisher commands spell it.
pub fn role_named(text: &str) -> Option<Role> {
    ORDER.into_iter().find(|r| r.name() == text)
}

/// The verified repository a release extends (`None` for `create`).
#[derive(Clone, Debug)]
pub struct Base {
    pub root: Verified<Root>,
    pub timestamp: Verified<Timestamp>,
    pub snapshot: Verified<Snapshot>,
    pub targets: Verified<Targets>,
}

impl Base {
    fn version(&self, role: Role) -> u64 {
        match role {
            Role::Root => self.root.doc.header.version,
            Role::Timestamp => self.timestamp.doc.header.version,
            Role::Snapshot => self.snapshot.doc.header.version,
            Role::Targets => self.targets.doc.header.version,
        }
    }
}

/// What a release is: `pending/plan.json`, exact fields
/// `{"format":1,"repository":NAME,"base":HEX|null,"root":N,"roles":[ROLE,…]}`.
/// `base` is the SHA-256 of the `repository.json` the release extends (null for
/// `create`), `root` the root version it extends (0 for `create`), `roles` the
/// files it adds, in `ORDER`.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Plan {
    pub repository: String,
    pub base: Option<[u8; 32]>,
    pub root: u64,
    pub roles: Vec<Role>,
}

/// Whether `roles` is in `ORDER`, without repeats, nonempty and closed (targets
/// needs snapshot, snapshot needs timestamp).
pub fn closed(roles: &[Role]) -> bool {
    let ordered = roles.windows(2).all(|w| {
        let at = |r: Role| ORDER.iter().position(|o| *o == r);
        at(w[0]) < at(w[1])
    });
    !roles.is_empty()
        && ordered
        && (!roles.contains(&Role::Targets) || roles.contains(&Role::Snapshot))
        && (!roles.contains(&Role::Snapshot) || roles.contains(&Role::Timestamp))
}

/// `roles` sorted into `ORDER` and closed.
pub fn closure(roles: &[Role]) -> Vec<Role> {
    let mut wanted: Vec<Role> = roles.to_vec();
    if wanted.contains(&Role::Targets) {
        wanted.push(Role::Snapshot);
    }
    if wanted.contains(&Role::Snapshot) {
        wanted.push(Role::Timestamp);
    }
    ORDER.into_iter().filter(|r| wanted.contains(r)).collect()
}

impl Plan {
    pub fn to_bytes(&self) -> Vec<u8> {
        let value = crate::database::object(&[
            ("format", Json::from_u64(PLAN_FORMAT)),
            ("repository", Json::String(self.repository.clone())),
            ("base", self.base.map_or(Json::Null, |b| Json::String(hex(&b)))),
            ("root", Json::from_u64(self.root)),
            ("roles", Json::Array(self.roles.iter().map(|r| Json::String(r.name().to_string())).collect())),
        ]);
        let mut bytes = json::to_string(&value).into_bytes();
        bytes.push(b'\n');
        bytes
    }

    /// Parses `pending/plan.json` (untrusted): exact fields, bounds, a valid
    /// repository name, a closed role list, and `create`'s form (no base, root 0,
    /// all four roles) exactly when there is no base.
    pub fn parse(bytes: &[u8]) -> Option<Plan> {
        if bytes.len() > MAX_PLAN {
            return None;
        }
        let value = json::parse(bytes).ok()?;
        let members = value.as_object()?;
        if members.len() != 5 || members.get("format")?.as_u64()? != PLAN_FORMAT {
            return None;
        }
        let repository = members.get("repository")?.as_str()?.to_string();
        let base = match members.get("base")? {
            Json::Null => None,
            other => Some(unhex::<32>(other.as_str()?)?),
        };
        let root = members.get("root")?.as_u64()?;
        let mut roles = Vec::new();
        for r in members.get("roles")?.as_array()? {
            roles.push(role_named(r.as_str()?)?);
        }
        let create = base.is_none();
        if !valid_name(&repository) || !closed(&roles) || create != (root == 0) || (create && roles != ORDER) || root == u64::MAX {
            return None;
        }
        Some(Plan { repository, base, root, roles })
    }
}

/// A release: its plan and the signed files created so far.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Release {
    pub plan: Plan,
    pub files: BTreeMap<Role, Vec<u8>>,
}

/// One threshold a file must meet: the role's keys under one root, and which of
/// them made a valid signature.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Threshold {
    pub keys: RoleKeys,
    pub signed: Vec<Key>,
}

impl Threshold {
    pub fn met(&self) -> bool {
        self.signed.len() as u64 >= self.keys.threshold
    }
}

/// The state of one role of a release.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Status {
    pub role: Role,
    pub version: u64,
    /// The created document's header, None while it is still to be created.
    pub header: Option<Header>,
    pub thresholds: Vec<Threshold>,
}

impl Status {
    pub fn complete(&self) -> bool {
        self.header.is_some() && self.thresholds.iter().all(Threshold::met)
    }
}

/// The header of a signed document of `role`, if it parses.
pub fn header_of(role: Role, bytes: &[u8]) -> Option<Header> {
    let envelope = Envelope::parse(bytes, role).ok()?;
    match role {
        Role::Root => Root::parse(&envelope.document).ok().map(|d| d.header),
        Role::Timestamp => Timestamp::parse(&envelope.document).ok().map(|d| d.header),
        Role::Snapshot => Snapshot::parse(&envelope.document).ok().map(|d| d.header),
        Role::Targets => Targets::parse(&envelope.document).ok().map(|d| d.header),
    }
}

fn root_doc(bytes: &[u8]) -> Option<Root> {
    Root::parse(&Envelope::parse(bytes, Role::Root).ok()?.document).ok()
}

/// The keys of `keys` that made a valid signature on the file.
fn signers(envelope: &Envelope, role: Role, keys: &RoleKeys) -> Vec<Key> {
    keys.keys.iter().filter(|k| envelope.signed_by(role, k)).copied().collect()
}

impl Release {
    /// A new release with no file created yet.
    pub fn new(plan: Plan) -> Release {
        Release { plan, files: BTreeMap::new() }
    }

    /// The version this release gives `role`: the base's plus one (checked), or
    /// None when the base's version is the largest there is.
    pub fn version(&self, base: Option<&Base>, role: Role) -> Option<u64> {
        match role {
            Role::Root => self.plan.root.checked_add(1),
            other => base.map_or(0, |b| b.version(other)).checked_add(1),
        }
    }

    /// `version`, or the error for a role whose versions are exhausted.
    pub fn next(&self, base: Option<&Base>, role: Role) -> Result<u64> {
        self.version(base, role).ok_or_else(|| {
            refuse(
                "invalid",
                format!(
                    "the repository's {} metadata is at version {}, the largest there is, so this release (which needs a new {} version) cannot be made; nothing was changed",
                    role.name(),
                    u64::MAX,
                    role.name()
                ),
            )
        })
    }

    /// Fails when a role the release advances has no next version (review
    /// round 4, the maintainer's P3); roles the release keeps may be exhausted.
    pub fn exhausted(&self, base: Option<&Base>) -> Result<()> {
        for role in &self.plan.roles {
            self.next(base, *role)?;
        }
        Ok(())
    }

    /// The root clients will trust once the release is in place: the release's
    /// root document, or the base root.
    pub fn new_root(&self, base: Option<&Base>) -> Option<Root> {
        match self.files.get(&Role::Root) {
            Some(bytes) => root_doc(bytes),
            None => base.map(|b| b.root.doc.clone()),
        }
    }

    /// The thresholds a file of `role` must meet: the new root's. A new root must
    /// also meet the base root's root threshold where that differs (TUF: the root
    /// role is the only one whose change the old keys must approve). For the
    /// other roles the root role delegates the keys (owner answer, 2026-12-07): a
    /// rotated role's file needs only its new threshold, so a lost key can be
    /// replaced; its old keys may still sign (`optional`), which makes the
    /// transition seamless for clients that have not yet seen the new root.
    pub fn required(&self, base: Option<&Base>, role: Role) -> Vec<RoleKeys> {
        let mut sets = Vec::new();
        if let Some(root) = self.new_root(base) {
            sets.push(root.keys(role).clone());
        }
        if let (Some(b), Role::Root) = (base, role) {
            let old = b.root.doc.root.clone();
            if !sets.contains(&old) {
                sets.push(old);
            }
        }
        sets
    }

    /// The previous keys of a rotated role other than root: they may sign the
    /// release's file of that role (dual signing), they are not required.
    pub fn optional(&self, base: Option<&Base>, role: Role) -> Option<RoleKeys> {
        let b = base?;
        let old = b.root.doc.keys(role).clone();
        (role != Role::Root && self.new_root(base).is_some_and(|r| *r.keys(role) != old)).then_some(old)
    }

    /// Whether `key` may sign the release's file of `role` (a required or an
    /// optional key).
    pub fn may_sign(&self, base: Option<&Base>, role: Role, key: &Key) -> bool {
        self.required(base, role).iter().any(|set| set.keys.contains(key))
            || self.optional(base, role).is_some_and(|set| set.keys.contains(key))
    }

    /// The state of every role of the release, in `ORDER`.
    pub fn status(&self, base: Option<&Base>) -> Vec<Status> {
        self.plan
            .roles
            .iter()
            .map(|&role| {
                let file = self.files.get(&role);
                let envelope = file.and_then(|b| Envelope::parse(b, role).ok());
                Status {
                    role,
                    // 0 is no version; callers check `exhausted` first.
                    version: self.version(base, role).unwrap_or(0),
                    header: file.and_then(|b| header_of(role, b)),
                    thresholds: self
                        .required(base, role)
                        .into_iter()
                        .map(|keys| Threshold {
                            signed: envelope.as_ref().map_or_else(Vec::new, |e| signers(e, role, &keys)),
                            keys,
                        })
                        .collect(),
                }
            })
            .collect()
    }

    pub fn complete_role(&self, base: Option<&Base>, role: Role) -> bool {
        self.status(base).iter().find(|s| s.role == role).is_some_and(Status::complete)
    }

    /// Whether every file of the release exists and meets every threshold.
    pub fn complete(&self, base: Option<&Base>) -> bool {
        self.status(base).iter().all(Status::complete)
    }

    /// What a new snapshot (`Role::Snapshot`) or timestamp (`Role::Timestamp`)
    /// must reference: the release's complete targets (snapshot) file, or the
    /// base's. None while the release's file is not complete.
    pub fn reference(&self, base: Option<&Base>, role: Role) -> Option<MetaRef> {
        let lower = match role {
            Role::Snapshot => Role::Targets,
            Role::Timestamp => Role::Snapshot,
            _ => return None,
        };
        if self.plan.roles.contains(&lower) {
            if !self.complete_role(base, lower) {
                return None;
            }
            let bytes = self.files.get(&lower)?;
            return Some(MetaRef::describe(self.version(base, lower)?, bytes));
        }
        let b = base?;
        Some(match role {
            Role::Snapshot => b.snapshot.doc.targets,
            _ => b.timestamp.doc.snapshot,
        })
    }
}

/// The documents one run creates, with their content. `Root` and `Targets` come
/// from the command (new keys, new entries); snapshot and timestamp are derived
/// from the release (`Release::reference`). Each is created only if the run was
/// given its expiry date.
pub struct Create {
    pub issued: u64,
    pub expires: BTreeMap<Role, u64>,
    pub root: Option<Root>,
    pub targets: Option<Targets>,
}

fn header(release: &Release, base: Option<&Base>, role: Role, issued: u64, expires: u64) -> Result<Header> {
    Ok(Header {
        repository: release.plan.repository.clone(),
        version: release.next(base, role)?,
        issued,
        expires,
    })
}

fn unsigned(role: Role, doc_bytes: core::result::Result<Vec<u8>, crate::repo_metadata::Error>) -> Result<Vec<u8>> {
    doc_bytes.map_err(|_| {
        refuse(
            "invalid",
            format!("the new {} metadata would break a rule or a bound of the format (for example the 8 MiB targets bound)", role.name()),
        )
    })
}

/// Signs what this run can: creates each document whose expiry date was given
/// (in `ORDER`; its predecessor must be complete), signs it with every given
/// seed whose key one of its thresholds lists, and adds the same seeds'
/// signatures to the release's documents that are not complete yet. Fails,
/// changing nothing, when a date is given for a document that exists or cannot
/// be created yet, when a created document would get no signature, or when a
/// seed signs nothing. Returns the roles whose files changed.
pub fn sign(release: &mut Release, base: Option<&Base>, create: &Create, seeds: &[&crate::keyfile::Seed]) -> Result<Vec<Role>> {
    release.exhausted(base)?;
    let mut work = release.clone();
    let mut changed = Vec::new();
    let mut used = alloc::vec![false; seeds.len()];
    for role in create.expires.keys() {
        if !work.plan.roles.contains(role) {
            return Err(refuse("usage", format!("this release has no new {} metadata: --expires {}=… does not apply", role.name(), role.name())));
        }
        if work.files.contains_key(role) {
            return Err(refuse(
                "usage",
                format!("the pending {} metadata already exists with its expiry date; give no --expires {}", role.name(), role.name()),
            ));
        }
    }
    for role in ORDER {
        if !work.plan.roles.contains(&role) {
            continue;
        }
        let listed = |work: &Release, key: &Key| work.may_sign(base, role, key);
        if let Some(bytes) = work.files.get(&role).cloned() {
            if work.complete_role(base, role) {
                continue;
            }
            let mut bytes = bytes;
            let mut touched = false;
            for (i, seed) in seeds.iter().enumerate() {
                let key = seed.public();
                if !listed(&work, &key) {
                    continue;
                }
                let envelope = Envelope::parse(&bytes, role).map_err(|_| refuse("invalid", format!("pending {} metadata is malformed", role.name())))?;
                if envelope.signatures.iter().any(|s| s.key == key) {
                    continue;
                }
                bytes = repo_sign::add_signature(&bytes, role, seed.bytes())
                    .map_err(|_| refuse("invalid", format!("cannot add another signature to the {} metadata (at most 64)", role.name())))?;
                used[i] = true;
                touched = true;
            }
            if touched {
                work.files.insert(role, bytes);
                changed.push(role);
            }
            continue;
        }
        let Some(&expires) = create.expires.get(&role) else {
            continue;
        };
        let head = header(&work, base, role, create.issued, expires)?;
        let text = match role {
            Role::Root => {
                let mut doc = create.root.clone().ok_or_else(|| refuse("usage", "this run creates no root metadata".to_string()))?;
                doc.header = head;
                unsigned(role, repo_sign::sign(&doc, &[]))?
            }
            Role::Targets => {
                let mut doc = create.targets.clone().ok_or_else(|| refuse("usage", "this run creates no targets metadata".to_string()))?;
                doc.header = head;
                unsigned(role, repo_sign::sign(&doc, &[]))?
            }
            Role::Snapshot | Role::Timestamp => {
                let lower = if role == Role::Snapshot { "targets" } else { "snapshot" };
                let reference = work.reference(base, role).ok_or_else(|| {
                    refuse(
                        "usage",
                        format!(
                            "the {} metadata cannot be created yet: the new {} metadata is not complete (it needs more signatures first)",
                            role.name(),
                            lower
                        ),
                    )
                })?;
                if role == Role::Snapshot {
                    unsigned(role, repo_sign::sign(&Snapshot { header: head, targets: reference }, &[]))?
                } else {
                    unsigned(role, repo_sign::sign(&Timestamp { header: head, snapshot: reference }, &[]))?
                }
            }
        };
        // The root document's own keys decide its thresholds: insert it first.
        work.files.insert(role, text);
        let mut bytes = work.files.get(&role).cloned().unwrap_or_default();
        let mut signed = 0;
        for (i, seed) in seeds.iter().enumerate() {
            if !listed(&work, &seed.public()) {
                continue;
            }
            bytes = repo_sign::add_signature(&bytes, role, seed.bytes())
                .map_err(|_| refuse("invalid", format!("cannot sign the {} metadata (at most 64 signatures, within its bound)", role.name())))?;
            used[i] = true;
            signed += 1;
        }
        if signed == 0 {
            return Err(refuse(
                "usage",
                format!("no --signing-key given is a key of the {} role, so the new {} metadata would have no signature", role.name(), role.name()),
            ));
        }
        work.files.insert(role, bytes);
        changed.push(role);
    }
    if let Some(i) = used.iter().position(|u| !u) {
        let key = seeds.get(i).map(|s| hex(&s.public())).unwrap_or_default();
        return Err(refuse(
            "usage",
            format!("the signing key with public key {} signs nothing in this release (not a key of any role it changes, or its documents are already complete)", key),
        ));
    }
    *release = work;
    Ok(changed)
}

/// Whether `new` and `existing` would be the same package release under the
/// targets architecture rule (`repo_metadata::disjoint_architectures`, the one
/// the reader and the writer apply): same name, versions of equal precedence (build
/// metadata does not tell versions apart) and architecture sets that are not
/// disjoint (`any` overlaps every architecture). Unparsable versions compare as
/// text.
pub fn clash(existing: &Target, new: &Target) -> bool {
    if existing.name != new.name {
        return false;
    }
    match (Version::parse(&existing.version), Version::parse(&new.version)) {
        (Ok(a), Ok(b)) => !disjoint_architectures([
            (existing.name.as_str(), &a, &existing.architecture[..]),
            (new.name.as_str(), &b, &new.architecture[..]),
        ]),
        _ => existing.version == new.version,
    }
}

/// Whether one entry's own architecture list keeps the rule: no architecture
/// twice, and `any` only on its own.
pub fn own_architectures_valid(entry: &Target) -> bool {
    Version::parse(&entry.version)
        .is_ok_and(|v| disjoint_architectures([(entry.name.as_str(), &v, &entry.architecture[..])]))
}

/// The repository path of a published archive: content-addressed, so it never
/// changes once written and two archives never collide.
pub fn archive_path(sha256: &[u8; 32]) -> String {
    format!("packages/{}.slpkg", hex(sha256))
}

/// Whether one key appears in two roles of `root`.
pub fn shares_keys(root: &Root) -> bool {
    let mut all: Vec<&Key> = Vec::new();
    for role in ORDER {
        for k in &root.keys(role).keys {
            if all.contains(&k) {
                return true;
            }
            all.push(k);
        }
    }
    false
}

/// The one key change `rotate-key` makes, if `new` differs from `old` in exactly
/// that way: one role whose threshold is unchanged and whose key list has one key
/// replaced (in place) by a key no role of `new` lists elsewhere. `Some(None)`:
/// the key lists are identical (a renewal).
pub fn key_change(old: &Root, new: &Root) -> Option<Option<(Role, Key, Key)>> {
    let mut change = None;
    for role in ORDER {
        let (a, b) = (old.keys(role), new.keys(role));
        if a == b {
            continue;
        }
        if change.is_some() || a.threshold != b.threshold || a.keys.len() != b.keys.len() {
            return None;
        }
        let differing: Vec<usize> = (0..a.keys.len()).filter(|&i| a.keys.get(i) != b.keys.get(i)).collect();
        let &[i] = differing.as_slice() else {
            return None;
        };
        let (removed, added) = (*a.keys.get(i)?, *b.keys.get(i)?);
        if ORDER.iter().any(|&r| new.keys(r).keys.contains(&added) && r != role) {
            return None;
        }
        change = Some((role, removed, added));
    }
    Some(change)
}

/// The root document `rotate-key` makes: `base` with `old` replaced by `new` in
/// `role`'s key list (same position, same threshold). The header is set later.
pub fn rotated(base: &Root, role: Role, old: &Key, new: &Key) -> Result<Root> {
    let mut root = base.clone();
    let keys = match role {
        Role::Root => &mut root.root,
        Role::Timestamp => &mut root.timestamp,
        Role::Snapshot => &mut root.snapshot,
        Role::Targets => &mut root.targets,
    };
    let Some(at) = keys.keys.iter().position(|k| k == old) else {
        return Err(refuse("invalid", format!("the key {} is not a key of the {} role", hex(old), role.name())));
    };
    if ORDER.iter().any(|&r| base.keys(r).keys.contains(new)) {
        return Err(refuse(
            "invalid",
            format!(
                "the new key {} is already a key of a role of this repository (one key per role; D-116 open question)",
                hex(new)
            ),
        ));
    }
    if let Some(k) = keys.keys.get_mut(at) {
        *k = *new;
    }
    Ok(root)
}

/// Checks a pending release read from the repository directory (hostile input)
/// against the verified base, before anything is signed on top of it or it is
/// committed: the plan matches the base; every file parses, names the
/// repository and has its role's next version; a root changes keys only as
/// `rotate-key` does (or, for `create`, lists every key in one role only); a
/// targets document keeps every base entry unchanged and adds only entries that
/// `check_added` accepts (their archive verified in the repository) and that do
/// not clash; a snapshot or timestamp references exactly the release's complete
/// file or the base's; and every file already carries a valid signature of one
/// of its thresholds (it was made by a key holder).
pub fn check_pending(release: &Release, base: Option<&Base>, check_added: &mut dyn FnMut(Addition<'_>) -> Result<()>) -> Result<()> {
    let bad = |what: String| refuse("repository", format!("the pending release in pending/ is not one SPAM made from this repository: {}", what));
    release.exhausted(base)?;
    let plan = &release.plan;
    match base {
        Some(b) => {
            if plan.repository != b.root.doc.header.repository
                || plan.base != Some(package::sha256(&b.timestamp.bytes))
                || plan.root != b.root.doc.header.version
            {
                return Err(bad("its plan does not extend this repository's current metadata".to_string()));
            }
        }
        None => {
            if plan.base.is_some() {
                return Err(bad("its plan has a base, but none was given".to_string()));
            }
        }
    }
    // The documents every release creates in its first run must exist: the root
    // (its keys decide the other thresholds) and the first other role.
    let first = plan.roles.iter().find(|r| **r != Role::Root);
    if (plan.roles.contains(&Role::Root) && !release.files.contains_key(&Role::Root))
        || first.is_some_and(|r| !release.files.contains_key(r))
    {
        return Err(bad("it lacks a document its first run creates".to_string()));
    }
    for (&role, bytes) in &release.files {
        if !plan.roles.contains(&role) {
            return Err(bad(format!("it has {} metadata its plan does not list", role.name())));
        }
        let envelope = Envelope::parse(bytes, role).map_err(|_| bad(format!("its {} metadata is malformed", role.name())))?;
        let head = header_of(role, bytes).ok_or_else(|| bad(format!("its {} metadata is malformed", role.name())))?;
        if head.repository != plan.repository || Some(head.version) != release.version(base, role) {
            return Err(bad(format!("its {} metadata has another repository name or version", role.name())));
        }
        let origin = release.required(base, role).iter().chain(release.optional(base, role).iter()).any(|set| !signers(&envelope, role, set).is_empty());
        if !origin {
            return Err(bad(format!("its {} metadata carries no valid signature of a key of that role", role.name())));
        }
        match role {
            Role::Root => {
                let doc = root_doc(bytes).ok_or_else(|| bad("its root metadata is malformed".to_string()))?;
                // The plan must be one a command makes for this root (review round
                // 2, R1): a key change of role R is `rotate-key`, whose release is
                // exactly closure([root, R]) (the rotated role's files re-signed
                // under the new keys); an unchanged key list is a renewal, which
                // any closed plan containing root can be; `create` plans every role.
                let fine = match base {
                    Some(b) => match key_change(&b.root.doc, &doc) {
                        Some(Some((changed, _, _))) => plan.roles == closure(&[Role::Root, changed]),
                        Some(None) => true,
                        None => false,
                    },
                    None => !shares_keys(&doc),
                };
                if !fine {
                    return Err(bad("its root metadata changes keys, or its plan lists roles, in a way no publisher command does".to_string()));
                }
            }
            Role::Targets => {
                let doc = Targets::parse(&envelope.document).map_err(|_| bad("its targets metadata is malformed".to_string()))?;
                let recipes = base.map_or(&[][..], |b| b.targets.doc.recipes.as_slice());
                let (current, unread, gone): (&[Target], &[crate::repo_metadata::Unread], &[Removed]) =
                    base.map_or((&[], &[], &[]), |b| (&b.targets.doc.packages, &b.targets.doc.unread, &b.targets.doc.removed));
                if doc.unread != unread || doc.removed.get(..gone.len()) != Some(gone) {
                    return Err(bad("its targets metadata does not keep the skipped entries and every removal record of the current targets unchanged".to_string()));
                }
                // Review finding P2-1 (b), D-130: only `publish` and `unpublish`
                // change entries or records, and their plans never list root; a
                // plan with root is `rotate-key`, a renewal that includes root,
                // or `create`, and keeps the targets content as it is (empty for
                // `create`). A targets-only plan cannot be told apart this way.
                if plan.roles.contains(&Role::Root) && (doc.packages != current || doc.removed != gone || doc.recipes != recipes) {
                    return Err(bad(
                        "its plan lists root (a key rotation or a renewal), but its targets metadata adds or removes entries, which only spam repo publish and unpublish do".to_string(),
                    ));
                }
                // The new entries: the current ones in their order, some of them
                // removed (`spam repo unpublish`, D-130), then the added ones
                // (`spam repo publish`); a release does one or the other.
                let (kept, dropped) = split_kept(current, &doc.packages);
                let added = doc.packages.get(kept..).unwrap_or_default();
                if !added.is_empty() && !dropped.is_empty() {
                    return Err(bad("its targets metadata both adds and removes entries, which no publisher command does".to_string()));
                }
                let records = doc.removed.get(gone.len()..).unwrap_or_default();
                let recorded = records.len() == dropped.len()
                    && records.iter().zip(&dropped).all(|(r, e)| {
                        r.name == e.name && r.version == e.version && r.architecture == e.architecture && r.sha256 == e.sha256
                    });
                if !recorded {
                    return Err(bad("its targets metadata removes entries without exactly one removal record each".to_string()));
                }
                if records.is_empty() {
                    let new = doc.recipes.strip_prefix(recipes)
                        .ok_or_else(|| bad("it changes existing recipe entries".to_string()))?;
                    for recipe in new {
                        if !paired(&doc, recipe) || recipe.keys.len() != 1 {
                            return Err(bad("a new recipe lacks a matching binary or a unique publisher".to_string()));
                        }
                        check_added(Addition::Recipe(recipe))?;
                    }
                } else if !doc.recipes.iter().eq(recipes.iter().filter(|r| !removed_recipe(r, records))) {
                    return Err(bad("its recipe removals do not match its binary removals".to_string()));
                }
                let earlier_kept: Vec<&Target> = doc.packages.iter().take(kept).collect();
                for (i, entry) in added.iter().enumerate() {
                    let earlier = earlier_kept.iter().copied().chain(dropped.iter().copied()).chain(added.iter().take(i));
                    if earlier.clone().any(|e| clash(e, entry)) || entry.url != archive_path(&entry.sha256) {
                        return Err(bad(format!("its new entry {} {} clashes or is not at its archive path", entry.name, entry.version)));
                    }
                    if doc.removal(&entry.name, &entry.version).is_some() {
                        return Err(bad(format!("its new entry {} {} was removed from the repository", entry.name, entry.version)));
                    }
                    check_added(Addition::Package(entry))?;
                }
            }
            Role::Snapshot | Role::Timestamp => {
                let listed = if role == Role::Snapshot {
                    Snapshot::parse(&envelope.document).map(|d| d.targets)
                } else {
                    Timestamp::parse(&envelope.document).map(|d| d.snapshot)
                }
                .map_err(|_| bad(format!("its {} metadata is malformed", role.name())))?;
                if release.reference(base, role) != Some(listed) {
                    return Err(bad(format!("its {} metadata does not reference the release's complete files", role.name())));
                }
            }
        }
    }
    Ok(())
}

/// What a release's targets file changes against the current targets (review
/// finding P2-1, D-130): the entries it adds and the removal records it adds,
/// read from the file itself, so a holder who signs or completes a pending
/// release is shown them whichever command made it. Empty without a targets
/// file in the release (or one that does not parse: `check_pending` refuses it).
pub fn changes(release: &Release, base: Option<&Base>) -> (Vec<Target>, Vec<Removed>, Vec<RecipeTarget>) {
    let Some(doc) = release
        .files
        .get(&Role::Targets)
        .and_then(|bytes| Envelope::parse(bytes, Role::Targets).ok())
        .and_then(|e| Targets::parse(&e.document).ok())
    else {
        return (Vec::new(), Vec::new(), Vec::new());
    };
    let (current, gone): (&[Target], &[Removed]) = base.map_or((&[], &[]), |b| (&b.targets.doc.packages, &b.targets.doc.removed));
    let (kept, _) = split_kept(current, &doc.packages);
    let added = doc.packages.get(kept..).unwrap_or_default().to_vec();
    let records = doc.removed.get(gone.len()..).unwrap_or_default().to_vec();
    let old = base.map_or(0, |b| b.targets.doc.recipes.len());
    let recipes = doc.recipes.get(old..).unwrap_or_default().to_vec();
    (added, records, recipes)
}

pub enum Addition<'a> {
    Package(&'a Target),
    Recipe(&'a RecipeTarget),
}

pub fn paired(doc: &Targets, recipe: &RecipeTarget) -> bool {
    doc.packages.iter().any(|p| p.name == recipe.name && p.version == recipe.version && p.usable_on(&recipe.architecture))
}

fn removed_recipe(recipe: &RecipeTarget, records: &[Removed]) -> bool {
    records.iter().any(|record| record.covers(&recipe.name, &recipe.version))
}

/// How many leading entries of `new` are current entries kept in their order
/// (a subsequence of `current`), and the current entries that are not among
/// them (removed). The entries after the kept ones are new.
pub fn split_kept<'a>(current: &'a [Target], new: &[Target]) -> (usize, Vec<&'a Target>) {
    let mut from = 0;
    let mut kept = 0;
    let mut dropped = Vec::new();
    for entry in new {
        let Some(at) = current.get(from..).and_then(|rest| rest.iter().position(|c| c == entry)) else {
            break;
        };
        dropped.extend(current.iter().skip(from).take(at));
        from += at + 1;
        kept += 1;
    }
    dropped.extend(current.iter().skip(from));
    (kept, dropped)
}

/// One operand of `spam repo unpublish` (D-130): every version of a name
/// (`version` None, only with the explicit option), or one version, which
/// matches every entry of equal precedence (build metadata aside), on every
/// architecture.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Unpublish {
    pub name: String,
    pub version: Option<String>,
}

impl Unpublish {
    /// Parses `NAME` or `NAME@VERSION` (an exact version, no constraint).
    pub fn parse(text: &str) -> Option<Unpublish> {
        let (name, version) = match text.split_once('@') {
            Some((n, v)) => (n, Some(v)),
            None => (text, None),
        };
        if !valid_name(name) || version.is_some_and(|v| Version::parse(v).is_err()) {
            return None;
        }
        Some(Unpublish { name: name.to_string(), version: version.map(ToString::to_string) })
    }

    pub fn text(&self) -> String {
        match &self.version {
            Some(v) => format!("{}@{}", self.name, v),
            None => self.name.clone(),
        }
    }

    fn matches(&self, entry: &Target) -> bool {
        if entry.name != self.name {
            return false;
        }
        let Some(wanted) = &self.version else {
            return true;
        };
        match (Version::parse(wanted), Version::parse(&entry.version)) {
            (Ok(a), Ok(b)) => a.precedence(&b).is_eq(),
            _ => *wanted == entry.version,
        }
    }
}

/// The requirements of `entry` (runtime, build and optional) that a package
/// among `removed` satisfies by name or by a capability it provides. A removed
/// entry whose other relation lists do not parse is judged by its name and
/// provides alone (review finding P3-4); if its provides do not parse either,
/// by its name and the names of its capabilities. A requirement that does not
/// parse counts by name. So nothing is missed.
fn depends_on(entry: &Target, removed: &[&Target]) -> Vec<String> {
    let none: Vec<String> = Vec::new();
    let packages: Vec<Option<crate::resolver::Package>> = removed
        .iter()
        .map(|r| {
            let version = Version::parse(&r.version).ok()?;
            crate::resolver::Package::from_lists(&r.name, version.clone(), [&r.runtime, &r.build, &r.optional, &r.provides, &r.conflicts], false)
                .or_else(|_| crate::resolver::Package::from_lists(&r.name, version, [&none, &none, &none, &r.provides, &none], false))
                .ok()
        })
        .collect();
    let capability = |c: &String| c.split_once('@').map_or(c.as_str(), |(n, _)| n).to_string();
    let mut found = Vec::new();
    for text in entry.runtime.iter().chain(&entry.build).chain(&entry.optional) {
        let hit = match crate::resolver::Requirement::parse(text) {
            Ok(req) => removed.iter().zip(&packages).any(|(r, p)| match p {
                Some(p) => p.satisfies(&req),
                None => r.name == req.name || r.provides.iter().any(|c| capability(c) == req.name),
            }),
            Err(_) => {
                let name = text.split_once('@').map_or(text.as_str(), |(n, _)| n);
                removed.iter().any(|r| r.name == name || r.provides.iter().any(|c| capability(c) == name))
            }
        };
        if hit {
            found.push(text.clone());
        }
    }
    found
}

/// The targets document `spam repo unpublish` makes from `current` (D-130):
/// every entry an operand matches is removed and gets a removal record with
/// `reason`, appended to the kept records; everything else stays as it is.
/// Refused: an invalid reason; an operand that matches nothing (`not-found`,
/// saying when the name or version was removed before) or only entries an
/// earlier operand matched (`usage`); and, unless `dependents` allows it, a
/// removal that a remaining entry depends on (`dependency`, naming them).
/// Returns the new document (header unchanged) and the records added.
pub fn unpublished(current: &Targets, operands: &[Unpublish], reason: &str, dependents: bool) -> Result<(Targets, Vec<Removed>)> {
    if !valid_description(reason) {
        return Err(refuse(
            "usage",
            "--reason must be 1 to 4,096 bytes of text without control characters (it is shown to clients)".to_string(),
        ));
    }
    let mut gone = alloc::vec![false; current.packages.len()];
    for operand in operands {
        let mut any = false;
        let mut new = false;
        for (i, entry) in current.packages.iter().enumerate() {
            if operand.matches(entry) {
                any = true;
                new |= !gone[i];
                gone[i] = true;
            }
        }
        if any && !new {
            return Err(refuse("usage", format!("{} names only entries another operand of this command already removes", operand.text())));
        }
        if !any {
            let before: Vec<&Removed> = current
                .removed
                .iter()
                .filter(|r| r.name == operand.name && operand.version.as_deref().is_none_or(|v| r.covers(&operand.name, v)))
                .collect();
            let earlier = if before.is_empty() {
                String::new()
            } else {
                let list: Vec<String> = before.iter().map(|r| format!("{} {} ({})", r.name, r.version, r.reason)).collect();
                format!("; removed earlier: {}", list.join(", "))
            };
            return Err(refuse("not-found", format!("the repository has no package entry {}{}", operand.text(), earlier)));
        }
    }
    let removed: Vec<&Target> = current.packages.iter().zip(&gone).filter(|(_, g)| **g).map(|(t, _)| t).collect();
    if !dependents {
        let mut needs = Vec::new();
        for entry in current.packages.iter().zip(&gone).filter(|(_, g)| !**g).map(|(t, _)| t) {
            let found = depends_on(entry, &removed);
            if !found.is_empty() {
                needs.push(format!("{} {} ({})", entry.name, entry.version, found.join(", ")));
            }
        }
        if !needs.is_empty() {
            return Err(refuse(
                "dependency",
                format!(
                    "other packages of the repository depend on what this command removes: {}; nothing was changed (--ignore-dependents removes it anyway, and clients can then no longer install them from this repository)",
                    needs.join("; ")
                ),
            ));
        }
    }
    let records: Vec<Removed> = removed.iter().map(|t| Removed::of(t, reason)).collect();
    let mut doc = current.clone();
    doc.packages = current.packages.iter().zip(&gone).filter(|(_, g)| !**g).map(|(t, _)| t.clone()).collect();
    doc.removed.extend(records.iter().cloned());
    doc.recipes.retain(|r| !removed_recipe(r, &records));
    Ok((doc, records))
}
