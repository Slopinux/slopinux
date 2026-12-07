//! The package cache of a scope (Stage 8 #9 part 2, D-114; owner decision 7):
//! archives fetched from repositories are kept in `STATE/cache/<SHA-256>.slpkg`
//! until `spam cache clean` (Stage 8 #12) removes them.
//!
//! Only archives that passed `repository::check_package` (signed length and
//! SHA-256 AND a publisher signature the signed metadata names, D-091 decision 2)
//! are ever written, and a cached file is checked the same way again before
//! every use. A cached file that fails is never installed: the install is
//! refused and the file is left in place for inspection (open question 7 of
//! D-114; `spam check` reports it). Files are written atomically (`Fd::replace`),
//! so a kill leaves a complete file or a `.tmp-` file that `spam check` removes.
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

    /// The cached archive for `target`, re-verified against it; None when it is
    /// not cached. A cached file that fails verification is an error (`untrusted`)
    /// and is left as it is.
    pub fn get(&self, target: &Target) -> Result<Option<Archive>> {
        let Some(dir) = &self.dir else {
            return Ok(None);
        };
        let file = name(&target.sha256);
        let max = usize::try_from(target.length).map_err(|_| Error::Invalid("archive length"))?;
        // One byte more than the signed length, so a longer file is detected.
        let bytes = match dir.read(&file, max.saturating_add(1), true) {
            Ok(bytes) => bytes,
            Err(Error::Io(ffi::ENOENT)) => return Ok(None),
            // A symbolic link (O_NOFOLLOW) or a socket or device in its place.
            Err(Error::Io(fs::ELOOP | fs::ENXIO)) | Err(Error::Invalid(_)) => {
                return Err(self.bad(
                    &file,
                    "it is not a protected single-link regular file of the signed length",
                ))
            }
            Err(e) => return Err(e),
        };
        match repository::check_package(target, &bytes) {
            Ok((package, key)) => Ok(Some(Archive { bytes, package, key })),
            Err(e) => Err(self.bad(&file, &repo_config::describe(e))),
        }
    }

    fn bad(&self, file: &str, why: &str) -> Error {
        repos::error(
            "untrusted",
            format!(
                "the cached archive {}/{} does not match the signed repository metadata ({}); nothing was installed and the file was left in place: remove it to fetch the archive again",
                self.path, file, why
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
    /// reported (`modified`), never removed. Returns what was removed.
    pub fn check(&self, repair: bool) -> Result<Vec<String>> {
        let Some(dir) = &self.dir else {
            return Ok(Vec::new());
        };
        let mut removed = Vec::new();
        for file in dir.children()? {
            if repos::leftover(&file) {
                if repos::remove_leftover(dir, &file, &self.path, self.policy, repair)? {
                    removed.push(format!("{}/{}", DIRECTORY, file));
                }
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
