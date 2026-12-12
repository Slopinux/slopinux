//! Build dependencies from the scope's repositories (Stage 8 #11 part 4, D-139;
//! owners' answer 61.a: "resolved from repositories into the store and shown
//! read-only inside the sandbox; they are not installed into any profile").
//!
//! A recipe's `[dependencies] build` entries (`NAME` or `NAME@CONSTRAINT`, the
//! syntax of runtime dependencies) are resolved under the scope lock through the
//! path of `spam install NAME` (D-114, D-118): the first repository that lists a
//! name wins, an unavailable repository that may list it stops the build, only
//! entries of this architecture count, and the runtime dependencies of every
//! chosen entry are followed and resolved with the same resolver and
//! claimed-name rule. Installed packages never count. The chosen archives' signed
//! digests go into the build cache key (62.a) before anything is fetched; only
//! on a cache miss are the archives fetched (package cache, local repository or
//! HTTP), each checked against its signed entry, kept in the package cache and
//! unpacked into `STATE/store/DIGEST` exactly as an install stages them. No
//! profile, database or generation is touched. The scope lock is released before
//! the build script starts.
//!
//! Nothing of a dependency's content is executed, read or followed by SPAM
//! outside the sandbox: SPAM verifies the archive and extracts it (D-096: no
//! symbolic link is followed while extracting), and the sandbox binds the
//! object's `root/` read-only, `nosuid` and `nodev` at `/deps/NAME`.
use crate::cache::Cache;
use crate::database::{hex, Record};
use crate::fs::{self, Error, Fd, Policy, Result};
use crate::package;
use crate::recipe::Recipe;
use crate::repo_install::{self, Downloads};
use crate::repo_metadata::Target;
use crate::repos::{self, Loaded, Repos};
use crate::resolver::{self, Package, Requirement};
use crate::sandbox_spec::MAX_INPUTS;
use crate::store::{self, Hook};
use crate::version::Version;
use alloc::format;
use alloc::string::{String, ToString};
use alloc::vec::Vec;

/// Where the dependencies are inside the sandbox: `/deps/NAME`.
pub const INSIDE: &str = "/deps";
/// Most packages one build shows: the sandbox's inputs less the base `/bin` and
/// the script's directory.
pub const MAX_SHOWN: usize = MAX_INPUTS - 2;
/// Build dependencies are resolved in the scope the build runs in, which is never
/// the system scope (`spam build` refuses root).
const POLICY: Policy = Policy::Private;

fn fail(message: String) -> Error {
    Error::Build(message)
}

/// One package the build will show: chosen from signed metadata.
#[derive(Clone, Debug)]
pub struct Chosen {
    pub name: String,
    pub version: String,
    /// The repository it comes from (its name in the scope's list).
    pub repository: String,
    /// The archive's SHA-256 as the signed targets entry states it.
    pub sha256: [u8; 32],
    position: usize,
    target: Target,
}

/// A shown package after it was staged: its store object's tree on the host.
#[derive(Clone, Debug)]
pub struct Shown {
    pub name: String,
    pub host: String,
}

/// The resolved dependencies of one build, with the scope lock held.
pub struct Plan {
    _lock: Fd,
    repositories: Repos,
    loaded: Loaded,
    pub chosen: Vec<Chosen>,
}

/// Parse a recipe's build dependencies. A recipe may not depend on the package
/// it builds.
pub fn requirements(recipe: &Recipe) -> Result<Vec<Requirement>> {
    let mut out = Vec::with_capacity(recipe.build_dependencies.len());
    for text in &recipe.build_dependencies {
        let r = Requirement::parse(text).map_err(|e| {
            fail(format!(
                "build dependency {:?} is not NAME or NAME@CONSTRAINT: {}",
                text,
                match e {
                    Error::Dependency(m) => m,
                    Error::Invalid(m) => m.to_string(),
                    other => format!("{:?}", other),
                }
            ))
        })?;
        if r.name == recipe.name {
            return Err(fail(format!(
                "build dependency {} names the package this recipe builds; a build cannot depend on its own output",
                text
            )));
        }
        out.push(r);
    }
    Ok(out)
}

/// Resolve `wants` from the repositories of the scope at `root` (`state` is its
/// shown path). Takes the scope lock and keeps it in the plan.
pub fn resolve(root: &Fd, state: &str, recipe: &Recipe, wants: &[Requirement]) -> Result<Plan> {
    let lock = store::lock(root, true)?;
    let repositories = Repos::open(root, state, POLICY, false)?;
    let declared = recipe.build_dependencies.join(", ");
    if repositories.list.entries.is_empty() {
        return Err(fail(format!(
            "this recipe declares build dependencies ({}), but this scope has no repository configured; add one with spam repo add",
            declared
        )));
    }
    let loaded = Loaded::load(&repositories, fs::now()?);
    let chosen = {
        let sources = loaded.sources();
        let found = repo_install::discover_build(&sources, wants, repos::ARCHITECTURE, &recipe.name)
            .map_err(|stop| repo_install::stopped(stop, &loaded))?;
        // The package being built stands at index 0 as the resolver's root: its
        // runtime requirements are the build dependencies.
        let version = Version::parse(&recipe.version).map_err(|_| Error::Invalid("recipe version"))?;
        let texts: Vec<String> = wants.iter().map(Requirement::text).collect();
        let none: [String; 0] = [];
        let root_package = Package::from_lists(&recipe.name, version, [&texts[..], &none, &none, &none, &none], false)?;
        // The recipe's own name is never looked up, and a build never shows a package
        // that needs it: such an entry is no candidate at all (otherwise the root,
        // which carries the name, or another package's `provides` would meet the
        // requirement). The resolver then takes another version or refuses, and the
        // message names every such entry.
        let mut packages = alloc::vec![root_package];
        let mut origin = Vec::with_capacity(found.offers.len());
        let mut own = String::new();
        for (k, offer) in found.offers.iter().enumerate() {
            let p = repo_install::package(offer.target, false)?;
            let mut needs_own = false;
            for r in p.requirements().filter(|r| r.name == recipe.name) {
                needs_own = true;
                own.push_str(&format!(
                    "; {}@{} requires {}, the package this recipe builds, which a build never shows",
                    p.name,
                    p.version,
                    if r.constraint.as_str() == "*" { r.name.clone() } else { r.text() }
                ));
            }
            if !needs_own {
                packages.push(p);
                origin.push(k);
            }
        }
        // A plain requirement never takes a pre-release (the rule for runtime
        // dependencies), unlike spam install NAME: say so when only pre-releases
        // are listed.
        for (name, versions) in &found.prereleases {
            let newest = versions.iter().filter_map(|v| Version::parse(v).ok()).max();
            own.push_str(&format!(
                "; only pre-releases of {} are listed ({}): like a runtime dependency, a build dependency takes a pre-release only when its constraint allows one, for example {}@>={}",
                name,
                versions.join(", "),
                name,
                newest.as_ref().map(Version::as_str).unwrap_or("VERSION")
            ));
        }
        let selected = resolver::solve_claimed(&packages, 0, &[], &found.claimed).map_err(|e| match e {
            Error::Dependency(m) => fail(format!("the build dependencies cannot be resolved: {}{}", m, own)),
            other => other,
        })?;
        let mut chosen: Vec<Chosen> = Vec::new();
        for &i in selected.iter().filter(|&&i| i != 0) {
            let offer = &found.offers[origin[i - 1]];
            let entry = loaded.entries.get(offer.repository).ok_or(Error::Invalid("repository position"))?;
            chosen.push(Chosen {
                name: offer.target.name.clone(),
                version: offer.target.version.clone(),
                repository: entry.name.clone(),
                sha256: offer.target.sha256,
                position: offer.repository,
                target: offer.target.clone(),
            });
        }
        chosen.sort_by(|a, b| a.name.cmp(&b.name).then(a.sha256.cmp(&b.sha256)));
        if let Some(w) = chosen.windows(2).find(|w| w[0].name == w[1].name) {
            return Err(fail(format!(
                "the build dependencies need two versions of {} ({} and {}); a build shows one version of each package",
                w[0].name, w[0].version, w[1].version
            )));
        }
        if chosen.len() > MAX_SHOWN {
            return Err(fail(format!(
                "the build dependencies resolve to {} packages; a build shows at most {}",
                chosen.len(),
                MAX_SHOWN
            )));
        }
        chosen
    };
    Ok(Plan { _lock: lock, repositories, loaded, chosen })
}

impl Plan {
    /// The chosen archives' signed digests, for the build cache key.
    pub fn digests(&self) -> Vec<[u8; 32]> {
        self.chosen.iter().map(|c| c.sha256).collect()
    }

    /// Fetch every chosen archive, keep the fetched ones in the package cache and
    /// unpack each into the store (an existing object is audited instead), all
    /// under the scope lock, which is released when this returns.
    pub fn stage(self, root: &Fd, state: &str, downloads: Downloads) -> Result<Vec<Shown>> {
        let hook: Hook = downloads.hook;
        let cache = Cache::open(root, state, POLICY, false)?;
        let wanted: Vec<(usize, &Target)> = self.chosen.iter().map(|c| (c.position, &c.target)).collect();
        // Refused-certificate warnings were written to standard error unless the
        // output is JSON (`downloads.warnings`); a build's answer does not list them.
        let (archives, _) = repo_install::fetch_all(&self.repositories, &self.loaded.entries, &cache, &wanted, downloads, true)?;
        let mut records = Vec::with_capacity(archives.len());
        for ((archive, _), chosen) in archives.iter().zip(&self.chosen) {
            crate::install::installable(&archive.package, POLICY)?;
            let digest = package::sha256(&archive.bytes);
            let record = Record::from_package(&archive.package, &hex(&digest), &hex(&archive.key))?;
            if record.name != chosen.name || record.version != chosen.version || digest != chosen.sha256 {
                return Err(Error::Invalid("fetched archive identity differs from its entry"));
            }
            records.push(record);
        }
        // Fetched archives are kept in the scope's package cache before anything
        // is staged, as an install keeps them (D-114 decision 7).
        if archives.iter().any(|(_, cached)| !cached) {
            let cache = Cache::open(root, state, POLICY, true)?;
            for (archive, cached) in &archives {
                if !cached {
                    cache.put(&archive.bytes, hook)?;
                }
            }
        }
        let objects = root.managed_dir("store", true, POLICY)?;
        let mut shown = Vec::with_capacity(records.len());
        for ((archive, _), record) in archives.iter().zip(&records) {
            store::stage_object(&objects, POLICY, &archive.bytes, &archive.package, record, hook).map_err(|e| match e {
                // An existing object failed its audit. Objects no profile uses are not
                // covered by spam check (D-139 known limit), so say what to do.
                Error::Dirty(path) => fail(format!(
                    "the store object {}/store/{} of build dependency {}@{} is damaged: {} is modified, missing or unmanaged. \
                     If spam check passes, no profile uses it: remove that directory and build again (spam unpacks it again from its archive). \
                     If spam check reports it, a profile uses it too, and removing it would damage that profile",
                    state, record.archive, record.name, record.version, path
                )),
                e => e,
            })?;
            shown.push(Shown { name: record.name.clone(), host: format!("{}/store/{}/root", state, record.archive) });
        }
        Ok(shown)
    }
}
