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
use sloptls::TrustAnchors;
use alloc::{
    collections::{BTreeMap, BTreeSet},
    format,
    rc::Rc,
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
    /// Names whose entries are all pre-releases, none of which a requirement
    /// allowed: their versions as listed (for a build's refusal message).
    pub prereleases: BTreeMap<String, Vec<String>>,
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
    let mut queue: Vec<Requirement> = root.runtime.clone();
    if optional || root.with_optional {
        queue.extend(root.optional.iter().cloned());
    }
    let start = Start { root: Some((&root.name, root.version.as_str())), skip: None, queue, installed, optional, considered };
    follow(sources, architecture, start)
}

/// Discovery for a build's declared build dependencies (D-139): the same lookup
/// and following rules as `discover`, starting from `wants` alone. No installed
/// package counts (a build shows packages from the repositories only), no
/// optional dependencies are followed, and `own`, the name of the package being
/// built, is never looked up, also when a dependency needs it (a build never
/// shows the package it builds; the resolver then refuses such a dependency).
/// `own` is in the returned claimed names, so no `provides` can stand in for it.
pub fn discover_build<'a>(
    sources: &[Source<'a>],
    wants: &[Requirement],
    architecture: &str,
    own: &str,
) -> core::result::Result<Found<'a>, Stop> {
    let start = Start { root: None, skip: Some(own), queue: wants.to_vec(), installed: &[], optional: false, considered: 0 };
    let mut found = follow(sources, architecture, start)?;
    // The package being built is never looked up, but its name is claimed: only a
    // package of that name may meet a requirement of it, never another package's
    // `provides` (D-139 C10).
    found.claimed.insert(own.to_string());
    Ok(found)
}

struct Start<'p> {
    /// The package being installed (name, version): looked up first and never followed.
    root: Option<(&'p str, &'p str)>,
    /// A name never looked up (a build's own package name).
    skip: Option<&'p str>,
    queue: Vec<Requirement>,
    installed: &'p [Package],
    optional: bool,
    considered: usize,
}

fn follow<'a>(sources: &[Source<'a>], architecture: &str, start: Start) -> core::result::Result<Found<'a>, Stop> {
    let Start { root, skip, mut queue, installed, optional, considered } = start;
    let mut claimed: BTreeSet<String> = BTreeSet::new();
    let mut offers: Vec<Offer<'a>> = Vec::new();
    let mut lists: BTreeMap<String, Vec<Offer<'a>>> = BTreeMap::new();
    let mut followed: BTreeSet<(String, String)> = BTreeSet::new();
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
    if let Some((name, version)) = root {
        followed.insert((name.to_string(), version.to_string()));
        lookup(name, &mut claimed)?;
    }
    let mut next = 0;
    while let Some(req) = queue.get(next).cloned() {
        next += 1;
        if skip == Some(req.name.as_str()) || installed.iter().any(|p| p.name == req.name && req.constraint.matches(&p.version)) {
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
    let mut prereleases = BTreeMap::new();
    for (name, list) in &lists {
        let all_pre = !list.is_empty()
            && list.iter().all(|o| Version::parse(&o.target.version).is_ok_and(|v| v.is_prerelease()));
        if all_pre && !offers.iter().any(|o| &o.target.name == name) {
            prereleases.insert(name.clone(), list.iter().map(|o| o.target.version.clone()).collect());
        }
    }
    Ok(Found { offers, claimed, prereleases })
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

/// What `fetch_all` returns: each archive and whether it came from the cache,
/// and the refused-certificate warnings (`REPOSITORY: server: reason`).
pub type Archives = (Vec<(Archive, bool)>, Vec<String>);

/// How an install downloads archives: its checkpoint hook, and the terminal
/// width when progress is drawn on standard error (None: no progress).
#[derive(Clone, Copy)]
pub struct Downloads {
    pub progress: Option<usize>,
    /// Write a warning to standard error for each server whose certificate was
    /// refused while another server delivered the archive (D-120; not with
    /// `--json`, whose output is one document).
    pub warnings: bool,
    pub hook: Hook,
}

/// The archives of one install: `wanted[i]` is (the repository's position in
/// `entries`, its targets entry). Each comes from the cache when it holds a file
/// with the signed SHA-256 (verified again), else from a local repository
/// directory (bounded by the signed length, no-follow), else over HTTP: all HTTP
/// archives of the install in one run of the download library, at most
/// `repo_http::CONCURRENCY` at a time, each with its signed length and SHA-256,
/// into in-memory files (D-118). Every archive is accepted only after
/// `repository::check_package` (D-091 decision 2). Returns, in order, each
/// verified archive and whether it came from the cache, and the warnings about
/// servers whose certificate was refused while another server delivered an
/// archive (`REPOSITORY: server: reason`, one per server and reason; D-120,
/// owners' answer 184.b: `install --json` shows them as `tls_warnings`). One
/// failure fails the whole install (the downloads already running finish
/// first).
///
/// Checkpoints (D-118): `download-started` when an archive's first attempt
/// starts and `download-finished` when its download ends, success or not. The
/// signed lengths together must not exceed 128 MiB (checked before anything is
/// read). Progress is drawn as `options` says. `commit`: the install will commit
/// (a cached archive that fails its check is then deleted and fetched again).
pub fn fetch_all(
    repos: &Repos,
    entries: &[Entry],
    cache: &Cache,
    wanted: &[(usize, &Target)],
    options: Downloads,
    commit: bool,
) -> Result<Archives> {
    let Downloads { progress, hook, warnings } = options;
    let mut total: u64 = 0;
    for (_, target) in wanted {
        total = total.checked_add(target.length).ok_or(Error::Invalid("candidate size overflow"))?;
    }
    if total > package::MAX_PACKAGE as u64 {
        return Err(Error::Invalid("repository archives of one install exceed 128 MiB"));
    }
    let mut slots: Vec<Option<(Archive, bool)>> = wanted.iter().map(|_| None).collect();
    let mut shown: Vec<String> = Vec::new();
    let mut requests: Vec<Request> = Vec::new();
    let mut pending: Vec<usize> = Vec::new();
    // The run each request belongs to (D-120): None for http:// repositories,
    // Some(position) for an https:// one, whose CA certificates verify that run.
    let mut runs: Vec<Option<usize>> = Vec::new();
    for (i, (position, target)) in wanted.iter().enumerate() {
        let entry = entries.get(*position).ok_or(Error::Invalid("repository position"))?;
        match cache.get(target)? {
            Lookup::Hit(archive) => {
                slots[i] = Some((archive, true));
                continue;
            }
            Lookup::Miss => {}
            // Owners' answer of 2026-12-07 (#124): deleted by an install that will
            // commit (under the scope lock) and fetched again, like any archive not
            // in the cache: over HTTP under the same scheduling and per-file limit;
            // a dry run leaves it and reads the repository's copy.
            Lookup::Stale(_) if commit => cache.discard(target)?,
            Lookup::Stale(_) => {}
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
        let mut results = download(&requests, &runs, &mut anchors, &labels, progress, hook)?;
        // After the first failure the other downloads were stopped or never
        // started (D-118 O): report the archive that failed, not one stopped.
        let stopped = |r: &repo_http::Fetched| matches!(r, Err((FetchError::Io(repo_http::STOPPED), _)));
        if let Some(at) = results.iter().position(|r| r.is_err() && !stopped(r)) {
            results.swap(0, at);
            pending.swap(0, at);
        }
        // One warning per server and reason per command (fix round 1 of PR
        // #130), however many archives that server failed to deliver.
        for (k, result) in results.into_iter().enumerate() {
            let i = pending[k];
            let (position, target) = wanted[i];
            let entry = entries.get(position).ok_or(Error::Invalid("repository position"))?;
            let bytes = match result {
                Ok(got) => {
                    for w in &got.warnings {
                        let line = format!("{}: {}", entry.name, w);
                        if !shown.contains(&line) {
                            if warnings {
                                progress::write_stderr(
                                    format!("warning: {}\n", crate::display::line(&line)).as_bytes(),
                                );
                            }
                            shown.push(line);
                        }
                    }
                    got.bytes
                }
                Err((FetchError::TooLarge, _)) => return Err(untrusted(entry, &identity(target), MetaError::PackageLength)),
                Err((FetchError::Mismatch, why)) => {
                    return Err(repos::error(
                        "untrusted",
                        format!(
                            "{} from repository {} is refused: the archive's length or SHA-256 differs from the signed metadata (servers tried: {}); nothing was installed",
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
    let archives = slots
        .into_iter()
        .map(|s| s.ok_or(Error::Invalid("archive not fetched")))
        .collect::<Result<Vec<_>>>()?;
    Ok((archives, shown))
}

fn identity(target: &Target) -> String {
    format!("{}@{}", target.name, target.version)
}

/// Download the HTTP archives of an install, reporting the checkpoints and,
/// with `progress`, drawing progress on standard error.
/// An event of one run with its job renumbered to the install's request index.
fn renumber<'a>(event: Event<'a>, index: &[usize]) -> Event<'a> {
    let at = |job: usize| index.get(job).copied().unwrap_or(usize::MAX);
    match event {
        Event::Attempt { job, mirror, url } => Event::Attempt { job: at(job), mirror, url },
        Event::Redirect { job, url } => Event::Redirect { job: at(job), url },
        Event::Progress { job, done, total } => Event::Progress { job: at(job), done, total },
        Event::MirrorFailed { job, mirror, url, error } => {
            Event::MirrorFailed { job: at(job), mirror, url, error }
        }
        Event::Finished { job } => Event::Finished { job: at(job) },
    }
}

/// Download the network archives of an install, reporting the checkpoints and,
/// with `progress`, drawing progress on standard error. `runs[i]` is the run of
/// request `i` (see `fetch_all`) and `anchors` gives each run's CA
/// certificates. The runs go one after another in the order of their first
/// request; after a run with a failed archive no further run starts (D-118 O),
/// and its requests fail as stopped (`repo_http::STOPPED`).
fn download(
    requests: &[Request],
    runs: &[Option<usize>],
    anchors: &mut dyn FnMut(Option<usize>) -> Result<Option<Rc<TrustAnchors>>>,
    labels: &[String],
    progress: Option<usize>,
    hook: Hook,
) -> Result<Vec<repo_http::Fetched>> {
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
    let mut trust_error: Option<Error> = None;
    for run in order {
        if stopped.is_some() || outcome.is_err() || results.iter().flatten().any(|r| r.is_err()) {
            break;
        }
        let index: Vec<usize> = (0..requests.len()).filter(|&i| runs[i] == run).collect();
        let batch: Vec<Request> =
            index.iter().map(|&i| Request { urls: requests[i].urls.clone(), content: requests[i].content }).collect();
        // Earlier downloads already finish their lines. Keep the common cleanup
        // on CA failure as a safeguard if progress reporting changes (#195).
        let trust = match anchors(run) {
            Ok(trust) => trust,
            Err(e) => {
                trust_error = Some(e);
                break;
            }
        };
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
        match repo_http::download_all(&batch, repo_http::concurrency(), trust, &mut observer) {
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
    if let Some(e) = trust_error {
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
    Ok(results
        .into_iter()
        .map(|r| r.unwrap_or_else(|| Err((FetchError::Io(repo_http::STOPPED), "not started: an earlier archive failed".to_string()))))
        .collect())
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
