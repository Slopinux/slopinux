//! The per-generation `aliases/` directory (Stage 8 #7, D-090). It contains only
//! symlinks: `name@version` -> the store object's extracted root, and `name`,
//! `name@M`, `name@M.m` -> an exact entry. It never contains package files.
use crate::{
    database::Database,
    fs::{self, Error, Fd, Result},
    versions::{self, Link},
};
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
};
use sloplibc::ffi;

/// The link text of an entry in the state directory `state`.
pub fn target(link: &Link, state: &str) -> String {
    match link {
        Link::Store(archive) => format!("{}/store/{}/root", state, archive),
        Link::Entry(entry) => entry.clone(),
    }
}

/// Every expected entry and its link text.
pub fn expected(db: &Database, state: &str) -> Result<BTreeMap<String, String>> {
    Ok(versions::table(db)?
        .iter()
        .map(|(alias, link)| (alias.clone(), target(link, state)))
        .collect())
}

/// Fill a new, empty aliases directory and sync it.
pub fn build(dir: &Fd, db: &Database, state: &str) -> Result<()> {
    for (alias, link) in expected(db, state)? {
        dir.link(&alias, &link)?;
    }
    dir.sync()
}

/// Check one entry: a symlink owned by the caller with exactly the expected text.
pub fn check_entry(dir: &Fd, alias: &str, link: &str, policy: fs::Policy) -> Result<()> {
    let st = fs::lstat(dir, alias).map_err(|_| Error::Dirty(format!("aliases/{}", alias)))?;
    if st.st_uid != policy.owner()
        || st.st_mode & ffi::S_IFMT != ffi::S_IFLNK
        || dir.readlink(alias)? != link
    {
        return Err(Error::Dirty(format!("aliases/{}", alias)));
    }
    Ok(())
}

/// The directory must hold exactly the expected entries: a missing, modified or
/// unmanaged entry is reported like a dirty active tree.
pub fn audit(dir: &Fd, db: &Database, state: &str, policy: fs::Policy) -> Result<()> {
    let st = dir.stat()?;
    if st.st_uid != policy.owner() || st.st_mode & 0o7777 != policy.dir_mode() {
        return Err(Error::Dirty("aliases".to_string()));
    }
    let expected = expected(db, state)?;
    let actual = dir.children()?;
    if !actual.iter().eq(expected.keys()) {
        return Err(Error::Dirty(
            "missing or unmanaged entries in aliases".to_string(),
        ));
    }
    for (alias, link) in &expected {
        check_entry(dir, alias, link, policy)?;
    }
    Ok(())
}
