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
    download::{Content, Event},
    fs::{Error, Result},
    package,
    progress::{self, Progress},
    repo_config::{self, Entry},
    repo_http::{self, Request},
    repo_metadata::{Error as MetaError, Target},
    repo_transport::{archive_source, ArchiveSource},
    repos::{self, Loaded, Repos},
    repository::{self, FetchError, LocalDirectory, Selection, Source, Transport},
    resolver::{Package, Requirement, MAX_CANDIDATES},
    store::Hook,
    version::Version,
};
use alloc::{
    collections::BTreeSet,
    format,
    rc::Rc,
    string::{String, ToString},
    vec::Vec,
};
use sloptls::TrustAnchors;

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

/// How an install downloads archives: its checkpoint hook, and the terminal
/// width when progress is drawn on standard error (None: no progress).
#[derive(Clone, Copy)]
pub struct Downloads {
    pub progress: Option<usize>,
    pub hook: Hook,
}

/// The archives of one install: `wanted[i]` is (the repository's position in
/// `entries`, its targets entry). Each comes from the cache when it holds a file
/// with the signed SHA-256 (verified again), else from a local repository
/// directory (bounded by the signed length, no-follow), else over the network:
/// the archives of the install in runs of the download library, at most
/// `repo_http::CONCURRENCY` at a time, each with its signed length and SHA-256,
/// into in-memory files (D-118). All archives of `http://` (and local)
/// repositories share one run; each `https://` repository's archives have a run
/// of their own, verified against that repository's CA certificates
/// (`repos.anchors`, loaded once per repository, D-120), never another's. Every
/// archive is accepted only after `repository::check_package` (D-091 decision
/// 2). Returns, in order, each verified archive and whether it came from the
/// cache. One failure fails the whole install (the downloads of its run that
/// were already running finish first; no later run starts).
///
/// Checkpoints (D-118): `download-started` when an archive's first attempt
/// starts and `download-finished` when its download ends, success or not. The
/// signed lengths together must not exceed 128 MiB (checked before anything is
/// read). Progress is drawn as `options` says.
pub fn fetch_all(
    repos: &Repos,
    entries: &[Entry],
    cache: &Cache,
    wanted: &[(usize, &Target)],
    options: Downloads,
) -> Result<Vec<(Archive, bool)>> {
    let Downloads { progress, hook } = options;
    let mut total: u64 = 0;
    for (_, target) in wanted {
        total = total.checked_add(target.length).ok_or(Error::Invalid("candidate size overflow"))?;
    }
    if total > package::MAX_PACKAGE as u64 {
        return Err(Error::Invalid("repository archives of one install exceed 128 MiB"));
    }
    let mut slots: Vec<Option<(Archive, bool)>> = wanted.iter().map(|_| None).collect();
    let mut requests: Vec<Request> = Vec::new();
    let mut pending: Vec<usize> = Vec::new();
    // The run each request belongs to: None for http:// and local repositories,
    // Some(position) for an https:// repository.
    let mut runs: Vec<Option<usize>> = Vec::new();
    for (i, (position, target)) in wanted.iter().enumerate() {
        let entry = entries.get(*position).ok_or(Error::Invalid("repository position"))?;
        if let Some(archive) = cache.get(target)? {
            slots[i] = Some((archive, true));
            continue;
        }
        match archive_source(entry, target) {
            ArchiveSource::Local(path) => slots[i] = Some((read_local(entry, path, target)?, false)),
            ArchiveSource::Http(urls) => {
                requests.push(Request {
                    urls,
                    content: Content::Known { size: target.length, sha256: target.sha256 },
                });
                pending.push(i);
                runs.push(repo_config::is_https(&entry.url).then_some(*position));
            }
            ArchiveSource::Unsupported(why) => {
                return Err(repos::error(
                    "unsupported",
                    format!("{} in repository {}: {}", identity(target), entry.name, why),
                ))
            }
        }
    }
    if !requests.is_empty() {
        let labels: Vec<String> = pending.iter().map(|&i| identity(wanted[i].1)).collect();
        let mut anchors = |run: Option<usize>| -> Result<Option<Rc<TrustAnchors>>> {
            let Some(position) = run else {
                return Ok(None);
            };
            let entry = entries.get(position).ok_or(Error::Invalid("repository position"))?;
            repos
                .anchors(entry)
                .map_err(|damage| repos::error("unavailable", repos.damaged(entry, &damage)))
        };
        let results = download(&requests, &runs, &mut anchors, &labels, progress, hook)?;
        for (k, result) in results.into_iter().enumerate() {
            let Some(result) = result else {
                continue;
            };
            let i = pending[k];
            let (position, target) = wanted[i];
            let entry = entries.get(position).ok_or(Error::Invalid("repository position"))?;
            let bytes = match result {
                Ok(bytes) => bytes,
                Err((FetchError::TooLarge, _)) => return Err(untrusted(entry, &identity(target), MetaError::PackageLength)),
                Err((FetchError::Mismatch, why)) => {
                    return Err(repos::error(
                        "untrusted",
                        format!(
                            "{} from repository {} is refused: the archive's length or SHA-256 differs from the signed metadata on every server ({}); nothing was installed",
                            identity(target),
                            entry.name,
                            why
                        ),
                    ))
                }
                Err((e, why)) => {
                    return Err(repos::error(
                        "fetch",
                        format!(
                            "downloading the archive of {} from repository {} failed: {} ({}); nothing was installed",
                            identity(target),
                            entry.name,
                            why,
                            repo_config::describe(MetaError::PackageTransport(e))
                        ),
                    ))
                }
            };
            let (package, key) =
                repository::check_package(target, &bytes).map_err(|e| untrusted(entry, &identity(target), e))?;
            slots[i] = Some((Archive { bytes, package, key }, false));
        }
    }
    slots
        .into_iter()
        .map(|s| s.ok_or(Error::Invalid("archive not fetched")))
        .collect()
}

fn identity(target: &Target) -> String {
    format!("{}@{}", target.name, target.version)
}

/// An event of one run with its job renumbered to the install's request index.
fn renumber<'a>(event: Event<'a>, index: &[usize]) -> Event<'a> {
    let at = |job: usize| index.get(job).copied().unwrap_or(usize::MAX);
    match event {
        Event::Attempt { job, mirror, url } => Event::Attempt { job: at(job), mirror, url },
        Event::Redirect { job, url } => Event::Redirect { job: at(job), url },
        Event::Progress { job, done, total } => Event::Progress { job: at(job), done, total },
        Event::MirrorFailed { job, mirror, error } => Event::MirrorFailed { job: at(job), mirror, error },
        Event::Finished { job } => Event::Finished { job: at(job) },
    }
}

/// Download the network archives of an install, reporting the checkpoints and,
/// with `progress`, drawing progress on standard error. `runs[i]` is the run of
/// request `i` (see `fetch_all`); `anchors` gives each run's CA certificates.
/// The runs go one after another in the order of their first request; after a
/// failed archive no further run starts.
fn download(
    requests: &[Request],
    runs: &[Option<usize>],
    anchors: &mut dyn FnMut(Option<usize>) -> Result<Option<Rc<TrustAnchors>>>,
    labels: &[String],
    progress: Option<usize>,
    hook: Hook,
) -> Result<Vec<Option<repo_http::Fetched>>> {
    let sizes: Vec<u64> = requests.iter().map(|r| r.content.max_size()).collect();
    let mut render = progress.map(|width| Progress::new(labels, &sizes, width));
    let mut started = alloc::vec![false; requests.len()];
    let mut stopped: Option<Error> = None;
    let mut order: Vec<Option<usize>> = Vec::new();
    for run in runs {
        if !order.contains(run) {
            order.push(*run);
        }
    }
    let mut results: Vec<Option<repo_http::Fetched>> = requests.iter().map(|_| None).collect();
    let mut outcome: core::result::Result<(), FetchError> = Ok(());
    for run in order {
        if stopped.is_some() || outcome.is_err() || results.iter().flatten().any(|r| r.is_err()) {
            break;
        }
        let index: Vec<usize> = (0..requests.len()).filter(|&i| runs[i] == run).collect();
        let batch: Vec<Request> =
            index.iter().map(|&i| Request { urls: requests[i].urls.clone(), content: requests[i].content }).collect();
        let trust = anchors(run)?;
        let mut observer = |event: Event<'_>| {
            let event = renumber(event, &index);
            if let Some(r) = render.as_mut() {
                progress::write_stderr(&r.event(&event));
            }
            let label = match event {
                Event::Attempt { job, .. } if !started.get(job).copied().unwrap_or(true) => {
                    started[job] = true;
                    Some("download-started")
                }
                Event::Finished { .. } => Some("download-finished"),
                _ => None,
            };
            if let (Some(label), None) = (label, &stopped) {
                if let Err(e) = hook(label) {
                    stopped = Some(e);
                }
            }
        };
        match repo_http::download_all(&batch, repo_http::CONCURRENCY, trust, &mut observer) {
            Ok(fetched) => {
                for (k, f) in index.iter().zip(fetched) {
                    results[*k] = Some(f);
                }
            }
            Err(e) => outcome = Err(e),
        }
    }
    if let Some(r) = render.as_mut() {
        progress::write_stderr(&r.finish());
    }
    if let Some(e) = stopped {
        return Err(e);
    }
    outcome.map_err(|e| {
        repos::error(
            "fetch",
            format!(
                "downloading archives failed: {}; nothing was installed",
                repo_config::describe(MetaError::PackageTransport(e))
            ),
        )
    })?;
    // None: a run that did not start because an archive of an earlier run
    // failed; the caller reports that failure.
    Ok(results)
}

/// Read an archive from a local-directory repository (D-114).
fn read_local(entry: &Entry, path: &str, target: &Target) -> Result<Archive> {
    let identity = identity(target);
    let fetch_failed = |e: FetchError| {
        repos::error(
            "fetch",
            format!(
                "reading the archive of {} from repository {} ({}/{}) failed: {}",
                identity,
                entry.name,
                entry.url,
                path,
                repo_config::describe(MetaError::PackageTransport(e))
            ),
        )
    };
    let mut transport = LocalDirectory::open(&entry.url).map_err(fetch_failed)?;
    let max = usize::try_from(target.length).map_err(|_| Error::Invalid("archive length"))?;
    let bytes = match transport.fetch(path, max) {
        Ok(bytes) => bytes,
        Err(FetchError::TooLarge) => return Err(untrusted(entry, &identity, MetaError::PackageLength)),
        Err(e) => return Err(fetch_failed(e)),
    };
    let (package, key) = repository::check_package(target, &bytes).map_err(|e| untrusted(entry, &identity, e))?;
    Ok(Archive { bytes, package, key })
}

fn untrusted(entry: &Entry, identity: &str, e: MetaError) -> Error {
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
