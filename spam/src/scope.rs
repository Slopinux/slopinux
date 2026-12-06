//! Scopes and profile paths (Stage 8 #8, D-093). Pure: selecting a scope from
//! the caller's uid and flags, validating profile names and building the state,
//! profile and executable-link paths. Nothing here touches the filesystem.
use crate::fs::{Error, Policy, Result};
use alloc::{format, string::String};

/// The system scope's state directory (D-093 decision 3).
pub const SYSTEM_STATE: &str = "/var/lib/spam";
/// The profile that always exists and whose executables are integrated.
pub const DEFAULT: &str = "default";
/// Longest profile name.
pub const MAX_PROFILE: usize = 64;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    User,
    System,
}
impl Kind {
    pub fn text(self) -> &'static str {
        match self {
            Self::User => "user",
            Self::System => "system",
        }
    }
    pub fn policy(self) -> Policy {
        match self {
            Self::User => Policy::Private,
            Self::System => Policy::Shared,
        }
    }
}

/// Why a scope cannot be selected. `Usage` is a command-line error (exit 2);
/// `Refused` is a privilege refusal (exit 1).
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Refusal {
    Usage(&'static str),
    Refused(&'static str),
}

/// D-093 decision 7: root without a flag uses the system scope, an ordinary
/// user their user scope; `--system` needs root and nothing escalates.
/// `--user` as root is refused until the owner decides what it means (the most
/// conservative choice; question in D-093). Keep this the only place deciding it.
pub fn select(uid: u32, user: bool, system: bool) -> core::result::Result<Kind, Refusal> {
    match (user, system) {
        (true, true) => Err(Refusal::Usage("--user and --system cannot be combined")),
        (false, true) if uid != 0 => Err(Refusal::Refused(
            "--system requires root; spam never gains privileges itself (run it as root)",
        )),
        (false, true) => Ok(Kind::System),
        (true, false) if uid == 0 => Err(Refusal::Refused(
            "--user is not available to root yet; root uses the system scope (omit --user or pass --system)",
        )),
        (true, false) => Ok(Kind::User),
        (false, false) if uid == 0 => Ok(Kind::System),
        (false, false) => Ok(Kind::User),
    }
}

/// A profile name: 1–64 ASCII letters, digits, `.`, `_` or `-`, starting with a
/// letter or digit (so it is one safe path component and never a staging name).
pub fn valid_profile(name: &str) -> bool {
    let b = name.as_bytes();
    !b.is_empty()
        && b.len() <= MAX_PROFILE
        && b[0].is_ascii_alphanumeric()
        && b.iter().all(|c| c.is_ascii_alphanumeric() || b"._-".contains(c))
}

/// Everything a command needs to find its state.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Target {
    pub kind: Kind,
    /// The state directory as given (`--root`) or derived.
    pub state: String,
    pub profile: String,
    /// `~/.local/bin` when this target's executables are linked there: the user
    /// scope's default profile at its default state directory only.
    pub bin: Option<String>,
    /// The system scope's own `/var/lib/spam` (not an explicit `--root`): its
    /// path must be searchable by every user, since it is on every PATH.
    pub public: bool,
}

/// The state path as stored and linked: absolute, single slashes, no trailing one.
pub fn normal(path: &str) -> String {
    let mut out = String::new();
    for part in path.split('/').filter(|s| !s.is_empty()) {
        out.push('/');
        out.push_str(part);
    }
    if out.is_empty() {
        out.push('/');
    }
    out
}

impl Target {
    /// Build the target. `home` is $HOME, needed only for the user scope
    /// without `--root`. An explicit `--root` selects an independent state
    /// directory with the same layout and never touches ~/.local/bin.
    pub fn new(kind: Kind, root: Option<&str>, profile: &str, home: Option<&str>) -> Result<Self> {
        if !valid_profile(profile) {
            return Err(Error::Invalid("invalid profile name"));
        }
        let (state, bin) = match (kind, root) {
            (_, Some(root)) => (String::from(root), None),
            (Kind::System, None) => (String::from(SYSTEM_STATE), None),
            (Kind::User, None) => {
                let home = home
                    .filter(|p| p.starts_with('/') && normal(p) != "/")
                    .ok_or(Error::Invalid("set HOME or pass --root DIR"))?;
                let home = normal(home);
                (
                    format!("{}/.local/share/spam", home),
                    (profile == DEFAULT).then(|| format!("{}/.local/bin", home)),
                )
            }
        };
        Ok(Self {
            kind,
            public: kind == Kind::System && root.is_none(),
            state,
            profile: String::from(profile),
            bin,
        })
    }
    pub fn policy(&self) -> Policy {
        self.kind.policy()
    }
    /// The normalised state path: the text store links are built from.
    pub fn shown_state(&self) -> String {
        normal(&self.state)
    }
    /// The normalised profile directory.
    pub fn shown_profile(&self) -> String {
        profile_path(&self.shown_state(), &self.profile)
    }
    /// The profile directory under the state path as given.
    pub fn given_profile(&self) -> String {
        profile_path(self.state.trim_end_matches('/'), &self.profile)
    }
}

/// `STATE/profiles/NAME`.
pub fn profile_path(state: &str, profile: &str) -> String {
    format!("{}/profiles/{}", state, profile)
}

/// The text of the link `~/.local/bin/NAME`: a stable path through the default
/// profile's `current` pointer, so a generation switch needs no relinking.
pub fn link_text(state: &str, name: &str) -> String {
    format!("{}/current/tree/bin/{}", profile_path(&normal(state), DEFAULT), name)
}
