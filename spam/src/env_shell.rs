//! `spam env shell NAME` (Stage 8 #12, D-136): start the user's shell with the
//! named profile's programs first in PATH. An environment is a named profile
//! (D-093); nothing else is isolated (owners' answer 10): the shell inherits the
//! caller's whole environment, working directory and descriptors, with PATH
//! changed and `SPAM_ENV` set to the profile's name.
//!
//! `plan` decides everything and opens the profile like a query (audited, so a
//! damaged profile is never put on PATH); `environment` is the pure part the
//! unit cases test; `exec` replaces the process, so the shell's exit status is
//! the command's. Nothing is written.
use crate::{
    fs::{Error, Result},
    scope::{self, Target},
    store::{Access, Store},
};
use alloc::{
    ffi::CString,
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use sloplibc::ffi;

/// The variable that marks the shell (its value is the profile name).
pub const MARKER: &str = "SPAM_ENV";
/// The shell when `SHELL` is unset or empty (what `login` gives every account).
pub const DEFAULT_SHELL: &str = "/bin/slopsh";
/// slopsh uses `SH_DEFAULT_PATH` when PATH is unset. SPAM also uses it for
/// an empty PATH (slopsh would search the current directory). It is appended after the profile's bin so system commands stay
/// reachable while nothing else is isolated (owners' answer 10).
const DEFAULT_PATH: &str = "/bin:/usr/bin";
/// Longest `SHELL` value accepted (as for arguments).
const MAX_SHELL: usize = 4095;

/// What `exec` runs.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Launch {
    pub profile: String,
    pub shell: String,
    /// Where `shell` came from, for the error when it cannot be started.
    pub source: &'static str,
    pub argv: Vec<String>,
    /// The directory put first in PATH: `STATE/profiles/NAME/current/tree/bin`.
    pub bin: String,
    /// The new PATH value.
    pub path: String,
    /// The shell's complete environment (`NAME=value` each).
    pub env: Vec<Vec<u8>>,
}

/// The caller's environment as given to this process.
pub fn current() -> Vec<&'static [u8]> {
    let mut out = Vec::new();
    let mut p = ffi::environ();
    if p.is_null() {
        return out;
    }
    // SAFETY: environ is a NULL-terminated array of NUL-terminated strings set up
    // by the startup code from the initial stack; spam never calls setenv, so the
    // array and its strings live for the whole process.
    unsafe {
        while !(*p).is_null() {
            let s = *p;
            out.push(core::slice::from_raw_parts(s.cast::<u8>(), ffi::strlen(s)));
            p = p.add(1);
        }
    }
    out
}

fn variable<'a>(env: &[&'a [u8]], name: &str) -> Option<&'a [u8]> {
    env.iter().find_map(|e| {
        e.strip_prefix(name.as_bytes())
            .and_then(|rest| rest.strip_prefix(b"="))
    })
}

/// No byte the terminal or PATH would read differently: control characters,
/// and `:` (the PATH separator) when `path` is set.
fn plain(text: &str, path: bool) -> bool {
    !text.chars().any(|c| c.is_control() || (path && c == ':'))
}

/// The shell to start: `SHELL` when set (an absolute path), else /bin/slopsh.
pub fn shell(env: &[&[u8]]) -> Result<String> {
    let Some(value) = variable(env, "SHELL").filter(|v| !v.is_empty()) else {
        return Ok(DEFAULT_SHELL.to_string());
    };
    let text = core::str::from_utf8(value)
        .ok()
        .filter(|t| t.starts_with('/') && t.len() <= MAX_SHELL && plain(t, false))
        .ok_or(Error::Invalid(
            "SHELL must be an absolute path without control characters (unset it to start /bin/slopsh)",
        ))?;
    Ok(text.to_string())
}

/// The shell's environment: every entry of `env` except PATH, then PATH with
/// `bin` in front of the caller's PATH (when PATH is unset or empty, `bin`
/// followed by the shell's default `/bin:/usr/bin`) and `SPAM_ENV=NAME`. Refused:
/// a caller already inside `spam env shell` (nesting) and a PATH that is not
/// UTF-8. `name` must be a valid profile name and `bin` free of `:` and control
/// characters (`plan` checks both).
pub fn environment(env: &[&[u8]], bin: &str, name: &str) -> Result<(String, Vec<Vec<u8>>)> {
    if !scope::valid_profile(name) || !plain(bin, true) || !bin.starts_with('/') {
        return Err(Error::Invalid("unsafe environment profile"));
    }
    if variable(env, MARKER).is_some() {
        return Err(Error::Invalid(
            "already inside spam env shell (SPAM_ENV is set); exit that shell first: environments do not nest",
        ));
    }
    let path = match variable(env, "PATH") {
        None | Some(b"") => format!("{}:{}", bin, DEFAULT_PATH),
        Some(old) => {
            let old = core::str::from_utf8(old).map_err(|_| Error::Invalid("PATH must be UTF-8"))?;
            format!("{}:{}", bin, old)
        }
    };
    let mut out: Vec<Vec<u8>> = env
        .iter()
        .filter(|e| !e.starts_with(b"PATH="))
        .map(|e| e.to_vec())
        .collect();
    out.push(format!("PATH={}", path).into_bytes());
    out.push(format!("{}={}", MARKER, name).into_bytes());
    Ok((path, out))
}

/// Decide what `spam env shell NAME` runs. The profile must be a named profile
/// (not `default`, which is already integrated) with an active generation that
/// passes `spam check`'s audit; its path must not contain `:` or control
/// characters.
pub fn plan(target: &Target, name: &str, env: &[&[u8]]) -> Result<Launch> {
    if !scope::valid_profile(name) {
        return Err(Error::Invalid("invalid profile name"));
    }
    if name == scope::DEFAULT {
        return Err(Error::Invalid(
            "spam env shell takes a named profile: the default profile's programs are already on PATH (~/.local/bin in the user scope, the login PATH in the system scope)",
        ));
    }
    let mut t = target.clone();
    t.profile = name.to_string();
    t.bin = None;
    let bin = format!("{}/current/tree/bin", t.shown_profile());
    if !plain(&bin, true) {
        return Err(Error::Invalid(
            "the profile's path contains ':' or a control character, so it cannot be put on PATH",
        ));
    }
    {
        let store = Store::open(&t, Access::Read)?.ok_or_else(|| {
            Error::Repo(
                "not-found",
                format!(
                    "profile {} has no packages yet (install one with spam install … --profile {})",
                    name, name
                ),
            )
        })?;
        store.check_pending()?;
        store.audit()?;
        // The store (and the scope lock it holds) is released here, before exec.
    }
    let shell = shell(env)?;
    let source = if variable(env, "SHELL").is_some_and(|v| !v.is_empty()) {
        "from SHELL"
    } else {
        "the default, as SHELL is unset or empty"
    };
    let (path, env) = environment(env, &bin, name)?;
    Ok(Launch {
        profile: name.to_string(),
        argv: vec![shell.clone()],
        shell,
        source,
        bin,
        path,
        env,
    })
}

/// Replace this process with the shell. Returns only on failure.
pub fn exec(launch: &Launch) -> Error {
    let program = match CString::new(launch.shell.as_bytes()) {
        Ok(p) => p,
        Err(_) => return Error::Invalid("SHELL contains a NUL byte"),
    };
    let mut strings = Vec::new();
    for a in &launch.argv {
        match CString::new(a.as_bytes()) {
            Ok(c) => strings.push(c),
            Err(_) => return Error::Invalid("argument contains a NUL byte"),
        }
    }
    let argc = strings.len();
    for e in &launch.env {
        match CString::new(e.clone()) {
            Ok(c) => strings.push(c),
            Err(_) => return Error::Invalid("environment entry contains a NUL byte"),
        }
    }
    let mut argv: Vec<*const ffi::c_char> = strings[..argc].iter().map(|c| c.as_ptr()).collect();
    argv.push(core::ptr::null());
    let mut envp: Vec<*const ffi::c_char> = strings[argc..].iter().map(|c| c.as_ptr()).collect();
    envp.push(core::ptr::null());
    // SAFETY: program, argv and envp are NUL-terminated strings in NULL-terminated
    // arrays that outlive the call; execve returns only on failure.
    unsafe { ffi::execve(program.as_ptr(), argv.as_ptr(), envp.as_ptr()) };
    let why = crate::cli::message(&Error::Io(ffi::errno()));
    Error::Repo(
        "io",
        format!("cannot start {} ({}): {}", launch.shell, launch.source, why),
    )
}
