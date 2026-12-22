//! The isolated build sandbox (Stage 8 #11 part 1, D-112; docs/spam/README.md "Build
//! sandbox"). `run` executes one untrusted build script for the calling ordinary user,
//! as the fixed build ID (`BUILD_UID`/`BUILD_GID`) in new user, mount, PID, network,
//! UTS and IPC namespaces, inside a fresh root that
//! holds only the declared binds plus a minimal /proc and /dev, with no capabilities,
//! no_new_privs and no network, and returns when every process of the sandbox is gone.
//!
//! Every setup step is checked, and the base system's /bin is held to the owner's
//! rule (`check_base_bin`); a failure aborts before the script runs and names the
//! step. There is no fallback to weaker isolation (owner decision 2). Once the script
//! runs, a write error on the output ends the sandbox at once (`Error::Output`).

use crate::sandbox_child;
pub use crate::sandbox_spec::{check, Bind, Limits, Spec};
use alloc::{ffi::CString, string::String, vec::Vec};
use sloplibc::ffi;

/// Why a run did not produce an outcome.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Error {
    /// The specification was refused (see `sandbox_spec::check`).
    Invalid(&'static str),
    /// A real, effective or saved user or group ID of the caller, or a supplementary
    /// group, is 0. Builds never run as root (owner decision 3).
    Root,
    /// The caller's environment does not let the sandbox verify its isolation.
    Unverifiable(&'static str),
    /// A descriptor or host path is not safe to hand to the sandbox: an output that is
    /// not a regular file or pipe open for writing, a host path with a symbolic link,
    /// a component another user owns or could change, or a build directory that is
    /// not the caller's own mode-0700 directory.
    Unsafe(&'static str),
    /// The input given as the base system's `/bin` (`Spec::base_bin`) is refused
    /// (owner's answer, D-112): its first offending entry in byte order ("." for the
    /// directory itself) and why. Checked before anything is created.
    BaseBin { entry: String, problem: &'static str },
    /// This user cannot create a user namespace (errno): the kernel refuses it, or a
    /// system-call filter does (a container's seccomp profile gives EPERM). The build
    /// cannot run (owner decision 2).
    UserNamespaces(i32),
    /// A setup step failed with errno; the script did not run (it is never started
    /// after a setup step fails).
    Setup { step: Step, errno: i32 },
    /// Part of the script's output could not be written to the output descriptor
    /// (errno: EFBIG, ENOSPC, EPIPE, ...). The sandbox was ended at once, the script
    /// with it; the output is incomplete (owner's answer, D-112: the build fails).
    Output(i32),
    /// The sandbox ended without reporting how the script ended: a raw wait status
    /// (killed from outside, or failed in a way it could not report), or a negative
    /// errno when waiting failed. The script may or may not have run.
    Lost(i32),
}

/// How the script ended.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Outcome {
    /// Exit status of the script.
    Exited(i32),
    /// The script was ended by this signal.
    Signaled(i32),
    /// The time limit passed; everything in the sandbox was killed.
    TimedOut,
}

macro_rules! steps {
    ($($variant:ident = $code:literal $name:literal,)*) => {
        /// A setup step, in the order they run (docs/spam/README.md lists what each does).
        #[derive(Debug, Clone, Copy, PartialEq, Eq)]
        pub enum Step { $($variant = $code,)* }
        impl Step {
            /// Stable name used in messages and tests.
            pub fn name(self) -> &'static str {
                match self { $(Self::$variant => $name,)* }
            }
            pub fn from_code(code: u8) -> Option<Self> {
                match code { $($code => Some(Self::$variant),)* _ => None }
            }
            pub const ALL: &'static [Step] = &[$(Self::$variant,)*];
        }
    };
}
steps! {
    Output = 1 "output",
    Pipe = 2 "pipe",
    Clone = 3 "clone",
    Parent = 4 "parent",
    Setgroups = 5 "setgroups",
    UidMap = 6 "uid-map",
    GidMap = 7 "gid-map",
    NestedUserNamespaces = 8 "nested-user-namespaces",
    Unshare = 9 "unshare",
    PrivateMounts = 10 "private-mounts",
    OpenInput = 11 "open-input",
    OpenBuild = 12 "open-build",
    OpenDevice = 13 "open-device",
    StageRoot = 14 "stage-root",
    MountPoint = 15 "mount-point",
    Bind = 16 "bind",
    Remount = 17 "remount",
    Dev = 18 "dev",
    Proc = 19 "proc",
    PivotRoot = 20 "pivot-root",
    DetachOldRoot = 21 "detach-old-root",
    ReadOnlyRoot = 22 "read-only-root",
    Hostname = 23 "hostname",
    WorkDir = 24 "workdir",
    Session = 25 "session",
    ResourceLimits = 26 "resource-limits",
    CloseDescriptors = 27 "close-descriptors",
    NoNewPrivs = 28 "no-new-privs",
    BoundingSet = 29 "bounding-set",
    Ambient = 30 "ambient",
    SecureBits = 31 "securebits",
    Capabilities = 32 "capabilities",
    Dumpable = 33 "dumpable",
    Fork = 34 "fork",
    Stdio = 35 "stdio",
    Exec = 36 "exec",
    // Added in the PR #121 review round; codes stay stable.
    Signals = 38 "signals",
    InitStdio = 39 "init-stdio",
    Relay = 40 "relay",
    Overlap = 41 "overlap",
    // Added for the owner's answer on the base /bin (D-112).
    BaseBin = 42 "base-bin",
    Seccomp = 43 "seccomp",
    Wait = 37 "wait",
}

impl core::fmt::Display for Error {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        match self {
            Self::Invalid(why) => write!(f, "invalid sandbox specification: {}", why),
            Self::Root => write!(f, "build scripts never run as root (uid or gid 0)"),
            Self::Unverifiable(why) => write!(f, "cannot verify the sandbox's isolation: {}", why),
            Self::Unsafe(why) => write!(f, "unsafe sandbox input: {}", why),
            Self::UserNamespaces(e) => write!(
                f,
                "user namespaces are not available to this user here (errno {}): the \
                 kernel or a system-call filter refuses them; builds cannot run without them",
                e
            ),
            Self::Setup { step, errno } => {
                write!(f, "sandbox setup failed at step {} (errno {})", step.name(), errno)
            }
            Self::Output(e) => write!(
                f,
                "the build's output could not be written (errno {}); the build was stopped",
                e
            ),
            Self::BaseBin { entry, problem } => {
                write!(f, "the base system's /bin is refused: {}: {}", entry, problem)
            }
            Self::Lost(status) => write!(
                f,
                "the sandbox ended without reporting the script's end ({}); the script may have run",
                status
            ),
        }
    }
}

/// Report messages from the sandbox to `run`: kind, step code, little-endian value.
pub const MESSAGE: usize = 6;
pub const REPORT_SETUP: u8 = 1;
pub const REPORT_STATUS: u8 = 2;
/// The sandbox's init could not wait for the script any more (errno); the script
/// may have run.
pub const REPORT_LOST: u8 = 3;
/// Writing the script's output failed (errno); the sandbox ends at once.
pub const REPORT_OUTPUT: u8 = 4;

/// proc(5) and tmpfs filesystem types (statfs(2) f_type).
pub(crate) const PROC_SUPER_MAGIC: i64 = 0x9fa0;
pub(crate) const TMPFS_MAGIC: i64 = 0x0102_1994;

const SIGKILL: i32 = 9;
const POLLIN: i16 = 1;

/// The user and group ID every build script has inside the sandbox, on every machine
/// and for every caller (owner's answer, D-112): reproducible builds see the same
/// owner everywhere. Not 0 (root), not 65534 (the kernel's overflow ID, which every
/// unmapped owner shows as), not 1000 (the usual first user, so it can never be
/// mistaken for the caller's own ID). Fixed forever: changing it changes build output
/// that records owners.
pub const BUILD_UID: u32 = 7000;
pub const BUILD_GID: u32 = 7000;

/// The caller's identity; refused if any part of it is root.
#[derive(Debug, Clone, Copy)]
pub(crate) struct Identity {
    pub uid: u32,
    pub gid: u32,
}

pub(crate) fn identity() -> Result<Identity, Error> {
    let (mut ruid, mut euid, mut suid) = (0u32, 0u32, 0u32);
    let (mut rgid, mut egid, mut sgid) = (0u32, 0u32, 0u32);
    // SAFETY: each pointer refers to a live, writable u32.
    let uids = unsafe { ffi::getresuid(&mut ruid, &mut euid, &mut suid) };
    // SAFETY: as above.
    let gids = unsafe { ffi::getresgid(&mut rgid, &mut egid, &mut sgid) };
    if uids != 0 || gids != 0 {
        return Err(Error::Unverifiable("cannot read the caller's user and group IDs"));
    }
    if [ruid, euid, suid, rgid, egid, sgid].contains(&0) {
        return Err(Error::Root);
    }
    if ruid != euid || ruid != suid || rgid != egid || rgid != sgid {
        return Err(Error::Unverifiable("real, effective and saved IDs differ"));
    }
    let mut groups = [0u32; 256];
    // SAFETY: the buffer holds groups.len() entries.
    let n = unsafe { ffi::getgroups(groups.len() as i32, groups.as_mut_ptr()) };
    if n < 0 {
        return Err(Error::Unverifiable("cannot read the supplementary groups"));
    }
    if groups[..n as usize].contains(&0) {
        return Err(Error::Root);
    }
    Ok(Identity { uid: ruid, gid: rgid })
}

fn statfs_type(path: &str) -> Option<i64> {
    let path = CString::new(path).ok()?;
    let mut st = core::mem::MaybeUninit::<ffi::Statfs>::zeroed();
    // SAFETY: path is terminated; st is writable memory of the C struct's size.
    if unsafe { ffi::statfs(path.as_ptr(), st.as_mut_ptr()) } != 0 {
        return None;
    }
    // SAFETY: statfs succeeded and filled the structure.
    Some(unsafe { st.assume_init() }.f_type)
}

/// A failure while the user namespace's identity is set up that means unprivileged
/// user namespaces are unavailable here (a security module or policy that lets the
/// namespace be created but not used), not a fault of the sandbox: EPERM or EACCES on
/// the setgroups, uid_map or gid_map write. Every other step keeps its own error.
pub fn user_namespace_refusal(step: Step, errno: i32) -> bool {
    matches!(step, Step::Setgroups | Step::UidMap | Step::GidMap) && [ffi::EPERM, EACCES].contains(&errno)
}

const EACCES: i32 = 13;

/// The output descriptor must be a regular file or a pipe, open with O_WRONLY or
/// O_RDWR (Linux's special access mode 3 allows neither read nor write), and not an
/// O_PATH descriptor. The script never receives it (the sandbox's init copies the
/// script's output into it), but it must be something writing to cannot misuse.
fn check_output(fd: i32) -> Result<(), Error> {
    let mut st = core::mem::MaybeUninit::<ffi::Stat>::zeroed();
    // SAFETY: st is writable memory of the C stat structure's size.
    if unsafe { ffi::fstat(fd, st.as_mut_ptr()) } != 0 {
        return Err(Error::Setup { step: Step::Output, errno: ffi::errno() });
    }
    // SAFETY: fstat succeeded.
    let kind = unsafe { st.assume_init() }.st_mode & ffi::S_IFMT;
    // SAFETY: F_GETFL takes no argument.
    let flags = unsafe { ffi::fcntl(fd, ffi::F_GETFL) };
    if flags < 0 {
        return Err(Error::Setup { step: Step::Output, errno: ffi::errno() });
    }
    if flags & ffi::O_PATH != 0 {
        return Err(Error::Unsafe("the output is an O_PATH descriptor"));
    }
    if kind != ffi::S_IFREG && kind != ffi::S_IFIFO {
        return Err(Error::Unsafe("the output must be a regular file or a pipe"));
    }
    // O_WRONLY or O_RDWR; O_RDONLY and Linux's special access mode 3 are refused.
    if !matches!(flags & ffi::O_ACCMODE, 1 | 2) {
        return Err(Error::Unsafe("the output is not open for writing"));
    }
    Ok(())
}

/// SPAM's state-path rule (fs.rs `absolute_with`) for every component of a host path,
/// checked with the caller's real IDs before any namespace exists: no symbolic link,
/// every component owned by root or the caller, and not writable by group or others
/// unless it is a root-owned sticky directory (such as /tmp). Nobody but root and the
/// caller can then change what the path names before the sandbox opens it. The build
/// directory itself must be the caller's, mode 0700 exactly.
fn check_host_path(path: &str, uid: u32, build: bool) -> Result<(), Error> {
    let mut prefix = String::new();
    let components: Vec<&str> = path.split('/').filter(|c| !c.is_empty()).collect();
    for (i, component) in components.iter().enumerate() {
        prefix.push('/');
        prefix.push_str(component);
        let c = CString::new(prefix.as_str()).map_err(|_| Error::Invalid("NUL in path"))?;
        let mut st = core::mem::MaybeUninit::<ffi::Stat>::zeroed();
        // SAFETY: c is terminated, st writable; AT_SYMLINK_NOFOLLOW (0x100).
        if unsafe { ffi::fstatat(ffi::AT_FDCWD, c.as_ptr(), st.as_mut_ptr(), 0x100) } != 0 {
            let errno = ffi::errno();
            let step = if build { Step::OpenBuild } else { Step::OpenInput };
            return Err(Error::Setup { step, errno });
        }
        // SAFETY: fstatat succeeded.
        let st = unsafe { st.assume_init() };
        if st.st_mode & ffi::S_IFMT == ffi::S_IFLNK {
            return Err(Error::Unsafe("a host path contains a symbolic link"));
        }
        let root_sticky = st.st_uid == 0 && st.st_mode & 0o1000 != 0;
        if st.st_uid != 0 && st.st_uid != uid {
            return Err(Error::Unsafe("a host path component belongs to another user"));
        }
        if st.st_mode & 0o022 != 0 && !root_sticky {
            return Err(Error::Unsafe("a host path component is writable by group or others"));
        }
        if build && i + 1 == components.len() && (st.st_uid != uid || st.st_mode & 0o7777 != 0o700) {
            return Err(Error::Unsafe("the build directory must be the caller's own, mode 0700"));
        }
    }
    Ok(())
}

/// Most entries the base system's /bin may have (the real image has 43).
pub const MAX_BASE_BIN_ENTRIES: usize = 4096;

/// The owner's rule for the base system's /bin (D-112): the build is refused unless
/// the directory and every entry in it are owned by root and not writable by group or
/// others. Run in the caller with its real IDs (inside the user namespace root's files
/// cannot be told from anyone else's). Entries are examined without following
/// symbolic links, in byte order, through the opened directory:
/// - a regular file: owned by root, mode without group/other write (set-ID bits are
///   allowed; inside, every mount is `nosuid`); a hard link is judged by its inode,
///   so a link to a user's file fails as that file would;
/// - a symbolic link: owned by root (its own mode bits mean nothing); its target must
///   be the name of another entry of the same directory (no "/", no "." or ".."), so
///   it never leads out of the checked directory; a dangling link is refused;
/// - anything else (a subdirectory, device, FIFO or socket) is refused: the base /bin
///   is flat, and nothing is recursed into.
///
/// At most `MAX_BASE_BIN_ENTRIES` entries; names are at most 255 bytes (the kernel's
/// limit) and must be UTF-8. Returns the directory's device and inode: the sandbox
/// binds only a directory with exactly these (checked again after it opens it, step
/// `base-bin`). Because the directory is root's and not writable by others, only
/// root can change its entries between this check and the bind.
pub fn check_base_bin(path: &str) -> Result<(u64, u64), Error> {
    let refuse = |entry: &str, problem| Error::BaseBin { entry: String::from(entry), problem };
    let io = |e: crate::fs::Error| match e {
        crate::fs::Error::Io(errno) => Error::Setup { step: Step::OpenInput, errno },
        _ => Error::BaseBin {
            entry: String::from("."),
            problem: "cannot be listed (an entry name that is not UTF-8, or too many entries)",
        },
    };
    let root = crate::fs::Fd(
        // SAFETY: a fixed terminated path; read-only directory flags.
        crate::fs::cvt(unsafe {
            ffi::openat(ffi::AT_FDCWD, c"/".as_ptr(), ffi::O_DIRECTORY | ffi::O_CLOEXEC | ffi::O_NOFOLLOW)
        })
        .map_err(io)?,
    );
    let mut dir = root;
    for component in path.split('/').filter(|c| !c.is_empty()) {
        dir = dir.dir(component).map_err(io)?;
    }
    let st = dir.stat().map_err(io)?;
    if st.st_uid != 0 {
        return Err(refuse(".", "the directory is not owned by root"));
    }
    if st.st_mode & 0o022 != 0 {
        return Err(refuse(".", "the directory is writable by group or others"));
    }
    let names = match dir.children(path) {
        Ok(names) => names,
        Err(crate::fs::Error::TooManyEntries(_)) => {
            return Err(refuse(
                ".",
                "holds more than 32,768 entries, the most spam reads from one directory",
            ))
        }
        Err(crate::fs::Error::Invalid(_)) => {
            return Err(refuse(".", "cannot be listed (an entry name is not UTF-8 or is invalid)"))
        }
        Err(e) => return Err(io(e)),
    };
    if names.len() > MAX_BASE_BIN_ENTRIES {
        return Err(refuse(".", "more than 4,096 entries"));
    }
    for name in &names {
        let e = crate::fs::lstat(&dir, name).map_err(io)?;
        if e.st_uid != 0 {
            return Err(refuse(name, "not owned by root"));
        }
        match e.st_mode & ffi::S_IFMT {
            ffi::S_IFREG => {
                if e.st_mode & 0o022 != 0 {
                    return Err(refuse(name, "writable by group or others"));
                }
            }
            ffi::S_IFLNK => {
                let target = dir.readlink(name).map_err(|_| refuse(name, "an unreadable symbolic link"))?;
                let local = !target.is_empty() && !target.contains('/') && target != "." && target != "..";
                if !local || names.binary_search(&target).is_err() {
                    return Err(refuse(
                        name,
                        "a symbolic link whose target is not another entry of the same directory",
                    ));
                }
            }
            ffi::S_IFDIR => return Err(refuse(name, "a subdirectory")),
            _ => return Err(refuse(name, "not a regular file or a symbolic link")),
        }
    }
    Ok((st.st_dev, st.st_ino))
}

/// The calling process must not ignore SIGCHLD (nor ask for SA_NOCLDWAIT): its child,
/// the sandbox's init, would then be reaped by the kernel and `run` could not learn
/// how the script ended.
fn check_sigchld() -> Result<(), Error> {
    let mut old = ffi::SigAction::default();
    // SAFETY: only reads the disposition into old.
    if unsafe { ffi::sigaction(ffi::SIGCHLD, core::ptr::null(), &mut old) } != 0 {
        return Err(Error::Unverifiable("cannot read the SIGCHLD disposition"));
    }
    if old.sa_handler == ffi::SIG_IGN || old.sa_flags & ffi::SA_NOCLDWAIT != 0 {
        return Err(Error::Unverifiable("the calling process ignores SIGCHLD"));
    }
    Ok(())
}

fn monotonic_ms() -> i64 {
    let mut t = ffi::Timespec { tv_sec: 0, tv_nsec: 0 };
    // SAFETY: t is writable; CLOCK_MONOTONIC (1) cannot fail on Linux.
    unsafe { ffi::clock_gettime(1, &mut t) };
    t.tv_sec.saturating_mul(1000).saturating_add(t.tv_nsec / 1_000_000)
}

fn close(fd: i32) {
    // SAFETY: closes a descriptor this module owns; a failure leaves nothing to do.
    unsafe { ffi::close(fd) };
}

/// Waits for `pid`, retrying on EINTR. Returns the raw status.
fn reap(pid: i32) -> Result<i32, i32> {
    let mut status = 0;
    loop {
        // SAFETY: waits only for our own child; status is writable.
        let r = unsafe { ffi::waitpid(pid, &mut status, 0) };
        if r == pid {
            return Ok(status);
        }
        let e = ffi::errno();
        if r < 0 && e == ffi::EINTR {
            continue;
        }
        return Err(e);
    }
}

/// Whether this user can create a user namespace at all: a throwaway child tries.
fn user_namespaces_errno() -> Option<i32> {
    // SAFETY: fork in a single-threaded process; the child only calls unshare/_exit.
    let pid = unsafe { ffi::fork() };
    if pid == 0 {
        // SAFETY: the child changes only its own namespaces, then exits.
        let r = unsafe { ffi::unshare(ffi::CLONE_NEWUSER) };
        let code = if r == 0 { 0 } else { ffi::errno().clamp(1, 255) };
        // SAFETY: ends only this child.
        unsafe { ffi::_exit(code) };
    }
    if pid < 0 {
        return None;
    }
    match reap(pid) {
        Ok(s) if s & 0x7f == 0 && (s >> 8) & 0xff != 0 => Some((s >> 8) & 0xff),
        _ => None,
    }
}

/// Runs one build script in the sandbox; see the module documentation.
pub fn run(spec: &Spec) -> Result<Outcome, Error> {
    check(spec).map_err(Error::Invalid)?;
    let id = identity()?;
    // A process that changed its IDs without exec is not dumpable: its /proc files
    // belong to root and it could not map its IDs into the user namespace.
    // SAFETY: prctl with integer arguments only.
    if unsafe { ffi::prctl(ffi::PR_GET_DUMPABLE, 0, 0, 0, 0) } != 1 {
        return Err(Error::Unverifiable("the calling process is not dumpable"));
    }
    if statfs_type("/proc") != Some(PROC_SUPER_MAGIC) {
        return Err(Error::Unverifiable("/proc is not a proc filesystem"));
    }
    check_sigchld()?;
    check_output(spec.output)?;
    for input in spec.inputs {
        check_host_path(input.host, id.uid, false)?;
    }
    check_host_path(spec.build.host, id.uid, true)?;
    let base = match spec.base_bin {
        Some(i) => Some((i, check_base_bin(spec.inputs[i].host)?)),
        None => None,
    };
    let prepared = sandbox_child::Prepared::new(spec, id, base)?;
    let mut report = [-1i32; 2];
    let mut life = [-1i32; 2];
    // SAFETY: each array has room for the two descriptors pipe2 returns.
    if unsafe { ffi::pipe2(report.as_mut_ptr(), ffi::O_CLOEXEC) } != 0 {
        return Err(Error::Setup { step: Step::Pipe, errno: ffi::errno() });
    }
    // SAFETY: as above.
    if unsafe { ffi::pipe2(life.as_mut_ptr(), ffi::O_CLOEXEC) } != 0 {
        let e = ffi::errno();
        close(report[0]);
        close(report[1]);
        return Err(Error::Setup { step: Step::Pipe, errno: e });
    }
    let started = monotonic_ms();
    let flags = (ffi::CLONE_NEWUSER | ffi::CLONE_NEWPID) as u64;
    // SAFETY: like fork: the child continues on a copy of this stack and only runs
    // sandbox_child::main, which never returns.
    let pid = unsafe { ffi::slop_clone(flags) };
    if pid == 0 {
        close(report[0]);
        close(life[1]);
        sandbox_child::main(&prepared, report[1], life[0]);
    }
    let clone_errno = ffi::errno();
    close(report[1]);
    close(life[0]);
    if pid < 0 {
        close(report[0]);
        close(life[1]);
        if [ffi::EPERM, ffi::EINVAL, ENOSPC, ffi::EUSERS].contains(&clone_errno) {
            if let Some(e) = user_namespaces_errno() {
                return Err(Error::UserNamespaces(e));
            }
        }
        return Err(Error::Setup { step: Step::Clone, errno: clone_errno });
    }
    let result = supervise(pid, report[0], started, spec.limits.seconds);
    close(report[0]);
    close(life[1]);
    result
}

const ENOSPC: i32 = 28;

/// The sandbox can no longer be watched: end it, reap it, report `Lost`.
fn abandon(pid: i32, errno: i32) -> Error {
    // SAFETY: pid is our unreaped child, the sandbox's PID 1; this ends the namespace.
    unsafe { ffi::kill(pid, SIGKILL) };
    let _ = reap(pid);
    Error::Lost(-errno)
}

/// Reads the sandbox's reports until it ends or the time limit passes, then reaps it.
fn supervise(pid: i32, fd: i32, started: i64, seconds: u32) -> Result<Outcome, Error> {
    let deadline = started.saturating_add(i64::from(seconds) * 1000);
    let mut buffer: Vec<u8> = Vec::new();
    let mut timed_out = false;
    loop {
        let left = deadline - monotonic_ms();
        if left <= 0 {
            timed_out = true;
            break;
        }
        let mut pfd = ffi::Pollfd { fd, events: POLLIN, revents: 0 };
        // SAFETY: one valid pollfd; the timeout fits an int (at most one week).
        let r = unsafe { ffi::poll(&mut pfd, 1, left.min(i64::from(i32::MAX)) as i32) };
        if r < 0 {
            let e = ffi::errno();
            if e == ffi::EINTR {
                continue;
            }
            return Err(abandon(pid, e));
        }
        if r == 0 {
            continue; // the loop re-checks the deadline
        }
        let mut chunk = [0u8; 64];
        // SAFETY: chunk is writable for its length.
        let n = unsafe { ffi::read(fd, chunk.as_mut_ptr().cast(), chunk.len()) };
        if n < 0 {
            let e = ffi::errno();
            if e == ffi::EINTR {
                continue;
            }
            return Err(abandon(pid, e));
        }
        if n == 0 {
            break; // every copy of the write end is closed: the sandbox has ended
        }
        if buffer.len() < 64 * MESSAGE {
            buffer.extend_from_slice(&chunk[..n as usize]);
        }
    }
    if timed_out {
        // SAFETY: pid is our unreaped child (the sandbox's PID 1); killing it makes
        // the kernel kill every other process of its PID namespace.
        unsafe { ffi::kill(pid, SIGKILL) };
    }
    let waited = reap(pid);
    conclude(&buffer, waited, timed_out)
}

/// The result of a run from the sandbox's reports, the wait for its init and whether
/// the time limit passed. Only the sandbox's init (and the script's process before
/// its exec) can write the report pipe, so the script's status is taken from there:
/// if somebody else reaped the init (`waitpid` gives ECHILD), the report still
/// decides. Without a report, a failed wait is `Lost(-errno)`, a finished one
/// `Lost(status)`. The first setup failure wins (sent only before the script starts),
/// then an output failure, then the time limit, then the script's status.
pub fn conclude(reports: &[u8], waited: Result<i32, i32>, timed_out: bool) -> Result<Outcome, Error> {
    let mut script = None;
    let mut output = None;
    let mut lost = None;
    for m in reports.as_chunks::<MESSAGE>().0 {
        let value = i32::from_le_bytes([m[2], m[3], m[4], m[5]]);
        match m[0] {
            REPORT_SETUP => {
                let Some(step) = Step::from_code(m[1]) else {
                    return Err(Error::Lost(waited.unwrap_or(-1)));
                };
                if user_namespace_refusal(step, value) {
                    return Err(Error::UserNamespaces(value));
                }
                return Err(Error::Setup { step, errno: value });
            }
            REPORT_STATUS if script.is_none() => script = Some(value),
            REPORT_OUTPUT if output.is_none() => output = Some(value),
            REPORT_LOST if lost.is_none() => lost = Some(value),
            _ => {}
        }
    }
    if let Some(e) = output {
        return Err(Error::Output(e));
    }
    if timed_out {
        return Ok(Outcome::TimedOut);
    }
    if let Some(e) = lost {
        return Err(Error::Lost(-e));
    }
    match (script, waited) {
        (Some(s), _) if s & 0x7f == 0 => Ok(Outcome::Exited((s >> 8) & 0xff)),
        (Some(s), _) => Ok(Outcome::Signaled(s & 0x7f)),
        (None, Ok(status)) => Err(Error::Lost(status)),
        (None, Err(e)) => Err(Error::Lost(-e)),
    }
}
