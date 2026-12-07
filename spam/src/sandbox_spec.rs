//! What a build sandbox run is given, and the checks every part of it must pass
//! before anything is opened or started (Stage 8 #11 part 1, D-112). Pure code: no
//! system calls, so it is tested exhaustively on any host.

/// A host directory and the absolute path where the build script sees it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Bind<'a> {
    /// Absolute host path; every component must be a real directory (no symlink).
    pub host: &'a str,
    /// Absolute path inside the sandbox.
    pub inside: &'a str,
}

/// Limits of one run. `seconds` bounds the whole run, setup included; the others are
/// resource limits (setrlimit(2), soft = hard) set in the script's process just before
/// its exec, so they bind the script and everything it starts but not the sandbox's
/// init, which copies the output (a file-size limit does not cut the build log); None
/// keeps the caller's own limit. `processes` counts every process of the sandbox's
/// user namespace, the init included. Core dumps are always disabled (D-112).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Limits {
    pub seconds: u32,
    pub cpu_seconds: Option<u64>,
    pub file_size: Option<u64>,
    pub processes: Option<u64>,
    pub open_files: Option<u64>,
    pub address_space: Option<u64>,
}

/// One build script run.
#[derive(Debug, Clone, Copy)]
pub struct Spec<'a> {
    /// Absolute path inside the sandbox of the program to execute (for example
    /// `/bin/slopsh`); it must lie inside one of the binds.
    pub program: &'a str,
    /// Its arguments after argv[0] (argv[0] is `program`).
    pub args: &'a [&'a str],
    /// The complete environment, `NAME=value` each; nothing else is passed on.
    pub env: &'a [&'a str],
    /// Read-only directories (the base system's /bin, build dependencies, sources).
    pub inputs: &'a [Bind<'a>],
    /// The one writable directory (build and output area); also the working directory.
    pub build: Bind<'a>,
    /// Where the script's stdout and stderr go: a regular file or a pipe, open with
    /// `O_WRONLY` or `O_RDWR` (not `O_PATH`). The script never holds it: it writes into
    /// a pipe of the sandbox's own, which the sandbox's init copies into this
    /// descriptor. A write error on it (EFBIG, ENOSPC, EPIPE, ...) stops the run with
    /// `Error::Output(errno)`; a non-blocking descriptor is waited on, never dropped
    /// from, and its flags are not changed. Stdin is always /dev/null.
    pub output: i32,
    pub limits: Limits,
    /// Which input (index into `inputs`) is the base system's `/bin`, if any. It is
    /// bound read-only as it is, but the run is refused unless it and every entry in it
    /// are owned by root and not writable by group or others (`Error::BaseBin`; owner's
    /// answer, D-112; `sandbox::check_base_bin` has the exact rule).
    pub base_bin: Option<usize>,
}

pub const MAX_INPUTS: usize = 64;
pub const MAX_ARGS: usize = 1024;
pub const MAX_ENV: usize = 1024;
/// Bytes of all arguments and environment strings together.
pub const MAX_STRING_BYTES: usize = 128 * 1024;
pub const MAX_PATH: usize = 4095;
pub const MAX_COMPONENT: usize = 255;
/// One week.
pub const MAX_SECONDS: u32 = 7 * 24 * 60 * 60;
/// Paths inside the sandbox that the sandbox itself provides.
pub const RESERVED_INSIDE: [&str; 2] = ["/proc", "/dev"];
/// Host trees that can never be a bind source.
pub const FORBIDDEN_HOST: [&str; 3] = ["/proc", "/sys", "/dev"];

/// A normalised absolute path: starts with '/', no empty, "." or ".." component, no
/// trailing '/', no NUL, at most MAX_PATH bytes with components of at most
/// MAX_COMPONENT bytes. "/" itself is accepted here; callers refuse it where needed.
pub fn check_path(path: &str) -> Result<(), &'static str> {
    if path.len() > MAX_PATH {
        return Err("path too long");
    }
    if path.bytes().any(|b| b == 0) {
        return Err("NUL in path");
    }
    let rest = path.strip_prefix('/').ok_or("path is not absolute")?;
    if rest.is_empty() {
        return Ok(());
    }
    for component in rest.split('/') {
        match component {
            "" => return Err("empty path component"),
            "." | ".." => return Err("dot component in path"),
            c if c.len() > MAX_COMPONENT => return Err("path component too long"),
            _ => {}
        }
    }
    Ok(())
}

/// True when `outer` is `inner` or one of its ancestors (both normalised).
pub fn contains(outer: &str, inner: &str) -> bool {
    outer == "/"
        || inner == outer
        || inner.len() > outer.len()
            && inner.starts_with(outer)
            && inner.as_bytes()[outer.len()] == b'/'
}

fn check_bind(bind: &Bind) -> Result<(), &'static str> {
    check_path(bind.host)?;
    check_path(bind.inside)?;
    if bind.host == "/" {
        return Err("the host root cannot be a bind source");
    }
    if FORBIDDEN_HOST.iter().any(|f| contains(f, bind.host)) {
        return Err("/proc, /sys and /dev cannot be bind sources");
    }
    if bind.inside == "/" {
        return Err("a bind cannot cover the sandbox root");
    }
    if RESERVED_INSIDE
        .iter()
        .any(|r| contains(r, bind.inside) || contains(bind.inside, r))
    {
        return Err("a bind cannot cover or lie in /proc or /dev");
    }
    Ok(())
}

fn check_env(entry: &str) -> Result<&str, &'static str> {
    let (name, _) = entry.split_once('=').ok_or("environment entry without '='")?;
    let mut bytes = name.bytes();
    match bytes.next() {
        Some(b) if b == b'_' || b.is_ascii_alphabetic() => {}
        _ => return Err("invalid environment variable name"),
    }
    if !bytes.all(|b| b == b'_' || b.is_ascii_alphanumeric()) {
        return Err("invalid environment variable name");
    }
    Ok(name)
}

fn check_limit(value: Option<u64>) -> Result<(), &'static str> {
    match value {
        Some(0) => Err("a resource limit of 0"),
        Some(v) if v == u64::MAX => Err("an infinite resource limit (use None)"),
        _ => Ok(()),
    }
}

/// Checks a specification. Nothing is opened: host paths are checked again, without
/// following symlinks, when the sandbox opens them.
pub fn check(spec: &Spec) -> Result<(), &'static str> {
    if spec.inputs.len() > MAX_INPUTS {
        return Err("too many inputs");
    }
    let mut binds = alloc::vec::Vec::with_capacity(spec.inputs.len() + 1);
    binds.extend_from_slice(spec.inputs);
    binds.push(spec.build);
    for bind in &binds {
        check_bind(bind)?;
    }
    for (i, a) in binds.iter().enumerate() {
        for b in &binds[i + 1..] {
            if contains(a.inside, b.inside) || contains(b.inside, a.inside) {
                return Err("bind targets overlap");
            }
        }
    }
    for input in spec.inputs {
        if contains(input.host, spec.build.host) || contains(spec.build.host, input.host) {
            return Err("the build directory overlaps an input");
        }
    }
    check_path(spec.program)?;
    if !binds
        .iter()
        .any(|b| spec.program != b.inside && contains(b.inside, spec.program))
    {
        return Err("the program is not inside a bind");
    }
    if spec.args.len() > MAX_ARGS {
        return Err("too many arguments");
    }
    if spec.env.len() > MAX_ENV {
        return Err("too many environment entries");
    }
    let mut total = spec.program.len() + 1;
    for s in spec.args.iter().chain(spec.env.iter()) {
        if s.bytes().any(|b| b == 0) {
            return Err("NUL in an argument or environment entry");
        }
        total = total.saturating_add(s.len() + 1);
    }
    if total > MAX_STRING_BYTES {
        return Err("arguments and environment too large");
    }
    for (i, entry) in spec.env.iter().enumerate() {
        let name = check_env(entry)?;
        if spec.env[..i]
            .iter()
            .any(|other| other.split_once('=').map(|p| p.0) == Some(name))
        {
            return Err("duplicate environment variable");
        }
    }
    if spec.limits.seconds == 0 || spec.limits.seconds > MAX_SECONDS {
        return Err("time limit out of range");
    }
    for value in [
        spec.limits.cpu_seconds,
        spec.limits.file_size,
        spec.limits.processes,
        spec.limits.open_files,
        spec.limits.address_space,
    ] {
        check_limit(value)?;
    }
    // 0-2 are all the script needs to start; 4 leaves it at least one file to open.
    if spec.limits.open_files.is_some_and(|n| n < 4) {
        return Err("fewer than 4 open files");
    }
    if spec.output < 0 {
        return Err("invalid output descriptor");
    }
    if spec.base_bin.is_some_and(|i| i >= spec.inputs.len()) {
        return Err("the base /bin is not one of the inputs");
    }
    Ok(())
}
