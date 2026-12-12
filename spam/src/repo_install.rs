//! Repository candidates for `spam install NAME[@SPEC]` (Stage 8 #9 part 2,
//! D-114). Discovery is pure: the requested name's entries are selected first
//! (`requested`) and the install chooses one version; from that version it
//! looks up every name a followed candidate requires in the configured
//! repositories (D-091 decision 7: the first repository that has the name wins
//! entirely; only package names count, never `provides`), and stops at an
//! unavailable repository (decision 11). A requirement an installed package of
//! that name already satisfies is not looked up (D-090). The resolver then chooses among installed packages and these
//! entries using their signed metadata alone; only the chosen archives are
//! fetched, and each is installed only after `repository::check_package`.
use crate::{
    cache::{Archive, Cache, Lookup},
    fs::{Error, Result},
    repo_config::{self, Entry},
    repo_metadata::{Location, Target},
    repos::{self, Loaded},
    repository::{self, FetchError, LocalDirectory, Selection, Source, Transport},
    resolver::{Package, Requirement, MAX_CANDIDATES},
    version::Version,
};
use alloc::{
    collections::{BTreeMap, BTreeSet},
    format,
    string::{String, ToString},
    vec::Vec,
};

/// One repository entry that may be installed: the repository's position in the
/// list and its signed targets entry.
#[derive(Clone, Debug)]
pub struct Offer<'a> {
    pub repository: usize,
    pub target: &'a Target,
}

/// The resolver's view of a targets entry: exactly the dependency arrays the
/// package's own signed metadata must repeat (checked when it is fetched).
pub fn package(target: &Target, with_optional: bool) -> Result<Package> {
    let version = Version::parse(&target.version).map_err(|_| Error::Invalid("package version"))?;
    Package::from_lists(
        &target.name,
        version,
        [
            &target.runtime,
            &target.build,
            &target.optional,
            &target.provides,
            &target.conflicts,
        ],
        with_optional,
    )
}

/// Why discovery stopped (mapped to CLI errors by the caller).
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Stop {
    /// Repository `.0` is unavailable and may decide `.2` (D-091 decision 11).
    Unavailable(usize, crate::repo_metadata::Error, String),
    /// Repository `.0` lists `.1` only in entries this version does not read.
    Unsupported(usize, String),
    /// Repository `.0` removed every version of `.1` (D-130): "VERSION (REASON)"
    /// for each of its removal records.
    Removed(usize, String, Vec<String>),
    /// More candidates than the resolver accepts.
    Limit,
    /// A requirement string of signed metadata is not valid.
    Requirement(String),
}

/// What discovery found: the offers, and the names a repository lists as
/// packages (`claimed`): a requirement on such a name may be satisfied only by a
/// package of that name (`resolver::solve_claimed`), never by a capability of
/// another package from any repository or installed (D-091 decision 7; D-114
/// review round 1, owners' answer of 2026-12-07).
pub struct Found<'a> {
    pub offers: Vec<Offer<'a>>,
    pub claimed: BTreeSet<String>,
}

/// The entries of the requested `name` that the install may choose from (D-091
/// selection: the first repository that has it; an unavailable repository that
/// may list it stops the install). Empty when no repository lists it.
pub fn requested<'a>(sources: &[Source<'a>], name: &str, architecture: &str) -> core::result::Result<Vec<Offer<'a>>, Stop> {
    match repository::select(sources, name, architecture) {
        Selection::Found(i, entries) => Ok(entries.into_iter().map(|t| Offer { repository: i, target: t }).collect()),
        Selection::Absent => Ok(Vec::new()),
        Selection::Unavailable(i, reason) => Err(Stop::Unavailable(i, reason, name.to_string())),
        Selection::Unsupported(i) => Err(Stop::Unsupported(i, name.to_string())),
        Selection::Removed(i, records) => Err(Stop::Removed(i, name.to_string(), repos::removal_list(&records))),
    }
}

/// Every repository entry the install of the already chosen `root` may need
/// (PR #124 maintainer finding P2): starting from the root's own requirements
/// (runtime; optional too with `optional`), each required name that no installed
/// package *of that name* satisfies is looked up (D-091 selection; an
/// unavailable repository that may list it stops discovery, decision 11), and an
/// entry of it is followed (becomes an offer and has its own requirements
/// looked up) only when its version satisfies a requirement on that name made by
/// the root or by an entry already followed. So a version that cannot be chosen
/// (another version of the requested package, or a dependency version no
/// requirement admits) never blocks the install with its own dependencies.
/// `considered` (installed versions plus the requested name's entries) and the
/// offers together are at most `MAX_CANDIDATES`.
pub fn discover<'a>(
    sources: &[Source<'a>],
    root: &Package,
    architecture: &str,
    installed: &[Package],
    optional: bool,
    considered: usize,
) -> core::result::Result<Found<'a>, Stop> {
    let mut claimed: BTreeSet<String> = BTreeSet::new();
    let mut offers: Vec<Offer<'a>> = Vec::new();
    let mut lists: BTreeMap<String, Vec<Offer<'a>>> = BTreeMap::new();
    let mut followed: BTreeSet<(String, String)> = BTreeSet::new();
    followed.insert((root.name.clone(), root.version.as_str().to_string()));
    let mut lookup = |name: &str, claimed: &mut BTreeSet<String>| -> core::result::Result<Vec<Offer<'a>>, Stop> {
        if let Some(found) = lists.get(name) {
            return Ok(found.clone());
        }
        if lists.len() >= MAX_CANDIDATES {
            return Err(Stop::Limit);
        }
        let found = requested(sources, name, architecture)?;
        if !found.is_empty() {
            claimed.insert(name.to_string());
        }
        lists.insert(name.to_string(), found.clone());
        Ok(found)
    };
    lookup(&root.name, &mut claimed)?;
    let mut queue: Vec<Requirement> = root.runtime.clone();
    if optional || root.with_optional {
        queue.extend(root.optional.iter().cloned());
    }
    let mut next = 0;
    while let Some(req) = queue.get(next).cloned() {
        next += 1;
        if installed.iter().any(|p| p.name == req.name && req.constraint.matches(&p.version)) {
            continue;
        }
        for offer in lookup(&req.name, &mut claimed)? {
            let version = Version::parse(&offer.target.version).map_err(|_| Stop::Requirement(offer.target.version.clone()))?;
            if !req.constraint.matches(&version)
                || !followed.insert((offer.target.name.clone(), version.as_str().to_string()))
            {
                continue;
            }
            if offers.len() + considered >= MAX_CANDIDATES {
                return Err(Stop::Limit);
            }
            let wants = offer
                .target
                .runtime
                .iter()
                .chain(offer.target.optional.iter().filter(|_| optional));
            for text in wants {
                queue.push(Requirement::parse(text).map_err(|_| Stop::Requirement(text.clone()))?);
            }
            offers.push(offer);
        }
    }
    Ok(Found { offers, claimed })
}

/// The CLI error for a discovery stop.
pub fn stopped(stop: Stop, loaded: &Loaded) -> Error {
    let entry = |i: usize| loaded.entries.get(i);
    match stop {
        Stop::Unavailable(i, reason, name) => match entry(i) {
            Some(e) => repos::blocked(e, reason, &name),
            None => Error::Invalid("repository position"),
        },
        Stop::Unsupported(i, name) => match entry(i) {
            Some(e) => repos::unsupported(e, &name),
            None => Error::Invalid("repository position"),
        },
        Stop::Removed(i, name, list) => match entry(i) {
            Some(e) => repos::removed(e, &name, &list),
            None => Error::Invalid("repository position"),
        },
        Stop::Limit => repos::error(
            "invalid",
            format!(
                "more than {} candidate packages for this install (installed versions and repository entries together; the resolver's bound)",
                MAX_CANDIDATES
            ),
        ),
        Stop::Requirement(text) => repos::error(
            "invalid",
            format!("signed repository metadata has an invalid dependency: {}", text),
        ),
    }
}

/// Fetch the archive of `target` from repository `entry`: from the cache when
/// it holds a file with the signed SHA-256 (re-verified), otherwise read from
/// the repository directory and checked (D-091 decision 2). Returns the
/// verified archive and whether it came from the cache.
pub fn fetch(entry: &Entry, cache: &Cache, target: &Target, commit: bool) -> Result<(Archive, bool)> {
    match cache.get(target)? {
        Lookup::Hit(archive) => return Ok((archive, true)),
        Lookup::Miss => {}
        // Owners' answer of 2026-12-07: deleted (by an install that will
        // commit, under the scope lock) and fetched again; a dry run leaves it.
        Lookup::Stale(_) if commit => cache.discard(target)?,
        Lookup::Stale(_) => {}
    }
    let identity = format!("{}@{}", target.name, target.version);
    let path = match target.location() {
        Location::Path(path) => path,
        Location::Url(_) => {
            return Err(repos::error(
                "unsupported",
                format!(
                    "{} in repository {} is located at a URL; HTTP downloads arrive with Stage 8 work item 10",
                    identity, entry.name
                ),
            ))
        }
    };
    let fetch_failed = |e: FetchError| {
        repos::error(
            "fetch",
            format!(
                "reading the archive of {} from repository {} ({}/{}) failed: {}",
                identity,
                entry.name,
                entry.url,
                path,
                repo_config::describe(crate::repo_metadata::Error::PackageTransport(e))
            ),
        )
    };
    let mut transport = LocalDirectory::open(&entry.url).map_err(fetch_failed)?;
    let max = usize::try_from(target.length).map_err(|_| Error::Invalid("archive length"))?;
    let bytes = match transport.fetch(path, max) {
        Ok(bytes) => bytes,
        Err(FetchError::TooLarge) => {
            return Err(untrusted(entry, &identity, crate::repo_metadata::Error::PackageLength))
        }
        Err(e) => return Err(fetch_failed(e)),
    };
    let (package, key) =
        repository::check_package(target, &bytes).map_err(|e| untrusted(entry, &identity, e))?;
    Ok((Archive { bytes, package, key }, false))
}

fn untrusted(entry: &Entry, identity: &str, e: crate::repo_metadata::Error) -> Error {
    repos::error(
        "untrusted",
        format!(
            "{} from repository {} is refused: {}; nothing was installed",
            identity,
            entry.name,
            repo_config::describe(e)
        ),
    )
}
