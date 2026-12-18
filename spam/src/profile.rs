//! Named profiles (Stage 8 #8, D-093): `spam profile list|create|remove`.
//! A profile is `STATE/profiles/NAME/` with its own `current` pointer and
//! `generations/`, so its database, default versions, pins, reasons and
//! aliases are independent; the scope's `store/` is shared. `default` always
//! exists (it is created on first install) and cannot be removed.
//!
//! Create and remove each have one commit point, a rename inside `profiles/`:
//! a staged `.create-HEX` directory becomes `NAME`, and a removed `NAME`
//! becomes `.removed-NAME-HEX`. Nothing is deleted recursively; a removed
//! profile's data stays on disk, and no command removes it (`spam clean` removes
//! only old listed generations; D-131). Names starting with `.` are such staging
//! or retired directories and are never profiles.
use crate::{
    fs::{self, Error, Fd, Result},
    scope::{self, Target},
    store::{self, Access, Hook, Presence, Store},
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

/// One row of `spam profile list`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Summary {
    pub name: String,
    pub packages: usize,
}

fn with(target: &Target, name: &str) -> Target {
    let mut t = target.clone();
    t.profile = name.to_string();
    t.bin = None;
    t
}

/// Every profile of the scope, sorted, `default` always included.
pub fn list(target: &Target) -> Result<Vec<Summary>> {
    let mut out = Vec::new();
    let names = match store::open_root(&target.state, target.policy(), false, target.public)? {
        None => Vec::new(),
        Some(root) => match root.dir("profiles") {
            Err(Error::Io(ffi::ENOENT)) => Vec::new(),
            Err(e) => return Err(e),
            Ok(_) => {
                // An ordinary user listing the system scope reads without the
                // root-only lock: each profile's `current` is read once.
                let _lock = if store::reader(target.policy()) {
                    None
                } else {
                    Some(store::lock(&root, false)?)
                };
                let shown = format!("{}/profiles", target.shown_state());
                let profiles = root.managed_dir("profiles", false, target.policy())?;
                let mut names = Vec::new();
                for name in profiles.children(&shown)? {
                    if name.starts_with('.') {
                        continue;
                    }
                    if !scope::valid_profile(&name) {
                        return Err(Error::Dirty(format!("unmanaged entry in profiles: {}", name)));
                    }
                    let home = profiles.managed_dir(&name, false, target.policy())?;
                    let generations = home.managed_dir("generations", false, target.policy())?;
                    let db = store::load(&home, &generations, target.policy())?;
                    names.push((name, db.packages.len()));
                }
                names
            }
        },
    };
    if !names.iter().any(|(n, _)| n == scope::DEFAULT) {
        out.push(Summary {
            name: scope::DEFAULT.to_string(),
            packages: 0,
        });
    }
    out.extend(names.into_iter().map(|(name, packages)| Summary { name, packages }));
    out.sort_by(|a, b| a.name.cmp(&b.name));
    Ok(out)
}

/// Create an empty profile. Returns false for a dry run (nothing written).
pub fn create(target: &Target, name: &str, dry: bool, hook: Hook) -> Result<bool> {
    if !scope::valid_profile(name) {
        return Err(Error::Invalid("invalid profile name"));
    }
    if name == scope::DEFAULT {
        return Err(Error::Exists("default (it always exists)".to_string()));
    }
    let policy = target.policy();
    if dry {
        if let Some(root) = store::open_root(&target.state, policy, false, target.public)? {
            if store::presence(&root, name)? != Presence::Absent {
                return Err(Error::Exists(name.to_string()));
            }
        }
        return Ok(false);
    }
    let root = store::open_root(&target.state, policy, true, target.public)?
        .ok_or(Error::Invalid("state directory"))?;
    let _lock = store::lock(&root, true)?;
    let profiles = root.managed_dir("profiles", true, policy)?;
    if store::presence(&root, name)? != Presence::Absent {
        return Err(Error::Exists(name.to_string()));
    }
    hook("locked")?;
    let stage = fs::random_name(".create-")?;
    let dir = profiles.mkdir_mode(&stage, policy.dir_mode())?;
    hook("profile-staged")?;
    dir.mkdir_mode("generations", policy.dir_mode())?;
    dir.sync()?;
    profiles.sync()?;
    hook("profile-prepared")?;
    hook("before-commit")?;
    commit(&profiles, &stage, name, hook)?;
    Ok(true)
}

/// Remove a profile: refused for `default`, and for a profile that still has
/// packages unless `yes`. Its state must be clean (as for every mutation).
/// Returns the number of packages it held.
pub fn remove(target: &Target, name: &str, yes: bool, dry: bool, hook: Hook) -> Result<usize> {
    if !scope::valid_profile(name) {
        return Err(Error::Invalid("invalid profile name"));
    }
    if name == scope::DEFAULT {
        return Err(Error::Invalid("the default profile cannot be removed"));
    }
    let named = with(target, name);
    let policy = named.policy();
    // Take the scope lock BEFORE looking at the profile and decide everything
    // under it (exists, database, audit, package count): a profile that looked
    // empty must not be retired after another process installed into it.
    let root = store::open_root(&named.state, policy, false, named.public)?
        .ok_or_else(|| store::no_profile(name))?;
    let lock = match store::lock(&root, false) {
        Err(Error::Io(ffi::ENOENT)) => return Err(store::no_profile(name)),
        other => other?,
    };
    hook("locked")?;
    let access = if dry { Access::Read } else { Access::Write };
    // Both stay alive (holding the lock) until the commit.
    let (store, _lock) = match store::presence(&root, name)? {
        Presence::Absent => return Err(store::no_profile(name)),
        Presence::Inactive => (None, Some(lock)),
        Presence::Active => (Some(Store::locked(&named, root.dir(".")?, Some(lock), access)?), None),
    };
    let packages = match &store {
        Some(s) => {
            s.audit()?;
            s.db.packages.len()
        }
        None => 0,
    };
    if packages > 0 && !yes {
        return Err(Error::Confirm(format!(
            "profile {} still has {} installed package version(s); pass --yes to remove it",
            name, packages
        )));
    }
    if dry {
        return Ok(packages);
    }
    hook("checked")?;
    let profiles = root.managed_dir("profiles", false, policy)?;
    let retired = format!(".removed-{}-{}", name, fs::random_name("")?);
    hook("before-commit")?;
    commit(&profiles, name, &retired, hook)?;
    Ok(packages)
}

/// The single rename that creates or removes a profile; errors after it are
/// commit-uncertain, as for a generation switch.
fn commit(profiles: &Fd, from: &str, to: &str, hook: Hook) -> Result<()> {
    profiles.rename(from, profiles, to)?;
    if let Err(e) = hook("committed").and_then(|()| profiles.sync()) {
        return Err(uncertain(e));
    }
    hook("commit-synced").map_err(uncertain)
}
fn uncertain(e: Error) -> Error {
    match e {
        Error::Io(n) => Error::CommitUncertain(n),
        _ => Error::CommitUncertain(ffi::EIO),
    }
}
