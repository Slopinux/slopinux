//! The package cache of a scope (Stage 8 #9 part 2, D-114; owner decision 7):
//! archives fetched from repositories are kept in `STATE/cache/<SHA-256>.slpkg`
//! until `spam cache clean` (Stage 8 #12) removes them.
//!
//! Only archives that passed `repository::check_package` (signed length and
//! SHA-256 AND a publisher signature the signed metadata names, D-091 decision 2)
//! are ever written, and a cached file is checked the same way again before
//! every use. A cached file is never installed unless that check passes:
//! - a plain file of the scope's owner and mode that fails it (`Lookup::Stale`)
//!   is deleted by an install that will commit (under the scope lock) and the
//!   archive is fetched again and verified as always (owners' answer of
//!   2026-12-07); a dry run leaves it and reads the repository's copy;
//! - anything else under that name (a symbolic link, a hard link, a device, a
//!   socket, another owner or mode) is refused (`untrusted`) and left alone.
//!
//! Files are written atomically (`Fd::replace`) and deleted with one `unlink`,
//! so a kill leaves a complete file, no file, or a `.tmp-` file that `spam
//! check` removes; a concurrent reader verifies whatever it opened.
use crate::{
    fs::{self, Error, Fd, Policy, Result},
    package::{self, VerifiedPackage},
    repo_config,
    repo_metadata::{self, Key, Target},
    repos,
    repository,
    store::Hook,
};
use alloc::{format, string::String, vec::Vec};
use sloplibc::ffi;

pub const DIRECTORY: &str = "cache";

/// The cache file name of an archive with this SHA-256.
pub fn name(sha256: &[u8; 32]) -> String {
    format!("{}.slpkg", repo_metadata::hex(sha256))
}

/// What the cache holds for a targets entry.
pub enum Lookup {
    /// A cached file that passed the check.
    Hit(Archive),
    /// Nothing cached.
    Miss,
    /// A plain cached file of the scope's owner that fails the check (why).
    Stale(String),
}

/// A verified archive: its bytes, the verified package and the publisher key.
pub struct Archive {
    pub bytes: Vec<u8>,
    pub package: VerifiedPackage,
    pub key: Key,
}

pub struct Cache {
    dir: Option<Fd>,
    policy: Policy,
    /// The shown path of the cache directory, for messages.
    path: String,
}

impl Cache {
    /// Open `STATE/cache` (created only with `create`; missing means empty).
    pub fn open(root: &Fd, state: &str, policy: Policy, create: bool) -> Result<Cache> {
        let dir = match root.managed_dir(DIRECTORY, create, policy) {
            Ok(fd) => Some(fd),
            Err(Error::Io(ffi::ENOENT)) => None,
            Err(e) => return Err(e),
        };
        Ok(Cache {
            dir,
            policy,
            path: format!("{}/{}", state, DIRECTORY),
        })
    }

    /// The cached archive for `target`, re-verified against it. An entry that is
    /// not a plain single-link regular file of the scope's owner and file mode is
    /// an error (`untrusted`) and is left as it is.
    pub fn get(&self, target: &Target) -> Result<Lookup> {
        let Some(dir) = &self.dir else {
            return Ok(Lookup::Miss);
        };
        let file = name(&target.sha256);
        let max = usize::try_from(target.length).map_err(|_| Error::Invalid("archive length"))?;
        let fd = match dir.open(&file, 0) {
            Ok(fd) => fd,
            Err(Error::Io(ffi::ENOENT)) => return Ok(Lookup::Miss),
            // A symbolic link (O_NOFOLLOW) or a socket in its place.
            Err(Error::Io(fs::ELOOP | fs::ENXIO)) => return Err(self.bad(&file)),
            Err(e) => return Err(e),
        };
        let st = fd.stat()?;
        if st.st_mode & ffi::S_IFMT != ffi::S_IFREG
            || st.st_nlink != 1
            || st.st_uid != self.policy.owner()
            || st.st_mode & 0o7777 != self.policy.file_mode()
        {
            return Err(self.bad(&file));
        }
        if st.st_size < 0 || st.st_size as u64 != target.length {
            return Ok(Lookup::Stale("its length differs from the signed length".into()));
        }
        // One byte more than the signed length, so a file that grew is detected.
        let bytes = fd.read_to_end(max.saturating_add(1))?;
        match repository::check_package(target, &bytes) {
            Ok((package, key)) => Ok(Lookup::Hit(Archive { bytes, package, key })),
            Err(e) => Ok(Lookup::Stale(repo_config::describe(e))),
        }
    }

    /// Delete the stale cached file of `target` (the caller holds the scope
    /// lock and will fetch the archive again).
    pub fn discard(&self, target: &Target) -> Result<()> {
        let dir = self
            .dir
            .as_ref()
            .ok_or(Error::Invalid("missing cache directory"))?;
        dir.unlink(&name(&target.sha256))?;
        dir.sync()
    }

    fn bad(&self, file: &str) -> Error {
        repos::error(
            "untrusted",
            format!(
                "the cached archive {}/{} is not a single-link regular file of the scope's owner and mode (a symbolic link, a hard link, a device, a socket, or another owner or mode); nothing was installed and the entry was left in place: remove it to fetch the archive again",
                self.path, file
            ),
        )
    }

    /// Keep a verified archive (atomic, synced). Creates nothing in a dry run;
    /// the caller only calls it when committing.
    pub fn put(&self, bytes: &[u8], hook: Hook) -> Result<()> {
        let dir = self
            .dir
            .as_ref()
            .ok_or(Error::Invalid("missing cache directory"))?;
        let file = name(&package::sha256(bytes));
        dir.replace(&file, bytes, self.policy.file_mode(), &|| Ok(()))?;
        dir.sync()?;
        hook("cache-written")
    }

    /// `spam check`: every cached file must be named by its own SHA-256, be a
    /// single-link regular file of the scope's owner and mode; `.tmp-` files of
    /// an interrupted write are removed by a writer (`repair`). A bad file is
    /// reported (`modified`), never removed. Returns the interrupted writes
    /// found (removed when `repair`).
    pub fn check(&self, repair: bool, hook: Hook) -> Result<Vec<String>> {
        let Some(dir) = &self.dir else {
            return Ok(Vec::new());
        };
        let mut removed = Vec::new();
        for file in dir.children(&self.path)? {
            if repos::leftover(&file) {
                repos::remove_leftover(dir, &file, &self.path, self.policy, repair, hook)?;
                removed.push(format!("{}/{}", DIRECTORY, file));
                continue;
            }
            let digest = file
                .strip_suffix(".slpkg")
                .and_then(repo_config::digest)
                .ok_or_else(|| Error::Dirty(format!("unmanaged entry {}/{}", self.path, file)))?;
            let st = fs::lstat(dir, &file)?;
            if st.st_mode & ffi::S_IFMT != ffi::S_IFREG
                || st.st_nlink != 1
                || st.st_uid != self.policy.owner()
                || st.st_mode & 0o7777 != self.policy.file_mode()
            {
                return Err(Error::Dirty(format!(
                    "{}/{} has an unexpected owner, mode or type",
                    self.path, file
                )));
            }
            let bytes = dir.read(&file, package::MAX_PACKAGE, true)?;
            if package::sha256(&bytes) != digest {
                return Err(Error::Dirty(format!(
                    "{}/{} does not have the SHA-256 its name gives (a damaged cached archive; it is never installed)",
                    self.path, file
                )));
            }
        }
        Ok(removed)
    }
}
