//! QEMU-only PID 1 suite for SPAM's build sandbox (Stage 8 #11 part 1, D-112): real
//! build scripts run through `spam::sandbox::run` for the ordinary user 1000 (inside,
//! the fixed build ID 7000) with the real /bin/slopsh, slopbox and the sandbox-probe
//! helper, the image's /bin named as the base /bin, and every isolation
//! property is checked as its own named check, from inside and from outside.
#![no_std]
#![no_main]
extern crate alloc;
use alloc::{ffi::CString, format, string::String, vec, vec::Vec};
use sloplibc::{errln, ffi, outln};
use spam::sandbox::{self, Bind, Error, Limits, Outcome, Spec, Step};

sloplibc::entry!(selftest);

const USER: u32 = 1000;
const EACCES: i32 = 13;
const ENOENT: i32 = 2;
const EROFS: i32 = 30;
const EXDEV: i32 = 18;
const EFBIG: i32 = 27;
const ESRCH: i32 = 3;
const ENETUNREACH: i32 = 101;
const AT_SYMLINK_NOFOLLOW: i32 = 0x100;
const O_RDONLY: i32 = 0;
const O_TRUNC: i32 = 0o1000;

struct Checks {
    run: usize,
    failed: usize,
}
impl Checks {
    fn check(&mut self, ok: bool, label: &str) {
        self.run += 1;
        if !ok {
            self.failed += 1;
        }
        let _ = outln!("spam-sandbox-selftest: {}: {}", if ok { "PASS" } else { "FAIL" }, label);
    }
}

fn cs(s: &str) -> CString {
    CString::new(s).unwrap_or_default()
}

fn cvt(r: i32, what: &str) -> Result<i32, String> {
    if r < 0 {
        Err(format!("{}: errno {}", what, ffi::errno()))
    } else {
        Ok(r)
    }
}

fn lstat(path: &str) -> Option<ffi::Stat> {
    let p = cs(path);
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: p is terminated, st is writable for the C struct.
    if unsafe { ffi::fstatat(ffi::AT_FDCWD, p.as_ptr(), st.as_mut_ptr(), AT_SYMLINK_NOFOLLOW) } != 0 {
        return None;
    }
    // SAFETY: fstatat succeeded.
    Some(unsafe { st.assume_init() })
}

fn exists(path: &str) -> bool {
    lstat(path).is_some()
}

fn mkdir(path: &str, mode: u32, owner: u32) -> Result<(), String> {
    let p = cs(path);
    // SAFETY: p is terminated.
    if unsafe { ffi::mkdirat(ffi::AT_FDCWD, p.as_ptr(), mode) } != 0 && ffi::errno() != ffi::EEXIST {
        return Err(format!("mkdir {}: errno {}", path, ffi::errno()));
    }
    chown(path, owner, mode)
}

fn chown(path: &str, owner: u32, mode: u32) -> Result<(), String> {
    let p = cs(path);
    // SAFETY: p is terminated; O_PATH is not used so fchown/fchmod work.
    let fd = cvt(unsafe { ffi::openat(ffi::AT_FDCWD, p.as_ptr(), O_RDONLY | ffi::O_CLOEXEC | ffi::O_NOFOLLOW) }, path)?;
    // SAFETY: fd was opened above.
    let r = unsafe { ffi::fchown(fd, owner, owner) };
    // SAFETY: as above; chmod after chown so set-ID bits survive.
    let m = unsafe { ffi::fchmod(fd, mode) };
    // SAFETY: as above.
    unsafe { ffi::close(fd) };
    cvt(r, path)?;
    cvt(m, path).map(|_| ())
}

fn write_file(path: &str, bytes: &[u8], mode: u32, owner: u32) -> Result<(), String> {
    let p = cs(path);
    // SAFETY: p is terminated; mode given for O_CREAT.
    let fd = cvt(
        unsafe { ffi::openat(ffi::AT_FDCWD, p.as_ptr(), ffi::O_WRONLY | ffi::O_CREAT | O_TRUNC | ffi::O_CLOEXEC, 0o600) },
        path,
    )?;
    // SAFETY: bytes readable for its length.
    let n = unsafe { ffi::write(fd, bytes.as_ptr().cast(), bytes.len()) };
    // SAFETY: fd opened above.
    unsafe { ffi::close(fd) };
    if n != bytes.len() as isize {
        return Err(format!("write {}", path));
    }
    chown(path, owner, mode)
}

fn read_file(path: &str) -> Option<Vec<u8>> {
    let p = cs(path);
    // SAFETY: p is terminated.
    let fd = unsafe { ffi::openat(ffi::AT_FDCWD, p.as_ptr(), O_RDONLY | ffi::O_CLOEXEC | ffi::O_NOFOLLOW) };
    if fd < 0 {
        return None;
    }
    let mut out = Vec::new();
    let mut buf = [0u8; 4096];
    loop {
        // SAFETY: buf is writable for its length.
        let n = unsafe { ffi::read(fd, buf.as_mut_ptr().cast(), buf.len()) };
        if n <= 0 {
            break;
        }
        out.extend_from_slice(&buf[..n as usize]);
    }
    // SAFETY: fd opened above.
    unsafe { ffi::close(fd) };
    Some(out)
}

fn symlink(target: &str, path: &str) -> Result<(), String> {
    let (t, p) = (cs(target), cs(path));
    // SAFETY: both terminated.
    cvt(unsafe { ffi::symlinkat(t.as_ptr(), ffi::AT_FDCWD, p.as_ptr()) }, path).map(|_| ())
}

fn mount(source: &str, target: &str, fstype: &str, flags: u64) -> Result<(), String> {
    let (s, t, f) = (cs(source), cs(target), cs(fstype));
    // SAFETY: all strings terminated; no data argument.
    let r = unsafe { ffi::mount(s.as_ptr(), t.as_ptr(), f.as_ptr(), flags, core::ptr::null()) };
    cvt(r, target).map(|_| ())
}

/// Copies /bin (regular files and symlinks) into `dest`.
fn copy_bin(dest: &str) -> Result<(), String> {
    let p = cs("/bin");
    // SAFETY: p terminated.
    let fd = cvt(unsafe { ffi::openat(ffi::AT_FDCWD, p.as_ptr(), O_RDONLY | ffi::O_DIRECTORY | ffi::O_CLOEXEC) }, "/bin")?;
    // SAFETY: fd is an open directory; fdopendir takes ownership.
    let dir = unsafe { ffi::fdopendir(fd) };
    if dir.is_null() {
        return Err(String::from("fdopendir /bin"));
    }
    let mut names = Vec::new();
    loop {
        // SAFETY: dir is open.
        let e = unsafe { ffi::readdir(dir) };
        if e.is_null() {
            break;
        }
        // SAFETY: d_name is NUL-terminated within the record.
        let name = unsafe { core::ffi::CStr::from_ptr((*e).d_name.as_ptr()) };
        let name = String::from(name.to_str().unwrap_or("."));
        if name != "." && name != ".." {
            names.push(name);
        }
    }
    // SAFETY: dir was opened above.
    unsafe { ffi::closedir(dir) };
    for name in names {
        let from = format!("/bin/{}", name);
        let to = format!("{}/{}", dest, name);
        let st = lstat(&from).ok_or_else(|| format!("lstat {}", from))?;
        if st.st_mode & ffi::S_IFMT == ffi::S_IFLNK {
            let target = spam::fs::Fd(ffi::AT_FDCWD).readlink(&from).map_err(|e| format!("{:?}", e))?;
            symlink(&target, &to)?;
        } else {
            let bytes = read_file(&from).ok_or_else(|| format!("read {}", from))?;
            write_file(&to, &bytes, 0o755, 0)?;
        }
    }
    Ok(())
}

/// Moves the root from the initramfs onto a tmpfs, as a booted system's root is a
/// mount of its own (kernels before about 6.18 refuse pivot_root(2) from the
/// initramfs root; the sandbox then stops at pivot-root, with no weaker fallback).
fn switch_root() -> Result<(), String> {
    mkdir("/newroot", 0o755, 0)?;
    mount("tmpfs", "/newroot", "tmpfs", 0)?;
    for d in ["bin", "proc", "dev", "tmp", "home", "src", "deps"] {
        mkdir(&format!("/newroot/{}", d), 0o755, 0)?;
    }
    copy_bin("/newroot/bin")?;
    let dot = cs("/newroot");
    // SAFETY: path terminated.
    cvt(unsafe { ffi::chdir(dot.as_ptr()) }, "chdir /newroot")?;
    mount(".", "/", "", ffi::MS_MOVE)?;
    // SAFETY: "." is the moved tmpfs.
    cvt(unsafe { ffi::chroot(c".".as_ptr()) }, "chroot")?;
    // SAFETY: path terminated.
    cvt(unsafe { ffi::chdir(c"/".as_ptr()) }, "chdir /")?;
    Ok(())
}

fn mount_system() -> Result<(), String> {
    mount("proc", "/proc", "proc", ffi::MS_NOSUID | ffi::MS_NODEV | ffi::MS_NOEXEC)?;
    mount("devtmpfs", "/dev", "devtmpfs", ffi::MS_NOSUID | ffi::MS_NOEXEC)?;
    mount("tmpfs", "/tmp", "tmpfs", ffi::MS_NOSUID | ffi::MS_NODEV)?;
    Ok(())
}

fn umount(path: &str) {
    let p = cs(path);
    // SAFETY: p is terminated.
    unsafe { ffi::umount2(p.as_ptr(), ffi::MNT_DETACH) };
}

/// The specification shared by most checks.
struct Plan<'a> {
    program: &'a str,
    args: Vec<&'a str>,
    inputs: Vec<Bind<'a>>,
    build: Bind<'a>,
    env: Vec<&'a str>,
    limits: Limits,
    /// Open an extra inheritable descriptor (to a secret) before running.
    leak_fd: bool,
    /// What the caller passes as the output descriptor.
    output: Output,
    /// Leave the dropped-to-user child non-dumpable.
    keep_undumpable: bool,
    /// The caller's supplementary groups.
    groups: &'a [u32],
    /// A saved user ID different from the real and effective one.
    saved_uid: Option<u32>,
    /// The caller has /dev/console as its controlling terminal.
    ctty: bool,
    /// The caller ignores and blocks several signals.
    odd_signals: bool,
    /// The caller ignores SIGCHLD.
    ignore_sigchld: bool,
    /// Kill the caller with this signal this many milliseconds after it starts.
    kill_caller: Option<(i64, i32)>,
    /// The caller's own RLIMIT_FSIZE.
    caller_file_size: Option<u64>,
    /// Which input is the base system's /bin (the image's real /bin, input 0).
    base_bin: Option<usize>,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Output {
    /// The log file, truncated.
    Log,
    /// The log file opened for appending, keeping what it holds.
    Append,
    /// /dev/console (a terminal).
    Tty,
    /// A directory (the user's home).
    Dir,
    /// An O_PATH descriptor of the log file.
    PathFd,
    /// The log file opened read-only.
    ReadOnly,
    /// A pipe; a separate process copies it into the log.
    Pipe,
    /// A pipe whose reader starts this many milliseconds late; non-blocking or not on
    /// the caller's side.
    SlowPipe { delay_ms: i64, nonblock: bool },
    /// A pipe whose read end is already closed.
    DeadPipe,
    /// A pipe whose reader takes at most 4,096 bytes every 10 ms and copies them into
    /// the log without the 'y' and newline bytes of `sandbox-probe flood`: a slow
    /// consumer for an endless output.
    Throttled,
    /// A log file on a 64 KiB tmpfs.
    SmallFs,
    /// The log file opened with Linux's special access mode 3.
    Mode3,
}

/// Set by `run_as` when a caller about to be killed was seen running the probe.
static SEEN_BEFORE_KILL: core::sync::atomic::AtomicBool = core::sync::atomic::AtomicBool::new(false);

const ENV: [&str; 3] = ["PATH=/bin", "HOME=/build", "SPAM_TEST=1"];
const LIMITS: Limits = Limits {
    seconds: 60,
    cpu_seconds: None,
    file_size: None,
    processes: None,
    open_files: None,
    address_space: None,
};
const INPUTS: [Bind<'static>; 4] = [
    Bind { host: "/bin", inside: "/bin" },
    Bind { host: "/src", inside: "/src" },
    Bind { host: "/deps", inside: "/deps" },
    // Owned by the user, so only the read-only mount can refuse a write.
    Bind { host: "/home/guest/mine", inside: "/mine" },
];
const BUILD: Bind<'static> = Bind { host: "/home/guest/build", inside: "/build" };
const LOG: &str = "/home/guest/output.log";

fn plan<'a>(program: &'a str, args: &[&'a str]) -> Plan<'a> {
    Plan {
        program,
        args: args.to_vec(),
        inputs: INPUTS.to_vec(),
        build: BUILD,
        env: ENV.to_vec(),
        limits: LIMITS,
        leak_fd: false,
        output: Output::Log,
        keep_undumpable: false,
        groups: &[],
        saved_uid: None,
        ctty: false,
        odd_signals: false,
        ignore_sigchld: false,
        kill_caller: None,
        caller_file_size: None,
        base_bin: Some(0),
    }
}

fn sh(script: &str) -> Plan<'_> {
    plan("/bin/slopsh", &[]).with_args(vec!["-c", script])
}

fn probe<'a>(args: &[&'a str]) -> Plan<'a> {
    plan("/bin/sandbox-probe", args)
}

impl<'a> Plan<'a> {
    fn with_args(mut self, args: Vec<&'a str>) -> Self {
        self.args = args;
        self
    }
}

/// Runs the plan as `uid` (None: as root, PID 1 itself) and returns the result as
/// its Debug text, which the checks compare.
fn sig(signal: i32, handler: usize) {
    let action = ffi::SigAction { sa_handler: handler, ..Default::default() };
    // SAFETY: SIG_DFL or SIG_IGN with no flags.
    unsafe { ffi::sigaction(signal, &action, core::ptr::null_mut()) };
}

fn run_as(uid: Option<u32>, p: &Plan) -> String {
    let mut pipe = [-1i32; 2];
    // SAFETY: the array has room for two descriptors.
    if unsafe { ffi::pipe2(pipe.as_mut_ptr(), ffi::O_CLOEXEC) } != 0 {
        return String::from("pipe failed");
    }
    // SAFETY: fork in a single-threaded process.
    let pid = unsafe { ffi::fork() };
    if pid == 0 {
        // SAFETY: closes the child's copy of the read end.
        unsafe { ffi::close(pipe[0]) };
        if p.ctty {
            // SAFETY: a new session, then the console as its controlling terminal.
            unsafe {
                ffi::setsid();
                let tty = ffi::openat(ffi::AT_FDCWD, c"/dev/console".as_ptr(), ffi::O_RDWR);
                ffi::ioctl(tty, ffi::TIOCSCTTY, core::ptr::null_mut());
            }
        }
        // The console is root's: open it before dropping to the user.
        let console = if p.output == Output::Tty {
            // SAFETY: fixed terminated path.
            unsafe { ffi::openat(ffi::AT_FDCWD, c"/dev/console".as_ptr(), ffi::O_WRONLY | ffi::O_CLOEXEC) }
        } else {
            -1
        };
        if let Some(uid) = uid {
            // SAFETY: a disposable QEMU child drops to the test user.
            let mut dropped = unsafe { ffi::setgroups(p.groups.len(), p.groups.as_ptr()) } == 0
                // SAFETY: as above.
                && unsafe { ffi::setgid(uid) } == 0;
            let set = match p.saved_uid {
                // SAFETY: as above.
                Some(saved) => unsafe { ffi::setresuid(uid, uid, saved) },
                // SAFETY: as above.
                None => unsafe { ffi::setuid(uid) },
            };
            dropped = dropped && set == 0;
            if !dropped {
                // SAFETY: ends this child.
                unsafe { ffi::_exit(125) };
            }
            // A user's spam process is started with execve and is dumpable; this child
            // changed its IDs in place, which made it non-dumpable. The sandbox refuses
            // a non-dumpable caller (checked once below), so restore the normal state.
            if !p.keep_undumpable {
                // SAFETY: prctl with integer arguments only.
                unsafe { ffi::prctl(ffi::PR_SET_DUMPABLE, 1, 0, 0, 0) };
            }
        }
        if p.odd_signals {
            for signal in [1, 2, 10, 13, 15] {
                sig(signal, ffi::SIG_IGN);
            }
            let block = ffi::SigSet { bits: (1 << (12 - 1)) | (1 << (15 - 1)) | (1 << (28 - 1)) };
            // SAFETY: blocks SIGUSR2, SIGTERM and SIGWINCH in this child.
            unsafe { ffi::sigprocmask(0, &block, core::ptr::null_mut()) };
        }
        if p.ignore_sigchld {
            sig(ffi::SIGCHLD, ffi::SIG_IGN);
        }
        if let Some(size) = p.caller_file_size {
            let l = ffi::Rlimit { rlim_cur: size, rlim_max: size };
            // SAFETY: lowers this child's own limit.
            unsafe { ffi::setrlimit(ffi::RLIMIT_FSIZE, &l) };
        }
        let text = format!("{:?}", run_here(p, console));
        // SAFETY: the text is readable for its length.
        unsafe { ffi::write(pipe[1], text.as_ptr().cast(), text.len()) };
        // SAFETY: ends this child.
        unsafe { ffi::_exit(0) };
    }
    // SAFETY: closes the parent's copy of the write end.
    unsafe { ffi::close(pipe[1]) };
    if let Some((ms, signal)) = p.kill_caller {
        let t = ffi::Timespec { tv_sec: ms / 1000, tv_nsec: (ms % 1000) * 1_000_000 };
        // SAFETY: t is a valid timespec.
        unsafe { ffi::nanosleep(&t, core::ptr::null_mut()) };
        // Positive control: the sandbox's script is seen running before the kill.
        SEEN_BEFORE_KILL.store(probe_running(p.args.first().copied().unwrap_or("")), core::sync::atomic::Ordering::Relaxed);
        // SAFETY: the signal goes to our own child only.
        unsafe { ffi::kill(pid, signal) };
    }
    let mut text = Vec::new();
    let mut buf = [0u8; 256];
    loop {
        // SAFETY: buf is writable.
        let n = unsafe { ffi::read(pipe[0], buf.as_mut_ptr().cast(), buf.len()) };
        if n <= 0 {
            break;
        }
        text.extend_from_slice(&buf[..n as usize]);
    }
    // SAFETY: read end opened above.
    unsafe { ffi::close(pipe[0]) };
    let mut status = 0;
    // SAFETY: waits for our own child.
    unsafe { ffi::waitpid(pid, &mut status, 0) };
    String::from_utf8(text).unwrap_or_default()
}

fn open_path(path: &core::ffi::CStr, flags: i32) -> i32 {
    // SAFETY: path terminated; mode for O_CREAT.
    unsafe { ffi::openat(ffi::AT_FDCWD, path.as_ptr(), flags | ffi::O_CLOEXEC, 0o600) }
}

fn run_here(p: &Plan, console: i32) -> Result<Outcome, Error> {
    const O_APPEND: i32 = 0o2000;
    let mut drainer = -1;
    let output = match p.output {
        Output::Log => open_path(c"/home/guest/output.log", ffi::O_WRONLY | ffi::O_CREAT | O_TRUNC),
        Output::Append => open_path(c"/home/guest/output.log", ffi::O_WRONLY | O_APPEND),
        Output::Tty => console,
        Output::Dir => open_path(c"/home/guest", O_RDONLY | ffi::O_DIRECTORY),
        Output::PathFd => open_path(c"/home/guest/output.log", ffi::O_PATH),
        Output::ReadOnly => open_path(c"/home/guest/output.log", O_RDONLY),
        Output::DeadPipe => {
            let mut fds = [-1i32; 2];
            // SAFETY: room for two descriptors; the read end is closed at once.
            unsafe {
                ffi::pipe2(fds.as_mut_ptr(), ffi::O_CLOEXEC);
                ffi::close(fds[0]);
            }
            fds[1]
        }
        Output::SmallFs => open_path(c"/home/guest/small/output.log", ffi::O_WRONLY | ffi::O_CREAT | O_TRUNC),
        Output::Mode3 => open_path(c"/home/guest/output.log", 3),
        Output::Pipe | Output::SlowPipe { .. } | Output::Throttled => {
            let throttled = p.output == Output::Throttled;
            let (delay_ms, nonblock) = match p.output {
                Output::SlowPipe { delay_ms, nonblock } => (delay_ms, nonblock),
                _ => (0, false),
            };
            let mut fds = [-1i32; 2];
            // SAFETY: room for two descriptors.
            unsafe { ffi::pipe2(fds.as_mut_ptr(), ffi::O_CLOEXEC) };
            // SAFETY: fork in a single-threaded process.
            drainer = unsafe { ffi::fork() };
            if drainer == 0 {
                // SAFETY: the drainer copies the pipe into the log, then ends.
                unsafe {
                    ffi::close(fds[1]);
                    let t = ffi::Timespec { tv_sec: delay_ms / 1000, tv_nsec: (delay_ms % 1000) * 1_000_000 };
                    ffi::nanosleep(&t, core::ptr::null_mut());
                    let log = open_path(c"/home/guest/output.log", ffi::O_WRONLY | ffi::O_CREAT | O_TRUNC);
                    let mut buf = [0u8; 4096];
                    let mut kept = [0u8; 4096];
                    let pause = ffi::Timespec { tv_sec: 0, tv_nsec: 10_000_000 };
                    loop {
                        let want = if throttled { 4096 } else { 512 };
                        let n = ffi::read(fds[0], buf.as_mut_ptr().cast(), want);
                        if n <= 0 {
                            break;
                        }
                        if throttled {
                            let mut k = 0;
                            for &b in buf.iter().take(n as usize).filter(|&&b| b != b'y' && b != b'\n') {
                                kept[k] = b;
                                k += 1;
                            }
                            ffi::write(log, kept.as_ptr().cast(), k);
                            ffi::nanosleep(&pause, core::ptr::null_mut());
                        } else {
                            ffi::write(log, buf.as_ptr().cast(), n as usize);
                        }
                    }
                    ffi::_exit(0);
                }
            }
            // SAFETY: the read end belongs to the drainer now.
            unsafe { ffi::close(fds[0]) };
            if nonblock {
                // SAFETY: the caller's own write end (one open file description).
                unsafe { ffi::fcntl(fds[1], ffi::F_SETFL, ffi::O_NONBLOCK) };
            }
            fds[1]
        }
    };
    if p.leak_fd {
        let secret = cs("/home/guest/secret");
        // SAFETY: deliberately inheritable (no O_CLOEXEC): the sandbox must close it.
        unsafe { ffi::openat(ffi::AT_FDCWD, secret.as_ptr(), O_RDONLY) };
    }
    let spec = Spec {
        program: p.program,
        args: &p.args,
        env: &p.env,
        inputs: &p.inputs,
        build: p.build,
        output,
        limits: p.limits,
        base_bin: p.base_bin,
    };
    let result = sandbox::run(&spec);
    if drainer > 0 {
        let mut status = 0;
        // SAFETY: closes our write end, then waits for the drainer.
        unsafe {
            ffi::close(output);
            ffi::waitpid(drainer, &mut status, 0);
        }
    }
    result
}

fn unsafe_error(why: &'static str) -> String {
    format!("{:?}", Err::<Outcome, Error>(Error::Unsafe(why)))
}

fn exited(code: i32) -> String {
    format!("{:?}", Ok::<Outcome, Error>(Outcome::Exited(code)))
}

fn setup_error(step: Step, errno: i32) -> String {
    format!("{:?}", Err::<Outcome, Error>(Error::Setup { step, errno }))
}

/// Runs as the user and checks the result text; prints the log on a mismatch.
fn expect(c: &mut Checks, p: &Plan, want: &str, label: &str) {
    let got = run_as(Some(USER), p);
    let ok = got == want;
    c.check(ok, label);
    if !ok {
        let _ = errln!("spam-sandbox-selftest: got {}, want {}", got, want);
        if let Some(log) = read_file(LOG) {
            let _ = errln!("spam-sandbox-selftest: output: {}", String::from_utf8_lossy(&log));
        }
    }
}

/// A probe that must fail with one of `errnos`.
fn refused(c: &mut Checks, args: &[&str], errnos: &[i32], label: &str) {
    let got = run_as(Some(USER), &probe(args));
    let ok = errnos.iter().any(|e| got == exited(*e));
    c.check(ok, label);
    if !ok {
        let _ = errln!("spam-sandbox-selftest: got {}, want one of errnos {:?}", got, errnos);
    }
}

/// Processes of uid 1000 other than `except`, from the outside (/proc of PID 1).
fn user_processes(except: i32) -> usize {
    let mut count = 0;
    let p = cs("/proc");
    // SAFETY: p terminated.
    let fd = unsafe { ffi::openat(ffi::AT_FDCWD, p.as_ptr(), O_RDONLY | ffi::O_DIRECTORY | ffi::O_CLOEXEC) };
    if fd < 0 {
        return usize::MAX;
    }
    // SAFETY: fd is an open directory.
    let dir = unsafe { ffi::fdopendir(fd) };
    loop {
        // SAFETY: dir is open.
        let e = unsafe { ffi::readdir(dir) };
        if e.is_null() {
            break;
        }
        // SAFETY: d_name is NUL-terminated.
        let name = unsafe { core::ffi::CStr::from_ptr((*e).d_name.as_ptr()) };
        let name = name.to_str().unwrap_or("");
        let Ok(pid) = name.parse::<i32>() else { continue };
        if pid == except {
            continue;
        }
        if let Some(st) = lstat(&format!("/proc/{}", name)) {
            let status = read_file(&format!("/proc/{}/stat", name)).unwrap_or_default();
            let zombie = String::from_utf8_lossy(&status).contains(") Z ");
            if st.st_uid == USER && !zombie {
                count += 1;
            }
        }
    }
    // SAFETY: dir opened above.
    unsafe { ffi::closedir(dir) };
    count
}

fn now_ms() -> i64 {
    let mut t = ffi::Timespec { tv_sec: 0, tv_nsec: 0 };
    // SAFETY: t writable.
    unsafe { ffi::clock_gettime(1, &mut t) };
    t.tv_sec * 1000 + t.tv_nsec / 1_000_000
}

/// A process of the user outside any sandbox; nothing inside may signal it.
fn start_victim() -> i32 {
    // SAFETY: fork in a single-threaded process.
    let pid = unsafe { ffi::fork() };
    if pid == 0 {
        // SAFETY: the child drops to the user and sleeps for ever.
        unsafe {
            ffi::setgroups(0, core::ptr::null());
            ffi::setgid(USER);
            ffi::setuid(USER);
        }
        let t = ffi::Timespec { tv_sec: 100_000, tv_nsec: 0 };
        loop {
            // SAFETY: t is a valid timespec.
            unsafe { ffi::nanosleep(&t, core::ptr::null_mut()) };
        }
    }
    pid
}

fn alive(pid: i32) -> bool {
    let stat = read_file(&format!("/proc/{}/stat", pid)).unwrap_or_default();
    !stat.is_empty() && !String::from_utf8_lossy(&stat).contains(") Z ")
}

/// Runs a program as root outside any sandbox and returns its exit status.
fn spawn_root(program: &str, arg: &str) -> i32 {
    let (p, a) = (cs(program), cs(arg));
    let argv = [p.as_ptr(), a.as_ptr(), core::ptr::null()];
    let env: [*const core::ffi::c_char; 1] = [core::ptr::null()];
    // SAFETY: fork in a single-threaded process.
    let pid = unsafe { ffi::fork() };
    if pid == 0 {
        // SAFETY: argv and env are NULL-terminated arrays of terminated strings.
        unsafe { ffi::execve(p.as_ptr(), argv.as_ptr(), env.as_ptr()) };
        // SAFETY: ends this child.
        unsafe { ffi::_exit(127) };
    }
    let mut status = 0;
    // SAFETY: waits for our own child.
    unsafe { ffi::waitpid(pid, &mut status, 0) };
    status
}

fn prepare() -> Result<(), String> {
    mkdir("/home", 0o755, 0)?;
    mkdir("/home/guest", 0o700, USER)?;
    mkdir("/home/guest/build", 0o700, USER)?;
    write_file("/home/guest/secret", b"top secret\n", 0o644, USER)?;
    write_file("/src/input.txt", b"input data\n", 0o644, 0)?;
    mkdir("/home/guest/mine", 0o755, USER)?;
    write_file("/home/guest/mine/mine.txt", b"mine\n", 0o644, USER)?;
    mkdir("/deps/sub", 0o755, 0)?;
    let probe = read_file("/bin/sandbox-probe").ok_or("read probe")?;
    write_file("/deps/setuid-probe", &probe, 0o4755, 0)?;
    write_file("/deps/setgid-probe", &probe, 0o2755, 0)?;
    write_file("/deps/others.txt", b"another user's\n", 0o644, 1001)?;
    // A host-side link planted in the build directory pointing outside it.
    symlink("/home/guest/escaped", "/home/guest/build/planted")?;
    symlink("/src", "/srclink")?;
    mkdir("/home/guest/foreign", 0o755, 0)?;
    // Ancestors for the host-path ownership rule (finding 5 of the PR #121 review).
    mkdir("/opt", 0o755, 0)?;
    mkdir("/opt/other", 0o755, 1001)?;
    mkdir("/opt/other/in", 0o755, USER)?;
    mkdir("/opt/gw", 0o775, 0)?;
    mkdir("/opt/gw/in", 0o755, USER)?;
    mkdir("/tmp/okin", 0o755, USER)?;
    write_file("/tmp/okin/f", b"ok\n", 0o644, USER)?;
    mkdir("/home/guest/b755", 0o755, USER)?;
    mkdir("/home/guest/alias", 0o700, USER)?;
    mkdir("/home/guest/robuild", 0o700, USER)?;
    mkdir("/srv", 0o755, 0)?;
    mkdir("/srv/galias", 0o755, 0)?;
    mkdir("/srv/pub", 0o755, 0)?;
    mkdir("/srv/pub/build", 0o700, USER)?;
    mkdir("/home/guest/small", 0o700, USER)?;
    mkdir("/home/guest/build/sub", 0o700, USER)?;
    mkdir("/home/guest/alias2", 0o700, USER)?;
    mkdir("/home/guest/mine/bsub", 0o700, USER)?;
    mkdir("/home/guest/balias", 0o700, USER)?;
    // A character device (like /dev/null) inside an input: unusable there (nodev).
    let dev = cs("/deps/nulldev");
    // SAFETY: root in QEMU creates a device node in the test tree.
    cvt(unsafe { ffi::mknod(dev.as_ptr(), 0o020666, (1 << 8) | 3) }, "mknod /deps/nulldev")?;
    chown("/deps/nulldev", 0, 0o666)?;
    Ok(())
}

fn clean_build() -> Result<(), String> {
    for name in ["out.txt", "copy.txt", "l2", "hl", "big", "n", "x", "suid", "byid.txt"] {
        let p = cs(&format!("/home/guest/build/{}", name));
        // SAFETY: p terminated.
        unsafe { ffi::unlinkat(ffi::AT_FDCWD, p.as_ptr(), 0) };
    }
    Ok(())
}

/// Before the system has /tmp: the stage directory is missing, so setup must stop at
/// that step (no other location is tried) and the script must not run.
fn before_switch(c: &mut Checks) -> Result<(), String> {
    for d in ["/proc", "/home", "/src", "/deps"] {
        mkdir(d, 0o755, 0)?;
    }
    mount("proc", "/proc", "proc", ffi::MS_NOSUID | ffi::MS_NODEV | ffi::MS_NOEXEC)?;
    mount("devtmpfs", "/dev", "devtmpfs", ffi::MS_NOSUID | ffi::MS_NOEXEC)?;
    mkdir("/home/guest", 0o700, USER)?;
    mkdir("/home/guest/build", 0o700, USER)?;
    mkdir("/home/guest/mine", 0o755, USER)?;
    let p = sh("echo ran > /build/marker");
    let got = run_as(Some(USER), &p);
    c.check(
        got == setup_error(Step::StageRoot, ENOENT),
        "injected failure: without /tmp setup stops at stage-root (no other place is tried)",
    );
    if got != setup_error(Step::StageRoot, ENOENT) {
        let _ = errln!("spam-sandbox-selftest: got {}", got);
    }
    c.check(!exists("/home/guest/build/marker"), "the script did not run after the failed step");
    for m in ["/dev", "/proc"] {
        umount(m);
    }
    Ok(())
}


fn spawn_root2(program: &str, a1: &str, a2: &str) -> i32 {
    let (p, x, y) = (cs(program), cs(a1), cs(a2));
    let argv = [p.as_ptr(), x.as_ptr(), y.as_ptr(), core::ptr::null()];
    let env: [*const core::ffi::c_char; 1] = [core::ptr::null()];
    // SAFETY: fork in a single-threaded process.
    let pid = unsafe { ffi::fork() };
    if pid == 0 {
        // SAFETY: argv and env are NULL-terminated arrays of terminated strings.
        unsafe { ffi::execve(p.as_ptr(), argv.as_ptr(), env.as_ptr()) };
        // SAFETY: ends this child.
        unsafe { ffi::_exit(127) };
    }
    let mut status = 0;
    // SAFETY: waits for our own child.
    unsafe { ffi::waitpid(pid, &mut status, 0) };
    status
}

/// lstat as another user (1001): 0 when the path is visible to them, else errno.
fn errno_as_other(path: &str) -> i32 {
    // SAFETY: fork in a single-threaded process.
    let pid = unsafe { ffi::fork() };
    if pid == 0 {
        // SAFETY: a disposable child becomes uid/gid 1001.
        let code = unsafe {
            if ffi::setgroups(0, core::ptr::null()) != 0 || ffi::setgid(1001) != 0 || ffi::setuid(1001) != 0 {
                99
            } else if lstat(path).is_some() {
                0
            } else {
                ffi::errno()
            }
        };
        // SAFETY: ends this child.
        unsafe { ffi::_exit(code) };
    }
    let mut status = 0;
    // SAFETY: waits for our own child.
    unsafe { ffi::waitpid(pid, &mut status, 0) };
    (status >> 8) & 0xff
}

fn mount_data(source: &str, target: &str, fstype: &str, flags: u64, data: &str) -> Result<(), String> {
    let (s, t, f, d) = (cs(source), cs(target), cs(fstype), cs(data));
    // SAFETY: all strings terminated.
    let r = unsafe { ffi::mount(s.as_ptr(), t.as_ptr(), f.as_ptr(), flags, d.as_ptr().cast()) };
    cvt(r, target).map(|_| ())
}

fn ns_link(kind: &str) -> String {
    let path = format!("/proc/self/ns/{}", kind);
    spam::fs::Fd(ffi::AT_FDCWD).readlink(&path).unwrap_or_default()
}

fn log_text() -> String {
    String::from_utf8_lossy(&read_file(LOG).unwrap_or_default()).into_owned()
}

/// Whether a process runs `/bin/sandbox-probe ARG` (seen from outside the sandbox).
fn probe_running(arg: &str) -> bool {
    let mut wanted = Vec::from(&b"/bin/sandbox-probe\0"[..]);
    wanted.extend_from_slice(arg.as_bytes());
    for pid in 2..32768 {
        if let Some(cmd) = read_file(&format!("/proc/{}/cmdline", pid)) {
            if cmd.starts_with(&wanted) {
                return true;
            }
        }
    }
    false
}

/// Waits up to five seconds for every sandbox process to be gone.
fn settles(victim: i32) -> bool {
    for _ in 0..50 {
        if user_processes(victim) == 0 {
            return true;
        }
        let t = ffi::Timespec { tv_sec: 0, tv_nsec: 100_000_000 };
        // SAFETY: t is a valid timespec.
        unsafe { ffi::nanosleep(&t, core::ptr::null_mut()) };
    }
    false
}

fn remove(path: &str, directory: bool) {
    let p = cs(path);
    // SAFETY: p is terminated; AT_REMOVEDIR (0x200) for a directory.
    unsafe { ffi::unlinkat(ffi::AT_FDCWD, p.as_ptr(), if directory { 0x200 } else { 0 }) };
}

fn now_us() -> i64 {
    let mut t = ffi::Timespec { tv_sec: 0, tv_nsec: 0 };
    // SAFETY: t writable.
    unsafe { ffi::clock_gettime(1, &mut t) };
    t.tv_sec * 1_000_000 + t.tv_nsec / 1000
}

fn base_bin_error(entry: &str, problem: &'static str) -> String {
    format!("{:?}", Err::<Outcome, Error>(Error::BaseBin { entry: String::from(entry), problem }))
}

/// The owner's answer B (D-112): the base system's /bin (the image's real /bin, input 0
/// of every plan) is refused unless it and every entry are root's and not writable by
/// group or others. Each case changes /bin between runs as root and restores it.
fn base_bin_checks(c: &mut Checks) -> Result<(), String> {
    let marker = "echo ran > /build/x";
    let ran = || exists("/home/guest/build/x");
    clean_build()?;
    expect(c, &sh(marker), &exited(0), "a clean /bin (root's files and local links) passes the base /bin rule");
    clean_build()?;
    let owner = "not owned by root";
    let writable = "writable by group or others";
    let link_rule = "a symbolic link whose target is not another entry of the same directory";
    write_file("/bin/userfile", b"#\n", 0o755, USER)?;
    expect(c, &sh(marker), &base_bin_error("userfile", owner), "an entry the user owns is refused");
    remove("/bin/userfile", false);
    write_file("/bin/gw", b"#\n", 0o775, 0)?;
    expect(c, &sh(marker), &base_bin_error("gw", writable), "a group-writable entry is refused");
    remove("/bin/gw", false);
    write_file("/bin/ow", b"#\n", 0o757, 0)?;
    expect(c, &sh(marker), &base_bin_error("ow", writable), "an other-writable entry is refused");
    remove("/bin/ow", false);
    c.check(spawn_root2("/bin/ln", "/home/guest/mine/mine.txt", "/bin/hardlink") == 0, "root makes a hard link in /bin to a user's file");
    expect(c, &sh(marker), &base_bin_error("hardlink", owner), "a hard link to a file the user owns is refused");
    remove("/bin/hardlink", false);
    symlink("/bin/slopbox", "/bin/abs")?;
    expect(c, &sh(marker), &base_bin_error("abs", link_rule), "a symbolic link with an absolute target is refused");
    remove("/bin/abs", false);
    symlink("../src/input.txt", "/bin/up")?;
    expect(c, &sh(marker), &base_bin_error("up", link_rule), "a symbolic link leading out of /bin is refused");
    remove("/bin/up", false);
    symlink("missing", "/bin/dangling")?;
    expect(c, &sh(marker), &base_bin_error("dangling", link_rule), "a dangling symbolic link is refused");
    remove("/bin/dangling", false);
    mkdir("/bin/sub", 0o755, 0)?;
    expect(c, &sh(marker), &base_bin_error("sub", "a subdirectory"), "a subdirectory is refused");
    remove("/bin/sub", true);
    let fifo = cs("/bin/fifo");
    // SAFETY: fifo is terminated.
    unsafe { ffi::mknod(fifo.as_ptr(), ffi::S_IFIFO | 0o644, 0) };
    expect(c, &sh(marker), &base_bin_error("fifo", "not a regular file or a symbolic link"), "a FIFO is refused");
    remove("/bin/fifo", false);
    // A group-writable /bin is already refused by the host-path rule; a root-owned
    // sticky one and one the caller owns pass that rule and are refused here.
    chown("/bin", 0, 0o775)?;
    expect(c, &sh(marker), &unsafe_error("a host path component is writable by group or others"),
        "a group-writable /bin is refused (host-path rule)");
    chown("/bin", 0, 0o1777)?;
    expect(c, &sh(marker), &base_bin_error(".", "the directory is writable by group or others"),
        "a root-owned sticky /bin writable by everyone is refused");
    chown("/bin", USER, 0o755)?;
    expect(c, &sh(marker), &base_bin_error(".", "the directory is not owned by root"),
        "a /bin the user owns is refused");
    chown("/bin", 0, 0o755)?;
    write_file("/bin/zz", b"#\n", 0o755, USER)?;
    write_file("/bin/aa", b"#\n", 0o777, 0)?;
    expect(c, &sh(marker), &base_bin_error("aa", writable), "the first offending entry in byte order is named");
    remove("/bin/zz", false);
    remove("/bin/aa", false);
    // What is checked is what gets mounted: replace an entry between two runs.
    remove("/bin/cat", false);
    write_file("/bin/cat", b"#\n", 0o755, USER)?;
    expect(c, &sh(marker), &base_bin_error("cat", owner), "a command replaced by a file the user owns is refused at the next run");
    remove("/bin/cat", false);
    symlink("slopbox", "/bin/cat")?;
    expect(c, &sh("cat /src/input.txt > /build/copy.txt"), &exited(0), "... and accepted again once restored");
    c.check(!ran(), "no refused run started the script");
    clean_build()?;
    // Cost per run: the check alone, on this /bin and on one shaped like the real
    // image's (11 programs and 32 links to them; stage6 root image).
    mkdir("/opt/realbin", 0o755, 0)?;
    for i in 0..11 {
        write_file(&format!("/opt/realbin/p{}", i), b"#\n", 0o755, 0)?;
    }
    for i in 0..32 {
        symlink(&format!("p{}", i % 11), &format!("/opt/realbin/l{}", i))?;
    }
    for (dir, label) in [("/bin", "this image's /bin"), ("/opt/realbin", "a /bin shaped like the real image's (43 entries)")] {
        let rounds = 200;
        let start = now_us();
        let mut ok = true;
        for _ in 0..rounds {
            ok &= sandbox::check_base_bin(dir).is_ok();
        }
        let per = (now_us() - start) / rounds;
        c.check(ok, &format!("{} passes the base /bin rule", label));
        let _ = outln!("spam-sandbox-selftest: base /bin check of {}: {} us per run (TCG)", label, per);
    }
    Ok(())
}

/// The owner's answer A (D-112): the script runs as the fixed build ID, not as the caller.
fn build_id_checks(c: &mut Checks) -> Result<(), String> {
    let id = format!("{}", sandbox::BUILD_UID);
    let gid = format!("{}", sandbox::BUILD_GID);
    expect(c, &probe(&["idis", &id, &gid]), &exited(0),
        "real, effective and saved uid and gid are the fixed build ID 7000");
    expect(c, &probe(&["status", "/proc/self/status", &id]), &exited(0), "/proc/self/status shows only the build ID");
    expect(c, &probe(&["status", "/proc/1/status", &id]), &exited(0), "/proc/1/status (the init) shows only the build ID");
    refused(c, &["setuid-to", "1000"], &[ffi::EINVAL], "setuid to the caller's real uid fails (it does not exist inside)");
    refused(c, &["setgid-to", "1000"], &[ffi::EINVAL], "setgid to the caller's real gid fails (it does not exist inside)");
    clean_build()?;
    let create = format!("echo made > /build/byid.txt && /bin/sandbox-probe owner /build/byid.txt {} {}", id, gid);
    expect(c, &sh(&create), &exited(0), "a file the script creates is owned by the build ID inside");
    c.check(lstat("/home/guest/build/byid.txt").is_some_and(|s| s.st_uid == USER && s.st_gid == USER),
        "... and by the caller (uid and gid 1000) on the host");
    expect(c, &probe(&["owner", "/mine/mine.txt", &id, &gid]), &exited(0),
        "the caller's own input file shows as owned by the build ID");
    expect(c, &probe(&["owner", "/src/input.txt", "65534", "65534"]), &exited(0),
        "root's input file shows as the overflow ID 65534");
    expect(c, &probe(&["owner", "/deps/others.txt", "65534", "65534"]), &exited(0),
        "another user's file shows as the overflow ID 65534");
    // Residual by design: the ID map names the caller's real IDs.
    expect(c, &sh("cat /proc/self/uid_map /proc/self/gid_map"), &exited(0), "the ID maps can be read");
    let maps: Vec<String> = log_text().split_whitespace().map(String::from).collect();
    c.check(maps == ["7000", "1000", "1", "7000", "1000", "1"],
        "residual (pinned): /proc/self/uid_map and gid_map show 7000 mapped to the caller's 1000");
    clean_build()
}

/// The second review of PR #121 (head 76865f2), each finding as a check.
fn second_review_checks(c: &mut Checks, victim: i32) -> Result<(), String> {
    let output_error = |e: i32| format!("{:?}", Err::<Outcome, Error>(Error::Output(e)));
    let big = "/bin/sandbox-probe stdout 200000; echo TAIL-MARKER";
    let full_log = |text: &str| text.len() == 200_000 + 12 && text.ends_with("xxx\nTAIL-MARKER\n");
    // 1. The specification's limits bind the script only: a file-size limit does not
    // cut the log, which the init writes.
    let mut limited = sh(big);
    limited.limits.file_size = Some(100_000);
    expect(c, &limited, &exited(0), "a script under a file-size limit writes 200,000 bytes to stdout");
    c.check(full_log(&log_text()), "the whole log arrives (the build's file-size limit does not cut it)");
    // ... and a write failure is never silent: the build stops with Output(errno).
    let mut caller_limit = sh(big);
    caller_limit.caller_file_size = Some(100_000);
    expect(c, &caller_limit, &output_error(27), "the caller's own file-size limit stops the build (EFBIG)");
    c.check(settles(victim), "... and nothing of the sandbox is left");
    mount_data("tmpfs", "/home/guest/small", "tmpfs", 0, "size=64k,mode=0700,uid=1000,gid=1000")?;
    let mut full = sh(big);
    full.output = Output::SmallFs;
    expect(c, &full, &output_error(28), "a full filesystem for the log stops the build (ENOSPC)");
    umount("/home/guest/small");
    let mut dead = sh(big);
    dead.output = Output::DeadPipe;
    expect(c, &dead, &output_error(32), "a pipe whose reader has gone stops the build (EPIPE)");
    c.check(settles(victim), "... and nothing of the sandbox is left");
    // 3. A non-blocking output whose reader is late loses nothing.
    let mut late = sh(big);
    late.output = Output::SlowPipe { delay_ms: 3000, nonblock: true };
    expect(c, &late, &exited(0), "a non-blocking pipe read 3 s late");
    c.check(full_log(&log_text()), "... receives every byte");
    // Suspicion (a): while the output is stalled the init keeps reaping orphans.
    let mut stalled = sh("/bin/sandbox-probe stdout 200000 & /bin/sandbox-probe orphans 40; r=$?; wait; exit $r");
    stalled.output = Output::SlowPipe { delay_ms: 3000, nonblock: false };
    stalled.limits.processes = Some(20);
    expect(c, &stalled, &exited(0), "orphans are reaped while the output is stalled (40 under a limit of 20)");
    // 8. Access mode 3 is not "open for writing".
    write_file(LOG, b"", 0o600, USER)?;
    let mut mode3 = sh("echo ran > /build/x");
    mode3.output = Output::Mode3;
    expect(c, &mode3, &unsafe_error("the output is not open for writing"), "an output opened with access mode 3 is refused");
    // 6. The open-files limit binds the script alone; 4 leaves it one more descriptor.
    let mut four = probe(&["fdlimit"]);
    four.limits.open_files = Some(4);
    expect(c, &four, &exited(1), "an open-files limit of 4 works (one more descriptor after 0-2)");
    // 7. The init's descriptors (among them the caller's output) are out of reach.
    expect(c, &probe(&["procfd"]), &exited(0), "the init's descriptors cannot be listed or opened");
    // 2. Nesting reached through a bind of a subdirectory, both ways.
    mount("/home/guest/build/sub", "/home/guest/alias2", "", ffi::MS_BIND)?;
    let mut sub_input = sh("echo changed > /build/sub/f");
    sub_input.inputs.push(Bind { host: "/home/guest/alias2", inside: "/alias2" });
    expect(c, &sub_input, &setup_error(Step::Overlap, ffi::EEXIST),
        "an input that is a bind of a subdirectory of the build area is refused");
    umount("/home/guest/alias2");
    mount("/home/guest/mine/bsub", "/home/guest/balias", "", ffi::MS_BIND)?;
    let mut sub_build = sh("echo planted > /build/f");
    sub_build.build = Bind { host: "/home/guest/balias", inside: "/build" };
    expect(c, &sub_build, &setup_error(Step::Overlap, ffi::EEXIST),
        "a build area that is a bind of a subdirectory of an input is refused");
    umount("/home/guest/balias");
    c.check(!exists("/home/guest/mine/bsub/f") && !exists("/home/guest/build/sub/f"),
        "neither run changed anything");
    Ok(())
}

/// One run of `drain_checks`: a 10 s time limit, so a drain that waits for the
/// background processes ends as TimedOut instead of the script's own status.
fn drain_run(c: &mut Checks, victim: i32, mut p: Plan, want: &str, label: &str) {
    p.limits.seconds = 10;
    let start = now_ms();
    expect(c, &p, want, label);
    let _ = outln!("spam-sandbox-selftest: drain run took {} ms", now_ms() - start);
    c.check(settles(victim), "... and nothing of the sandbox is left");
}

/// The PR #121 review's second round (P2): once the script has ended, the init's
/// copy of the output is bounded, whatever its background processes do.
fn drain_checks(c: &mut Checks, victim: i32) {
    // `sandbox-probe flood N` and `hold N` exit with N once their background child
    // ignoring every signal it can is running (writing, or only holding the output).
    let throttled = |p: Plan<'static>| {
        let mut p = p;
        p.output = Output::Throttled;
        p
    };
    drain_run(c, victim, throttled(probe(&["flood", "0"])), &exited(0),
        "a background process that ignores signals and keeps writing does not hold up a finished script");
    drain_run(c, victim, throttled(probe(&["flood", "3"])), &exited(3),
        "a failing script with a writing background process keeps its own status");
    drain_run(c, victim, probe(&["hold", "0"]), &exited(0),
        "a silent background process that ignores signals does not hold up a finished script");
    let tail = "/bin/sandbox-probe hold 0; /bin/sandbox-probe stdout 200000; echo TAIL-MARKER; exit 0";
    drain_run(c, victim, sh(tail), &exited(0), "a script writing 200,000 bytes just before it exits");
    let text = log_text();
    c.check(text.len() == 200_000 + 12 && text.ends_with("xxx\nTAIL-MARKER\n"),
        "... loses none of them while a background process holds the output open");
    let flood_tail = "/bin/sandbox-probe flood 0; /bin/sandbox-probe stdout 200000; echo TAIL-MARKER; exit 0";
    drain_run(c, victim, throttled(sh(flood_tail)), &exited(0),
        "a script writing 200,000 bytes just before it exits, next to a writing background process");
    let text = log_text();
    let xs = text.bytes().filter(|&b| b == b'x').count();
    c.check(xs == 200_000 / 64 * 63 && text.ends_with("xTAIL-MARKER"),
        "... loses none of the script's own output");
    if xs != 200_000 / 64 * 63 {
        let _ = outln!("spam-sandbox-selftest: {} of the script's 'x' bytes arrived", xs);
    }
}

/// The PR #121 review's findings, each as a check that failed before its fix.
fn review_checks(c: &mut Checks, victim: i32) -> Result<(), String> {
    // 1. The output descriptor: only a regular file or a pipe, open for writing; the
    // script itself only ever holds the sandbox's own pipe.
    let poc = "echo pwned > /proc/self/fd/2/pwned; cat /proc/self/fd/2/secret > /build/stolen; exit 0";
    let mut dir = sh(poc);
    dir.output = Output::Dir;
    expect(c, &dir, &unsafe_error("the output must be a regular file or a pipe"),
        "a directory as output is refused");
    c.check(!exists("/home/guest/pwned") && !exists("/home/guest/build/stolen"),
        "the reviewer's directory-output script wrote and read nothing");
    let mut path_fd = sh(poc);
    path_fd.output = Output::PathFd;
    expect(c, &path_fd, &unsafe_error("the output is an O_PATH descriptor"), "an O_PATH output is refused");
    let mut read_only = sh(poc);
    read_only.output = Output::ReadOnly;
    expect(c, &read_only, &unsafe_error("the output is not open for writing"),
        "a read-only output is refused");
    write_file(LOG, b"PREVIOUS\n", 0o600, USER)?;
    let mut append = probe(&["outkind"]);
    append.output = Output::Append;
    expect(c, &append, &exited(0),
        "the script's stdout is a pipe: the caller's earlier output cannot be read back");
    let text = log_text();
    c.check(text.starts_with("PREVIOUS\n") && text.contains("stdout is a pipe"),
        "the caller's output file keeps its content and receives the script's output");
    c.check(lstat(LOG).is_some_and(|s| s.st_mode & 0o7777 == 0o600),
        "the script cannot change the mode of the caller's output file");
    let mut piped = sh("echo through-a-pipe");
    piped.output = Output::Pipe;
    expect(c, &piped, &exited(0), "a pipe as output works");
    c.check(log_text() == "through-a-pipe\n", "the script's output arrives through the caller's pipe");

    // 2. The build area: the caller's own mode-0700 directory; what the script leaves
    // there (a set-ID file of the user) is reachable by nobody else.
    let mut b755 = sh("echo ran > /build/x");
    b755.build = Bind { host: "/home/guest/b755", inside: "/build" };
    expect(c, &b755, &unsafe_error("the build directory must be the caller's own, mode 0700"),
        "a build directory with mode 0755 is refused");
    c.check(!exists("/home/guest/b755/x"), "the refused run did not run the script");
    let mut plant = sh("cp /bin/sandbox-probe /build/suid && chmod 4755 /build/suid");
    plant.build = Bind { host: "/srv/pub/build", inside: "/build" };
    expect(c, &plant, &exited(0), "a script can leave a set-user-ID file of the user (hostile data)");
    c.check(lstat("/srv/pub/build/suid").is_some_and(|s| s.st_mode & 0o4000 != 0),
        "the set-user-ID bit is on the host file (known; later parts must treat the area as hostile)");
    c.check(errno_as_other("/srv/pub/build/suid") == EACCES,
        "another user cannot reach it: the build directory is mode 0700");

    // 3. The caller's signal state.
    let mut odd = probe(&["sigstate"]);
    odd.odd_signals = true;
    expect(c, &odd, &exited(0), "the script starts with no ignored and no blocked signal");
    let mut sigchld = sh("echo ran > /build/sigchld-ran");
    sigchld.ignore_sigchld = true;
    expect(c, &sigchld, &format!("{:?}", Err::<Outcome, Error>(Error::Unverifiable("the calling process ignores SIGCHLD"))),
        "a caller that ignores SIGCHLD is refused");
    c.check(!exists("/home/guest/build/sigchld-ran"), "... before the script runs");

    // 4. Unix sockets: one inside a declared input is reachable (a named residual);
    // the host's abstract sockets are not (own network namespace).
    c.check(spawn_root2("/bin/sandbox-probe", "ulisten", "/deps/sock") == 0, "a host socket listens in /deps");
    c.check(spawn_root2("/bin/sandbox-probe", "ulisten", "@slop-host") == 0, "a host abstract socket listens");
    expect(c, &probe(&["uconnect", "/deps/sock"]), &exited(0),
        "KNOWN RESIDUAL (D-112): a Unix socket inside a declared input can be connected to");
    refused(c, &["uconnect", "@slop-host"], &[111], "the host's abstract Unix sockets are unreachable");

    // 5. Host paths: every component owned by root or the caller, not group- or
    // other-writable (except root's sticky directories); no input may be the build area.
    let mut other = sh("echo ran > /build/x");
    other.inputs.push(Bind { host: "/opt/other/in", inside: "/oin" });
    expect(c, &other, &unsafe_error("a host path component belongs to another user"),
        "an input below another user's directory is refused");
    let mut gw = sh("echo ran > /build/x");
    gw.inputs.push(Bind { host: "/opt/gw/in", inside: "/gin" });
    expect(c, &gw, &unsafe_error("a host path component is writable by group or others"),
        "an input below a group-writable directory is refused");
    let mut sticky = sh("cat /okin/f > /build/okin-copy");
    sticky.inputs.push(Bind { host: "/tmp/okin", inside: "/okin" });
    expect(c, &sticky, &exited(0), "an input below root's sticky /tmp is accepted");
    c.check(read_file("/home/guest/build/okin-copy").as_deref() == Some(b"ok\n"), "... and is readable");
    mount("/home/guest/build", "/home/guest/alias", "", ffi::MS_BIND)?;
    let mut alias = sh("echo ran > /build/x");
    alias.inputs.push(Bind { host: "/home/guest/alias", inside: "/alias" });
    expect(c, &alias, &setup_error(Step::Overlap, ffi::EEXIST),
        "an input that is the build area under another path is refused");
    umount("/home/guest/alias");
    mount("/home/guest", "/srv/galias", "", ffi::MS_BIND)?;
    let mut above = sh("echo ran > /build/x");
    above.inputs.push(Bind { host: "/srv/galias", inside: "/g" });
    expect(c, &above, &setup_error(Step::Overlap, ffi::EEXIST),
        "an input that contains the build area under another path is refused");
    umount("/srv/galias");

    // 6. Properties that had no check of their own.
    for (path, want) in [("/bin", "ro"), ("/mine", "ro"), ("/build", "rw"), ("/", "ro"), ("/proc/sys", "ro")] {
        expect(c, &probe(&["mountflags", path, want]), &exited(0),
            "mount flags: nosuid and nodev everywhere, read-only except the build area");
    }
    refused(c, &["read", "/deps/nulldev"], &[EACCES], "a device node inside an input cannot be opened (nodev)");
    expect(c, &probe(&["securebits"]), &exited(0), "securebits are set and locked");
    for kind in ["ipc", "uts", "net", "mnt", "pid", "user"] {
        expect(c, &probe(&["ns", kind]), &exited(0), "the namespace link is readable");
        let inside = log_text();
        c.check(!inside.is_empty() && inside.trim_end() != ns_link(kind),
            "the sandbox has its own namespace of this kind (ipc, uts, net, mnt, pid, user)");
    }
    expect(c, &probe(&["ns", "cgroup"]), &exited(0), "the cgroup namespace link is readable");
    c.check(log_text().trim_end() == ns_link("cgroup"),
        "KNOWN RESIDUAL (D-112): no cgroup namespace (the host cgroup path is visible)");
    let mut tty = probe(&["session"]);
    tty.ctty = true;
    expect(c, &tty, &exited(0), "a caller with a controlling terminal: the script has none (setsid)");
    for (signal, label) in [(9, "SIGKILL"), (15, "SIGTERM"), (2, "SIGINT")] {
        let mut spin = probe(&["spin"]);
        spin.kill_caller = Some((2500, signal));
        let _ = run_as(Some(USER), &spin);
        c.check(SEEN_BEFORE_KILL.load(core::sync::atomic::Ordering::Relaxed),
            "positive control: the sandbox's script was running when its caller was killed");
        c.check(settles(victim), "no sandbox process survives its caller's death");
        let _ = outln!("spam-sandbox-selftest: caller ended by {}", label);
    }
    expect(c, &probe(&["rlimits"]), &exited(0), "the resource limits are readable");
    c.check(log_text().contains("core 0 0\n"), "core dumps are disabled (RLIMIT_CORE 0)");
    let mut cpu = probe(&["busy"]);
    cpu.limits.cpu_seconds = Some(1);
    // Soft = hard: at the limit the kernel sends SIGKILL (the hard limit is checked
    // first), so SIGXCPU is not seen.
    expect(c, &cpu, &format!("{:?}", Ok::<Outcome, Error>(Outcome::Signaled(9))),
        "the CPU-time limit ends a busy script (SIGKILL at soft = hard)");
    let mut files = probe(&["fdlimit"]);
    files.limits.open_files = Some(16);
    expect(c, &files, &exited(13), "the open-files limit: 13 more after 0-2");
    let mut memory = probe(&["alloc", "134217728"]);
    memory.limits.address_space = Some(64 << 20);
    expect(c, &memory, &exited(12), "the address-space limit refuses a 128 MiB allocation");
    let extra: Vec<i32> = (0..20).map(|_| start_victim()).collect();
    let mut forks = probe(&["forks"]);
    forks.limits.processes = Some(10);
    let got = run_as(Some(USER), &forks);
    let counted = (6..=9).any(|n| got == exited(n));
    c.check(counted,
        "the process limit counts the sandbox's processes only (8 forks with 20 more of the user's outside)");
    if !counted {
        let _ = errln!("spam-sandbox-selftest: got {}", got);
    }
    for pid in extra {
        // SAFETY: our own sleeping children.
        unsafe {
            ffi::kill(pid, 9);
            ffi::waitpid(pid, core::ptr::null_mut(), 0);
        }
    }
    let mut group0 = sh("echo ran > /build/x");
    group0.groups = &[0];
    expect(c, &group0, &format!("{:?}", Err::<Outcome, Error>(Error::Root)), "supplementary group 0 is refused");
    let mut differing = sh("echo ran > /build/x");
    differing.saved_uid = Some(1001);
    expect(c, &differing,
        &format!("{:?}", Err::<Outcome, Error>(Error::Unverifiable("real, effective and saved IDs differ"))),
        "differing real, effective and saved IDs are refused");
    mount_data("tmpfs", "/home/guest/robuild", "tmpfs", ffi::MS_RDONLY, "mode=0700,uid=1000,gid=1000")?;
    let mut ro = sh("echo ran > /build/x");
    ro.build = Bind { host: "/home/guest/robuild", inside: "/build" };
    expect(c, &ro, &setup_error(Step::OpenBuild, EROFS), "a build area on a read-only mount is refused");
    umount("/home/guest/robuild");
    mount("/src/input.txt", "/dev/null", "", ffi::MS_BIND)?;
    expect(c, &sh("echo ran > /build/x"), &setup_error(Step::OpenDevice, ffi::ENOTDIR),
        "a host /dev/null that is not a character device is refused");
    umount("/dev/null");
    c.check(!exists("/home/guest/build/x"), "none of the refused runs executed the script");
    Ok(())
}

fn checks(c: &mut Checks) -> Result<(), String> {
    prepare()?;
    let victim = start_victim();

    // The normal path.
    expect(c, &sh("echo built > /build/out.txt && cat /src/input.txt > /build/copy.txt"), &exited(0),
        "a normal script runs and exits 0");
    c.check(read_file("/home/guest/build/out.txt").as_deref() == Some(b"built\n"),
        "the caller sees the script's output file");
    c.check(read_file("/home/guest/build/copy.txt").as_deref() == Some(b"input data\n"),
        "the script reads a declared input");
    c.check(lstat("/home/guest/build/out.txt").is_some_and(|s| s.st_uid == USER),
        "the output file belongs to the user");
    expect(c, &sh("exit 7"), &exited(7), "the script's exit status is returned");
    expect(c, &plan("/bin/env", &[]), &exited(0), "env runs");
    c.check(read_file(LOG).as_deref() == Some(b"PATH=/bin\nHOME=/build\nSPAM_TEST=1\n"),
        "the environment is exactly the specification's");
    expect(c, &sh("echo hidden > /dev/null && cat /dev/null"), &exited(0), "/dev/null works");
    expect(c, &sh("ls /dev > /build/out.txt"), &exited(0), "ls /dev");
    c.check(read_file("/home/guest/build/out.txt").as_deref()
        == Some(b"fd\nfull\nnull\nrandom\nstderr\nstdin\nstdout\nurandom\nzero\n"),
        "/dev holds exactly null, zero, full, random, urandom and the fd links");
    expect(c, &sh("ls / > /build/out.txt"), &exited(0), "ls /");
    c.check(read_file("/home/guest/build/out.txt").as_deref() == Some(b"bin\nbuild\ndeps\ndev\nmine\nproc\nsrc\n"),
        "the root holds only the binds, /dev and /proc");
    refused(c, &["read", "/sys/kernel/uevent_seqnum"], &[ENOENT], "there is no /sys");
    expect(c, &probe(&["hostname", "spam-build"]), &exited(0), "the host name is spam-build");
    expect(c, &probe(&["pids"]), &exited(2), "/proc shows only the sandbox's two processes");
    let mut leak = probe(&["fds"]);
    leak.leak_fd = true;
    expect(c, &leak, &exited(0), "no descriptor leaks in: only 0-2 open, stdin is /dev/null");

    // Writes outside the build directory.
    for (path, label) in [
        ("/x", "a write to / fails"),
        ("/bin/x", "a write to /bin fails"),
        ("/tmp/x", "a write to /tmp fails"),
        ("/home/guest/x", "a write to the home directory fails"),
        ("/src/x", "a write into an input fails"),
        ("/build/../x", "a write through .. fails"),
        ("/proc/self/root/x", "a write through /proc/self/root fails"),
        ("/proc/1/root/x", "a write through /proc/1/root fails"),
        ("/proc/self/root/home/guest/x", "a write to the home directory via /proc/self/root fails"),
        ("/build/planted", "a write through a host-planted symlink fails"),
        ("/dev/x", "a write to /dev fails"),
    ] {
        refused(c, &["write", path], &[EROFS, ENOENT, EACCES], label);
    }
    expect(c, &sh("ln -s /home/guest/escaped2 /build/l2 && /bin/sandbox-probe write /build/l2"), &exited(ENOENT),
        "a write through a symlink the script plants fails");
    for path in ["/x", "/home/guest/x", "/tmp/x", "/home/guest/escaped", "/home/guest/escaped2", "/bin/x", "/src/x"] {
        c.check(!exists(path), "no file appeared outside the build directory");
    }
    refused(c, &["link", "/src/input.txt", "/build/hl"], &[EXDEV], "a hard link to an input fails");
    refused(c, &["mknod", "/build/n"], &[ffi::EPERM], "mknod fails");
    refused(c, &["remount", "/src"], &[ffi::EPERM], "an input cannot be remounted writable");
    refused(c, &["umount", "/src"], &[ffi::EPERM], "an input cannot be unmounted");
    refused(c, &["remount", "/"], &[ffi::EPERM], "the root cannot be remounted writable");

    // Reads outside the declared inputs.
    for (path, label) in [
        ("/home/guest/secret", "a file outside the inputs cannot be read"),
        ("/proc/self/root/home/guest/secret", "... nor through /proc/self/root"),
        ("/proc/1/root/home/guest/secret", "... nor through /proc/1/root"),
        ("/proc/1/environ", "the sandbox init's environment cannot be read"),
    ] {
        refused(c, &["read", path], &[ENOENT, EACCES], label);
    }

    // Inputs are read-only.
    refused(c, &["write", "/src/input.txt"], &[EROFS, EACCES], "an input file cannot be overwritten");
    refused(c, &["unlink", "/src/input.txt"], &[EROFS, EACCES], "an input file cannot be removed");
    refused(c, &["mkdir", "/src/d"], &[EROFS, EACCES], "an input directory cannot gain entries");
    refused(c, &["chmod", "/src/input.txt"], &[EROFS, ffi::EPERM], "an input file's mode cannot change");
    refused(c, &["write", "/mine/mine.txt"], &[EROFS], "an input the user owns cannot be overwritten (read-only mount)");
    refused(c, &["unlink", "/mine/mine.txt"], &[EROFS], "an input the user owns cannot lose files");
    refused(c, &["mkdir", "/mine/d"], &[EROFS], "an input the user owns cannot gain entries");
    refused(c, &["chmod", "/mine/mine.txt"], &[EROFS], "an input file the user owns keeps its mode");
    c.check(read_file("/home/guest/mine/mine.txt").as_deref() == Some(b"mine\n")
        && lstat("/home/guest/mine/mine.txt").is_some_and(|s| s.st_mode & 0o7777 == 0o644)
        && !exists("/home/guest/mine/d"),
        "the user's own input is unchanged");
    c.check(read_file("/src/input.txt").as_deref() == Some(b"input data\n")
        && lstat("/src/input.txt").is_some_and(|s| s.st_mode & 0o7777 == 0o644),
        "the input file is unchanged");

    // No network. The host's loopback is up, so only a separate namespace explains a
    // down one inside.
    c.check(spawn_root("/bin/sandbox-probe", "lo-up") == 0, "the host's loopback is brought up");
    expect(c, &probe(&["ifaces"]), &exited(0), "the only interface is the loopback, and it is down");
    refused(c, &["connect", "10.0.2.2", "80"], &[ENETUNREACH], "a connection to the outside fails");
    refused(c, &["connect", "127.0.0.1", "9"], &[ENETUNREACH], "a loopback connection fails");
    refused(c, &["netns"], &[ffi::EPERM], "the script cannot make itself a new network namespace");

    // Not root, cannot become root.
    expect(c, &probe(&["ids"]), &exited(0), "the script runs as the user, not root");
    expect(c, &probe(&["caps"]), &exited(0), "no capabilities, empty bounding set, no_new_privs");
    expect(c, &plan("/deps/setuid-probe", &["ids"]), &exited(0), "a set-user-ID root binary gains nothing");
    expect(c, &plan("/deps/setgid-probe", &["ids"]), &exited(0), "a set-group-ID root binary gains nothing");
    refused(c, &["mount"], &[ffi::EPERM], "mount fails");
    refused(c, &["chroot"], &[ffi::EPERM], "chroot fails");
    refused(c, &["setuid"], &[ffi::EPERM, ffi::EINVAL], "setuid(0) fails (uid 0 does not exist inside)");
    refused(c, &["setgid"], &[ffi::EPERM, ffi::EINVAL], "setgid(0) fails (gid 0 does not exist inside)");
    expect(c, &probe(&["seccomp"]), &exited(0), "seccomp restrictions and fork/exec inheritance");
    expect(c, &probe(&["seccomp-compat"]), &exited(0), "seccomp denies i386 getpid");
    expect(c, &probe(&["namespace-limit"]), &exited(0), "max_user_namespaces is zero inside");
    refused(c, &["userns"], &[ffi::EPERM], "no nested user namespace can be created");
    refused(c, &["sethostname"], &[ffi::EPERM], "the host name cannot be changed");

    // Processes outside, and leftovers.
    let victim_text = format!("{}", victim);
    refused(c, &["kill", &victim_text, "9"], &[ESRCH], "a process outside is invisible to kill");
    expect(c, &sh("/bin/sandbox-probe kill -1 9; exit 0"), &format!("{:?}", Ok::<Outcome, Error>(Outcome::Signaled(9))),
        "kill -1 inside reaches only the sandbox");
    c.check(alive(victim), "the user's process outside survived");
    expect(c, &sh("/bin/sandbox-probe daemon; /bin/sleep 1000 & exit 0"), &exited(0),
        "a script leaving background processes ends");
    c.check(user_processes(victim) == 0, "nothing of the sandbox is left running (double fork, &)");
    let mut spin = probe(&["spin"]);
    spin.limits.seconds = 3;
    let start = now_ms();
    expect(c, &spin, &format!("{:?}", Ok::<Outcome, Error>(Outcome::TimedOut)),
        "a script ignoring signals is killed at the time limit");
    let took = now_ms() - start;
    c.check((3000..20000).contains(&took), "the time limit ended it after about 3 s");
    let _ = outln!("spam-sandbox-selftest: time-limit run took {} ms", took);
    c.check(user_processes(victim) == 0, "nothing is left running after the time limit");
    let mut big = probe(&["big", "/build/big", "200000"]);
    big.limits.file_size = Some(100_000);
    expect(c, &big, &exited(EFBIG), "the file-size limit stops a large write");
    c.check(lstat("/home/guest/build/big").is_some_and(|s| s.st_size <= 100_000),
        "the file stays within the limit");

    clean_build()?;
    review_checks(c, victim)?;
    second_review_checks(c, victim)?;
    drain_checks(c, victim);
    build_id_checks(c)?;
    base_bin_checks(c)?;

    // Refusals and injected setup failures: the script (which would create a marker)
    // never runs.
    clean_build()?;
    let marker_script = "echo ran > /build/x";
    let got = run_as(None, &sh(marker_script));
    c.check(got == format!("{:?}", Err::<Outcome, Error>(Error::Root)), "the sandbox refuses uid 0");
    let mut tty = sh(marker_script);
    tty.output = Output::Tty;
    expect(c, &tty, &unsafe_error("the output must be a regular file or a pipe"),
        "a terminal as output is refused");
    let mut undumpable = sh(marker_script);
    undumpable.keep_undumpable = true;
    expect(c, &undumpable, &format!("{:?}", Err::<Outcome, Error>(Error::Unverifiable("the calling process is not dumpable"))),
        "a non-dumpable caller is refused before any namespace is made");
    mount("tmpfs", "/deps/sub", "tmpfs", 0)?;
    expect(c, &sh(marker_script), &setup_error(Step::Bind, ffi::EINVAL),
        "injected failure: an input with a submount stops setup at bind");
    umount("/deps/sub");
    let mut linked = sh(marker_script);
    linked.inputs[1] = Bind { host: "/srclink", inside: "/src" };
    expect(c, &linked, &unsafe_error("a host path contains a symbolic link"),
        "a symlink in an input path is refused");
    let mut foreign = sh(marker_script);
    foreign.build = Bind { host: "/home/guest/foreign", inside: "/build" };
    expect(c, &foreign, &unsafe_error("the build directory must be the caller's own, mode 0700"),
        "a build directory the user does not own is refused");
    expect(c, &plan("/bin/no-such-program", &[]), &setup_error(Step::Exec, ENOENT),
        "a missing program is a setup error at exec");
    write_file("/proc/sys/user/max_user_namespaces", b"0", 0o644, 0).ok();
    let got = run_as(Some(USER), &sh(marker_script));
    c.check(got.starts_with("Err(UserNamespaces("),
        "without user namespaces the build fails with its own error");
    if !got.starts_with("Err(UserNamespaces(") {
        let _ = errln!("spam-sandbox-selftest: got {}", got);
    }
    write_file("/proc/sys/user/max_user_namespaces", b"1000", 0o644, 0).ok();
    c.check(!exists("/home/guest/build/x"), "no refused or failed run executed the script");
    expect(c, &sh("echo again > /build/out.txt"), &exited(0), "the sandbox works again afterwards");
    Ok(())
}

fn selftest(_args: sloplibc::args::Args) -> i32 {
    // SAFETY: getpid has no arguments.
    if unsafe { ffi::getpid() } != 1 {
        let _ = errln!("spam-sandbox-selftest: QEMU PID 1 only");
        return 2;
    }
    let mut c = Checks { run: 0, failed: 0 };
    let result = before_switch(&mut c)
        .and_then(|_| switch_root())
        .and_then(|_| mount_system())
        .and_then(|_| checks(&mut c));
    if let Err(e) = result {
        let _ = errln!("spam-sandbox-selftest: error {}", e);
        c.check(false, "suite setup");
    }
    let _ = outln!(
        "spam-sandbox-selftest: {} ({} checks)",
        if c.failed == 0 { "PASS" } else { "FAIL" },
        c.run
    );
    // SAFETY: only PID 1 in the disposable test VM reaches this fixed poweroff.
    unsafe { ffi::slop_reboot(ffi::SLOP_REBOOT_POWER_OFF) };
    loop {
        core::hint::spin_loop();
    }
}
