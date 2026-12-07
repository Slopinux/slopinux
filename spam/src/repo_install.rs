//! Repository candidates for `spam install NAME[@SPEC]` (Stage 8 #9 part 2,
//! D-114). Discovery is pure: starting from the requested name it looks up
//! every name a candidate requires in the configured repositories (D-091
//! decision 7: the first repository that has the name wins entirely; only
//! package names count, never `provides`), and stops at an unavailable
//! repository (decision 11). A requirement an installed package already
//! satisfies is not looked up (D-090: any installed version satisfies a
//! dependency). The resolver then chooses among installed packages and these
//! entries using their signed metadata alone; only the chosen archives are
//! fetched, and each is installed only after `repository::check_package`.
use crate::{
    cache::{Archive, Cache},
    fs::{Error, Result},
    repo_config::{self, Entry},
    repo_metadata::{Location, Target},
    repos::{self, Loaded},
    repository::{self, FetchError, LocalDirectory, Selection, Source, Transport},
    resolver::{Package, Requirement, MAX_CANDIDATES},
    version::Version,
};
use alloc::{
    collections::BTreeSet,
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
    /// More candidates than the resolver accepts.
    Limit,
    /// A requirement string of signed metadata is not valid.
    Requirement(String),
}

/// What discovery found: the offers, and the names a repository lists as
/// packages (`claimed`): a requirement on such a name may be satisfied only by a
/// package of that name (`resolver::solve_claimed`), never by a capability of
/// another package from any repository or installed (D-091 decision 7; D-114
/// open question A, conservative reading).
pub struct Found<'a> {
    pub offers: Vec<Offer<'a>>,
    pub claimed: BTreeSet<String>,
}

/// Every repository entry that the install of `name` may need: the winning
/// repository's entries for `name` and, recursively, for each name a candidate
/// requires (runtime; optional too with `optional`) that no installed package
/// *of that name* satisfies (an installed package that only provides it does
/// not count). Entries are usable on `architecture`, newest first per name. The
/// installed versions and the offers together are at most `MAX_CANDIDATES`.
pub fn discover<'a>(
    sources: &[Source<'a>],
    name: &str,
    architecture: &str,
    installed: &[Package],
    optional: bool,
) -> core::result::Result<Found<'a>, Stop> {
    let mut claimed: BTreeSet<String> = BTreeSet::new();
    let mut offers: Vec<Offer<'a>> = Vec::new();
    let mut looked: BTreeSet<String> = BTreeSet::new();
    let mut queue: Vec<String> = alloc::vec![name.to_string()];
    let mut next = 0;
    while let Some(wanted) = queue.get(next).cloned() {
        next += 1;
        if !looked.insert(wanted.clone()) {
            continue;
        }
        if looked.len() > MAX_CANDIDATES {
            return Err(Stop::Limit);
        }
        let found = match repository::select(sources, &wanted, architecture) {
            Selection::Found(i, entries) => {
                claimed.insert(wanted.clone());
                entries.into_iter().map(move |t| Offer { repository: i, target: t })
            }
            Selection::Absent => continue,
            Selection::Unavailable(i, reason) => return Err(Stop::Unavailable(i, reason, wanted)),
            Selection::Unsupported(i) => return Err(Stop::Unsupported(i, wanted)),
        };
        for offer in found {
            if offers.len() + installed.len() >= MAX_CANDIDATES {
                return Err(Stop::Limit);
            }
            let wants = offer
                .target
                .runtime
                .iter()
                .chain(offer.target.optional.iter().filter(|_| optional));
            for text in wants {
                let req = Requirement::parse(text).map_err(|_| Stop::Requirement(text.clone()))?;
                let named = installed.iter().any(|p| p.name == req.name && req.constraint.matches(&p.version));
                if !named && !looked.contains(&req.name) {
                    queue.push(req.name);
                }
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
pub fn fetch(entry: &Entry, cache: &Cache, target: &Target) -> Result<(Archive, bool)> {
    if let Some(archive) = cache.get(target)? {
        return Ok((archive, true));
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
