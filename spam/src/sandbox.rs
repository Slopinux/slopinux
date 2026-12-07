//! The isolated build sandbox (Stage 8 #11 part 1, D-112; docs/SPAM.md "Build
//! sandbox"). `run` executes one untrusted build script as the calling ordinary user
//! in new user, mount, PID, network, UTS and IPC namespaces, inside a fresh root that
//! holds only the declared binds plus a minimal /proc and /dev, with no capabilities,
//! no_new_privs and no network, and returns when every process of the sandbox is gone.
//!
//! Every setup step is checked; a failure aborts before the script runs and names the
//! step. There is no fallback to weaker isolation (owner decision 2).

use crate::sandbox_child;
pub use crate::sandbox_spec::{check, Bind, Limits, Spec};
use alloc::{ffi::CString, vec::Vec};
use sloplibc::ffi;

/// Why a run did not produce an outcome.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    /// The specification was refused (see `sandbox_spec::check`).
    Invalid(&'static str),
    /// A real, effective or saved user or group ID of the caller, or a supplementary
    /// group, is 0. Builds never run as root (owner decision 3).
    Root,
    /// The caller's environment does not let the sandbox verify its isolation.
    Unverifiable(&'static str),
    /// This user cannot create a user namespace (errno): the kernel refuses it, or a
    /// system-call filter does (a container's seccomp profile gives EPERM). The build
    /// cannot run (owner decision 2).
    UserNamespaces(i32),
    /// A setup step failed with errno; the script did not run.
    Setup { step: Step, errno: i32 },
    /// The sandbox ended without a report (raw wait status): it was killed from
    /// outside or failed in a way it could not report.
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
        /// A setup step, in the order they run (docs/SPAM.md lists what each does).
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
    Wait = 37 "wait",
}

impl core::fmt::Display for Error {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        match self {
            Self::Invalid(why) => write!(f, "invalid sandbox specification: {}", why),
            Self::Root => write!(f, "build scripts never run as root (uid or gid 0)"),
            Self::Unverifiable(why) => write!(f, "cannot verify the sandbox's isolation: {}", why),
            Self::UserNamespaces(e) => write!(
                f,
                "user namespaces are not available to this user here (errno {}): the \
                 kernel or a system-call filter refuses them; builds cannot run without them",
                e
            ),
            Self::Setup { step, errno } => {
                write!(f, "sandbox setup failed at step {} (errno {})", step.name(), errno)
            }
            Self::Lost(status) => write!(f, "the sandbox ended without a report (status {})", status),
        }
    }
}

/// Report messages from the sandbox to `run`: kind, step code, little-endian value.
pub(crate) const MESSAGE: usize = 6;
pub(crate) const REPORT_SETUP: u8 = 1;
pub(crate) const REPORT_STATUS: u8 = 2;

/// proc(5) and tmpfs filesystem types (statfs(2) f_type).
pub(crate) const PROC_SUPER_MAGIC: i64 = 0x9fa0;
pub(crate) const TMPFS_MAGIC: i64 = 0x0102_1994;

const SIGKILL: i32 = 9;
const POLLIN: i16 = 1;

/// The caller's identity; refused if any part of it is root.
#[derive(Debug, Clone, Copy)]
pub(crate) struct Identity {
    pub uid: u32,
    pub gid: u32,
}

fn identity() -> Result<Identity, Error> {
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
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: st is writable memory of the C stat structure's size.
    if unsafe { ffi::fstat(spec.output, st.as_mut_ptr()) } != 0 {
        return Err(Error::Setup { step: Step::Output, errno: ffi::errno() });
    }
    // SAFETY: isatty only inspects the descriptor.
    if unsafe { ffi::isatty(spec.output) } == 1 {
        return Err(Error::Invalid("the output must not be a terminal"));
    }
    let prepared = sandbox_child::Prepared::new(spec, id)?;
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
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            timed_out = true; // cannot watch it any more: end it
            break;
        }
        if r == 0 {
            continue; // the loop re-checks the deadline
        }
        let mut chunk = [0u8; 64];
        // SAFETY: chunk is writable for its length.
        let n = unsafe { ffi::read(fd, chunk.as_mut_ptr().cast(), chunk.len()) };
        if n < 0 {
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            timed_out = true;
            break;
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
    let status = reap(pid).map_err(|e| Error::Setup { step: Step::Wait, errno: e })?;
    // The first setup failure, else the script's status.
    let mut script = None;
    for m in buffer.chunks_exact(MESSAGE) {
        let value = i32::from_le_bytes([m[2], m[3], m[4], m[5]]);
        match m[0] {
            REPORT_SETUP => {
                let step = Step::from_code(m[1]).unwrap_or(Step::Wait);
                return Err(Error::Setup { step, errno: value });
            }
            REPORT_STATUS if script.is_none() => script = Some(value),
            _ => {}
        }
    }
    if timed_out {
        return Ok(Outcome::TimedOut);
    }
    match script {
        Some(s) if s & 0x7f == 0 => Ok(Outcome::Exited((s >> 8) & 0xff)),
        Some(s) => Ok(Outcome::Signaled(s & 0x7f)),
        None => Err(Error::Lost(status)),
    }
}
