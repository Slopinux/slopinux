//! The sandbox's own side (D-112): everything that runs in the child created by
//! `sandbox::run`, which is PID 1 of a new PID namespace inside a new user namespace.
//! It builds the root, locks itself down, starts the script and reports its status.
//!
//! The child allocates nothing: every string it needs is prepared by the parent in
//! `Prepared`. Each step is checked; on failure it reports the step and errno to the
//! parent and exits, before the script runs.

use crate::sandbox::{
    Error, Identity, Spec, Step, MESSAGE, REPORT_SETUP, REPORT_STATUS, TMPFS_MAGIC,
};
use alloc::{ffi::CString, string::String, vec::Vec};
use core::ffi::CStr;
use core::ptr::null;
use sloplibc::ffi::{self, c_char};

/// The directory over which the new root is assembled, in the private mount namespace
/// (the host's directory is never changed). It must exist on the host.
const STAGE: &str = "/tmp";
/// The sandbox's host name (its own UTS namespace), fixed for reproducible builds.
pub const HOSTNAME: &str = "spam-build";
/// Device nodes the sandbox binds from the host's /dev, read-only.
pub const DEVICES: [&str; 5] = ["null", "zero", "full", "random", "urandom"];
/// Symbolic links in the sandbox's /dev.
pub const DEV_LINKS: [(&str, &str); 4] = [
    ("fd", "/proc/self/fd"),
    ("stdin", "/proc/self/fd/0"),
    ("stdout", "/proc/self/fd/1"),
    ("stderr", "/proc/self/fd/2"),
];

/// The user and group IDs the script has inside its user namespace. OPEN OWNER
/// QUESTION (D-112): the most conservative choice is used, the caller's own IDs
/// mapped to themselves (nothing else is mapped, so no other ID, root included,
/// exists inside); a fixed build ID would make builds by different users more alike.
pub fn inside_ids(id: Identity) -> (u32, u32) {
    (id.uid, id.gid)
}

const SIGKILL: u64 = 9;
const O_RDONLY: i32 = 0;
const AT_FDCWD: i32 = ffi::AT_FDCWD;
const S_IFCHR: u32 = 0o020000;
/// statfs(2) f_flags bits.
const ST_RDONLY: i64 = 1;
const ST_NODEV: i64 = 4;
const ST_NOEXEC: i64 = 8;
const CAP_LIMIT: u64 = 64;

/// A bind prepared by the parent.
pub(crate) struct PreparedBind {
    /// Host path components, each NUL-terminated.
    host: Vec<CString>,
    /// The mount point under STAGE and every ancestor below STAGE, outermost first.
    stage_dirs: Vec<CString>,
    writable: bool,
}

/// Everything the child needs, prepared before the clone.
pub(crate) struct Prepared {
    uid_map: CString,
    gid_map: CString,
    binds: Vec<PreparedBind>,
    devices: Vec<(Vec<CString>, CString)>,
    dev_links: Vec<(CString, CString)>,
    workdir: CString,
    program: CString,
    _argv: Vec<CString>,
    argv: Vec<*const c_char>,
    _env: Vec<CString>,
    env: Vec<*const c_char>,
    output: i32,
    limits: [(i32, Option<u64>); 5],
}

fn c(s: &str) -> Result<CString, Error> {
    CString::new(s).map_err(|_| Error::Invalid("NUL in a string"))
}

impl Prepared {
    pub(crate) fn new(spec: &Spec, id: Identity) -> Result<Self, Error> {
        let (inside_uid, inside_gid) = inside_ids(id);
        let mut binds = Vec::new();
        let all = spec.inputs.iter().map(|b| (b, false)).chain([(&spec.build, true)]);
        for (bind, writable) in all {
            let host = bind
                .host
                .split('/')
                .filter(|s| !s.is_empty())
                .map(c)
                .collect::<Result<Vec<_>, _>>()?;
            let mut stage_dirs = Vec::new();
            let mut path = String::from(STAGE);
            for component in bind.inside.split('/').filter(|s| !s.is_empty()) {
                path.push('/');
                path.push_str(component);
                stage_dirs.push(c(&path)?);
            }
            binds.push(PreparedBind { host, stage_dirs, writable });
        }
        let mut devices = Vec::new();
        for name in DEVICES {
            devices.push((alloc::vec![c("dev")?, c(name)?], c(&alloc::format!("{}/dev/{}", STAGE, name))?));
        }
        let mut dev_links = Vec::new();
        for (name, target) in DEV_LINKS {
            dev_links.push((c(target)?, c(&alloc::format!("{}/dev/{}", STAGE, name))?));
        }
        let program = c(spec.program)?;
        let mut argv_strings = alloc::vec![program.clone()];
        for a in spec.args {
            argv_strings.push(c(a)?);
        }
        let env_strings = spec.env.iter().map(|e| c(e)).collect::<Result<Vec<_>, _>>()?;
        let mut argv: Vec<*const c_char> = argv_strings.iter().map(|s| s.as_ptr()).collect();
        argv.push(null());
        let mut env: Vec<*const c_char> = env_strings.iter().map(|s| s.as_ptr()).collect();
        env.push(null());
        let l = spec.limits;
        Ok(Self {
            uid_map: c(&alloc::format!("{} {} 1\n", inside_uid, id.uid))?,
            gid_map: c(&alloc::format!("{} {} 1\n", inside_gid, id.gid))?,
            binds,
            devices,
            dev_links,
            workdir: c(spec.build.inside)?,
            program,
            _argv: argv_strings,
            argv,
            _env: env_strings,
            env,
            output: spec.output,
            limits: [
                (ffi::RLIMIT_CPU, l.cpu_seconds),
                (ffi::RLIMIT_FSIZE, l.file_size),
                (ffi::RLIMIT_NPROC, l.processes),
                (ffi::RLIMIT_NOFILE, l.open_files),
                (ffi::RLIMIT_AS, l.address_space),
            ],
        })
    }
}

/// Sends one report to the parent; errors are ignored (the parent then sees a lost
/// sandbox).
fn report(fd: i32, kind: u8, step: Step, value: i32) {
    let v = value.to_le_bytes();
    let message: [u8; MESSAGE] = [kind, step as u8, v[0], v[1], v[2], v[3]];
    // SAFETY: the buffer is readable for its length; a pipe write of 6 bytes is atomic.
    unsafe { ffi::write(fd, message.as_ptr().cast(), message.len()) };
}

/// Reports a failed step with the current errno and ends this process.
fn fail(fd: i32, step: Step) -> ! {
    fail_with(fd, step, ffi::errno())
}

fn fail_with(fd: i32, step: Step, errno: i32) -> ! {
    report(fd, REPORT_SETUP, step, errno);
    // SAFETY: ends only this process; no parent-side cleanup may run here.
    unsafe { ffi::_exit(127) }
}

fn ok(fd: i32, step: Step, r: i32) {
    if r < 0 {
        fail(fd, step);
    }
}

fn mount(source: *const c_char, target: &CStr, fstype: *const c_char, flags: u64, data: *const c_char) -> i32 {
    // SAFETY: every pointer is null or a NUL-terminated string that outlives the call.
    unsafe { ffi::mount(source, target.as_ptr(), fstype, flags, data.cast()) }
}

/// Writes a whole short string into a /proc file.
fn write_proc(fd: i32, step: Step, path: &CStr, text: &[u8]) {
    // SAFETY: path is terminated; no file is created, so no mode is needed.
    let f = unsafe { ffi::openat(AT_FDCWD, path.as_ptr(), ffi::O_WRONLY | ffi::O_CLOEXEC) };
    ok(fd, step, f);
    // SAFETY: text is readable for its length.
    let n = unsafe { ffi::write(f, text.as_ptr().cast(), text.len()) };
    if n != text.len() as isize {
        fail(fd, step);
    }
    // SAFETY: f was opened above.
    ok(fd, step, unsafe { ffi::close(f) });
}

/// Opens a host path without following any symbolic link, as an O_PATH descriptor of
/// a directory, or (`device`) of a character device.
fn open_host(fd: i32, step: Step, components: &[CString], device: bool) -> i32 {
    // SAFETY: fixed root path.
    let mut dir = unsafe {
        ffi::openat(AT_FDCWD, c"/".as_ptr(), ffi::O_PATH | ffi::O_DIRECTORY | ffi::O_CLOEXEC)
    };
    ok(fd, step, dir);
    for (i, component) in components.iter().enumerate() {
        let last = i + 1 == components.len();
        let mut flags = ffi::O_PATH | ffi::O_NOFOLLOW | ffi::O_CLOEXEC;
        if !(last && device) {
            flags |= ffi::O_DIRECTORY;
        }
        // SAFETY: dir is open, component terminated, no file is created.
        let next = unsafe { ffi::openat(dir, component.as_ptr(), flags) };
        // SAFETY: dir was opened above and is replaced.
        unsafe { ffi::close(dir) };
        ok(fd, step, next);
        dir = next;
    }
    let st = fstat(fd, step, dir);
    let kind = st.st_mode & ffi::S_IFMT;
    if device && kind != S_IFCHR || !device && kind != ffi::S_IFDIR {
        fail_with(fd, step, ffi::ENOTDIR);
    }
    dir
}

fn fstat(fd: i32, step: Step, target: i32) -> ffi::Stat {
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: st is writable memory of the C stat structure's size.
    ok(fd, step, unsafe { ffi::fstat(target, st.as_mut_ptr()) });
    // SAFETY: fstat succeeded.
    unsafe { st.assume_init() }
}

fn fstatfs(fd: i32, step: Step, target: i32) -> ffi::Statfs {
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: st is writable memory of the C statfs structure's size.
    ok(fd, step, unsafe { ffi::fstatfs(target, st.as_mut_ptr()) });
    // SAFETY: fstatfs succeeded.
    unsafe { st.assume_init() }
}

/// The flags the kernel keeps locked on a mount copied into this namespace: a remount
/// must repeat them (atime flags are preserved by a remount that names none).
fn locked(fd: i32, step: Step, source: i32) -> u64 {
    let flags = fstatfs(fd, step, source).f_flags;
    let mut out = 0;
    if flags & ST_RDONLY != 0 {
        out |= ffi::MS_RDONLY;
    }
    if flags & ST_NODEV != 0 {
        out |= ffi::MS_NODEV;
    }
    if flags & ST_NOEXEC != 0 {
        out |= ffi::MS_NOEXEC;
    }
    out
}

/// "/proc/self/fd/N": a bind source that is exactly the opened object.
fn fd_path(n: i32) -> [u8; 32] {
    let mut out = [0u8; 32];
    let prefix = b"/proc/self/fd/";
    out[..prefix.len()].copy_from_slice(prefix);
    let mut digits = [0u8; 10];
    let mut len = 0;
    let mut v = n as u32;
    loop {
        digits[len] = b'0' + (v % 10) as u8;
        len += 1;
        v /= 10;
        if v == 0 {
            break;
        }
    }
    for i in 0..len {
        out[prefix.len() + i] = digits[len - 1 - i];
    }
    out
}

fn bind(fd: i32, source: i32, target: &CStr, flags: u64) {
    let path = fd_path(source);
    let r = mount(path.as_ptr().cast(), target, null(), ffi::MS_BIND, null());
    ok(fd, Step::Bind, r);
    let r = mount(null(), target, null(), ffi::MS_REMOUNT | ffi::MS_BIND | flags, null());
    ok(fd, Step::Remount, r);
}

fn mkdir(fd: i32, step: Step, path: &CStr, existing_ok: bool) {
    // SAFETY: path is terminated.
    if unsafe { ffi::mkdirat(AT_FDCWD, path.as_ptr(), 0o755) } != 0
        && !(existing_ok && ffi::errno() == ffi::EEXIST)
    {
        fail(fd, step);
    }
}

/// Closes every descriptor from 3 up except those in `keep`.
fn close_others(fd: i32, keep: &[i32]) {
    let mut first: u32 = 3;
    let mut kept: [u32; 2] = [u32::MAX; 2];
    for (i, k) in keep.iter().enumerate().take(2) {
        kept[i] = *k as u32;
    }
    kept.sort_unstable();
    for k in kept {
        if k == u32::MAX || k < first {
            continue;
        }
        if k > first {
            // SAFETY: closes descriptors of this process only.
            ok(fd, Step::CloseDescriptors, unsafe { ffi::close_range(first, k - 1, 0) });
        }
        first = k + 1;
    }
    // SAFETY: as above.
    ok(fd, Step::CloseDescriptors, unsafe { ffi::close_range(first, u32::MAX, 0) });
}

fn prctl(fd: i32, step: Step, option: i32, arg: u64) {
    // SAFETY: prctl with integer arguments only.
    ok(fd, step, unsafe { ffi::prctl(option, arg, 0, 0, 0) });
}

/// The child's whole life; never returns.
pub(crate) fn main(p: &Prepared, fd: i32, life: i32) -> ! {
    // The sandbox dies with its parent; if the parent is already gone, stop now.
    prctl(fd, Step::Parent, ffi::PR_SET_PDEATHSIG, SIGKILL);
    let mut pfd = ffi::Pollfd { fd: life, events: ffi::POLLIN, revents: 0 };
    // SAFETY: one valid pollfd, no waiting.
    if unsafe { ffi::poll(&mut pfd, 1, 0) } != 0 {
        // SAFETY: the parent has gone; end silently.
        unsafe { ffi::_exit(127) };
    }
    // SAFETY: life is this process's copy of the read end.
    unsafe { ffi::close(life) };

    // Identity inside the user namespace (only the caller's own IDs exist there).
    write_proc(fd, Step::Setgroups, c"/proc/self/setgroups", b"deny");
    write_proc(fd, Step::UidMap, c"/proc/self/uid_map", p.uid_map.as_bytes());
    write_proc(fd, Step::GidMap, c"/proc/self/gid_map", p.gid_map.as_bytes());
    // No process in the sandbox may create a further user namespace.
    write_proc(fd, Step::NestedUserNamespaces, c"/proc/sys/user/max_user_namespaces", b"0");
    let namespaces = ffi::CLONE_NEWNS | ffi::CLONE_NEWNET | ffi::CLONE_NEWUTS | ffi::CLONE_NEWIPC;
    // SAFETY: changes only this process's namespaces.
    ok(fd, Step::Unshare, unsafe { ffi::unshare(namespaces) });
    let r = mount(null(), c"/", null(), ffi::MS_REC | ffi::MS_PRIVATE, null());
    ok(fd, Step::PrivateMounts, r);

    // Open every source in this namespace, without following symlinks.
    let mut sources: [i32; crate::sandbox_spec::MAX_INPUTS + 1] = [-1; crate::sandbox_spec::MAX_INPUTS + 1];
    for (i, b) in p.binds.iter().enumerate() {
        let step = if b.writable { Step::OpenBuild } else { Step::OpenInput };
        sources[i] = open_host(fd, step, &b.host, false);
        if b.writable {
            let st = fstat(fd, step, sources[i]);
            // SAFETY: getuid has no arguments.
            if st.st_uid != unsafe { ffi::getuid() } {
                fail_with(fd, step, ffi::EPERM);
            }
            if locked(fd, step, sources[i]) & ffi::MS_RDONLY != 0 {
                fail_with(fd, step, ffi::EROFS);
            }
        }
    }
    let mut devices = [-1i32; DEVICES.len()];
    for (i, (path, _)) in p.devices.iter().enumerate() {
        devices[i] = open_host(fd, Step::OpenDevice, path, true);
    }

    // A fresh tmpfs over STAGE becomes the root.
    let stage = c"/tmp";
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: path terminated, st writable; AT_SYMLINK_NOFOLLOW.
    ok(fd, Step::StageRoot, unsafe { ffi::fstatat(AT_FDCWD, stage.as_ptr(), st.as_mut_ptr(), 0x100) });
    // SAFETY: fstatat succeeded.
    if unsafe { st.assume_init() }.st_mode & ffi::S_IFMT != ffi::S_IFDIR {
        fail_with(fd, Step::StageRoot, ffi::ENOTDIR);
    }
    let r = mount(c"tmpfs".as_ptr(), stage, c"tmpfs".as_ptr(), ffi::MS_NOSUID | ffi::MS_NODEV | ffi::MS_NOEXEC,
        c"mode=0755,size=256k,nr_inodes=4096".as_ptr());
    ok(fd, Step::StageRoot, r);
    // SAFETY: path terminated.
    ok(fd, Step::StageRoot, unsafe { ffi::chdir(stage.as_ptr()) });
    let mut sfs = core::mem::MaybeUninit::<ffi::Statfs>::zeroed();
    // SAFETY: path terminated, sfs writable.
    ok(fd, Step::StageRoot, unsafe { ffi::statfs(c".".as_ptr(), sfs.as_mut_ptr()) });
    // SAFETY: statfs succeeded.
    if unsafe { sfs.assume_init() }.f_type != TMPFS_MAGIC {
        fail_with(fd, Step::StageRoot, ffi::EINVAL);
    }

    // The declared binds: inputs read-only, the build area writable; never set-ID or
    // device files.
    for (i, b) in p.binds.iter().enumerate() {
        let last = b.stage_dirs.len() - 1;
        for (j, dir) in b.stage_dirs.iter().enumerate() {
            mkdir(fd, Step::MountPoint, dir, j != last);
        }
        let mut flags = ffi::MS_NOSUID | ffi::MS_NODEV | locked(fd, Step::Remount, sources[i]);
        if !b.writable {
            flags |= ffi::MS_RDONLY;
        }
        bind(fd, sources[i], &b.stage_dirs[last], flags);
    }

    // /dev: a read-only tmpfs with five host devices and four links.
    let dev = c"/tmp/dev";
    mkdir(fd, Step::Dev, dev, false);
    let r = mount(c"tmpfs".as_ptr(), dev, c"tmpfs".as_ptr(), ffi::MS_NOSUID | ffi::MS_NOEXEC | ffi::MS_NODEV,
        c"mode=0755,size=16k,nr_inodes=64".as_ptr());
    ok(fd, Step::Dev, r);
    for (i, (_, target)) in p.devices.iter().enumerate() {
        // SAFETY: path terminated; creates an empty mount point file.
        let f = unsafe {
            ffi::openat(AT_FDCWD, target.as_ptr(), ffi::O_WRONLY | ffi::O_CREAT | ffi::O_EXCL | ffi::O_CLOEXEC, 0o444)
        };
        ok(fd, Step::Dev, f);
        // SAFETY: f was just opened.
        unsafe { ffi::close(f) };
        let flags = ffi::MS_RDONLY | ffi::MS_NOSUID | ffi::MS_NOEXEC | (locked(fd, Step::Dev, devices[i]) & ffi::MS_NODEV);
        bind(fd, devices[i], target, flags);
    }
    for (target, link) in &p.dev_links {
        // SAFETY: both strings are terminated.
        ok(fd, Step::Dev, unsafe { ffi::symlinkat(target.as_ptr(), AT_FDCWD, link.as_ptr()) });
    }
    let r = mount(null(), dev, null(),
        ffi::MS_REMOUNT | ffi::MS_BIND | ffi::MS_RDONLY | ffi::MS_NOSUID | ffi::MS_NOEXEC | ffi::MS_NODEV, null());
    ok(fd, Step::Dev, r);

    // /proc: a new instance that shows only this PID namespace; /proc/sys read-only.
    let proc = c"/tmp/proc";
    mkdir(fd, Step::Proc, proc, false);
    let r = mount(c"proc".as_ptr(), proc, c"proc".as_ptr(), ffi::MS_NOSUID | ffi::MS_NODEV | ffi::MS_NOEXEC, null());
    ok(fd, Step::Proc, r);
    let sys = c"/tmp/proc/sys";
    ok(fd, Step::Proc, mount(sys.as_ptr(), sys, null(), ffi::MS_BIND | ffi::MS_REC, null()));
    let r = mount(null(), sys, null(),
        ffi::MS_REMOUNT | ffi::MS_BIND | ffi::MS_RDONLY | ffi::MS_NOSUID | ffi::MS_NODEV | ffi::MS_NOEXEC, null());
    ok(fd, Step::Proc, r);

    // Enter the new root and detach the host's whole mount tree.
    // SAFETY: "." is the stage tmpfs (the current directory).
    ok(fd, Step::PivotRoot, unsafe { ffi::pivot_root(c".".as_ptr(), c".".as_ptr()) });
    // SAFETY: path terminated.
    ok(fd, Step::DetachOldRoot, unsafe { ffi::umount2(c".".as_ptr(), ffi::MNT_DETACH) });
    // SAFETY: path terminated.
    ok(fd, Step::DetachOldRoot, unsafe { ffi::chdir(c"/".as_ptr()) });
    for (i, _) in p.binds.iter().enumerate() {
        // SAFETY: the descriptors were opened above; their mounts are bound now.
        unsafe { ffi::close(sources[i]) };
    }
    for d in devices {
        // SAFETY: as above.
        unsafe { ffi::close(d) };
    }
    let r = mount(null(), c"/", null(),
        ffi::MS_REMOUNT | ffi::MS_BIND | ffi::MS_RDONLY | ffi::MS_NOSUID | ffi::MS_NODEV | ffi::MS_NOEXEC, null());
    ok(fd, Step::ReadOnlyRoot, r);
    // SAFETY: the name is readable for its length.
    ok(fd, Step::Hostname, unsafe { ffi::sethostname(HOSTNAME.as_ptr().cast(), HOSTNAME.len()) });
    // SAFETY: path terminated.
    ok(fd, Step::WorkDir, unsafe { ffi::chdir(p.workdir.as_ptr()) });
    // A new session: no controlling terminal, so no terminal input can be injected.
    // SAFETY: no arguments.
    ok(fd, Step::Session, unsafe { ffi::setsid() });

    // Limits, inherited by every process of the sandbox. No core dumps.
    let zero = ffi::Rlimit { rlim_cur: 0, rlim_max: 0 };
    // SAFETY: zero is a valid struct rlimit.
    ok(fd, Step::ResourceLimits, unsafe { ffi::setrlimit(ffi::RLIMIT_CORE, &zero) });
    for (resource, value) in p.limits {
        if let Some(v) = value {
            let l = ffi::Rlimit { rlim_cur: v, rlim_max: v };
            // SAFETY: l is a valid struct rlimit.
            ok(fd, Step::ResourceLimits, unsafe { ffi::setrlimit(resource, &l) });
        }
    }
    close_others(fd, &[fd, p.output]);

    // Drop everything that could regain privilege, irreversibly.
    prctl(fd, Step::NoNewPrivs, ffi::PR_SET_NO_NEW_PRIVS, 1);
    for cap in 0..CAP_LIMIT {
        // SAFETY: prctl with integer arguments only.
        if unsafe { ffi::prctl(ffi::PR_CAPBSET_DROP, cap, 0, 0, 0) } != 0 {
            if cap > 0 && ffi::errno() == ffi::EINVAL {
                break; // past the kernel's last capability
            }
            fail(fd, Step::BoundingSet);
        }
    }
    // SAFETY: prctl with integer arguments only.
    ok(fd, Step::Ambient, unsafe { ffi::prctl(ffi::PR_CAP_AMBIENT, ffi::PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0) });
    let bits = ffi::SECBIT_NOROOT
        | ffi::SECBIT_NOROOT_LOCKED
        | ffi::SECBIT_NO_SETUID_FIXUP
        | ffi::SECBIT_NO_SETUID_FIXUP_LOCKED
        | ffi::SECBIT_KEEP_CAPS_LOCKED
        | ffi::SECBIT_NO_CAP_AMBIENT_RAISE
        | ffi::SECBIT_NO_CAP_AMBIENT_RAISE_LOCKED;
    prctl(fd, Step::SecureBits, ffi::PR_SET_SECUREBITS, bits);
    let mut header = ffi::CapHeader { version: ffi::SLOP_CAPABILITY_VERSION_3, pid: 0 };
    let none = [ffi::CapData::default(); ffi::SLOP_CAPABILITY_U32S];
    // SAFETY: a version 3 header and two zeroed data elements.
    ok(fd, Step::Capabilities, unsafe { ffi::capset(&mut header, none.as_ptr()) });
    prctl(fd, Step::Dumpable, ffi::PR_SET_DUMPABLE, 0);

    // SAFETY: fork in a single-threaded process.
    let script = unsafe { ffi::fork() };
    ok(fd, Step::Fork, script);
    if script == 0 {
        exec_script(p, fd);
    }
    // SAFETY: this process no longer needs the output descriptor.
    unsafe { ffi::close(p.output) };
    let mut status = 0;
    loop {
        // SAFETY: as PID 1 of the namespace it reaps every orphan; status is writable.
        let r = unsafe { ffi::waitpid(-1, &mut status, 0) };
        if r == script {
            break;
        }
        if r < 0 && ffi::errno() != ffi::EINTR {
            fail(fd, Step::Wait);
        }
    }
    report(fd, REPORT_STATUS, Step::Wait, status);
    // Exiting as PID 1 makes the kernel kill every process left in the namespace.
    // SAFETY: ends this process.
    unsafe { ffi::_exit(0) }
}

/// The script's process: standard descriptors, then exec.
fn exec_script(p: &Prepared, fd: i32) -> ! {
    // Fresh duplicates (without close-on-exec) of the output as 1 and 2.
    let (first, second) = if p.output == 2 { (1, 2) } else { (2, 1) };
    // SAFETY: duplicates descriptors of this process.
    ok(fd, Step::Stdio, unsafe { ffi::dup2(p.output, first) });
    // SAFETY: as above.
    ok(fd, Step::Stdio, unsafe { ffi::dup2(first, second) });
    // SAFETY: path terminated; read-only.
    let null_fd = unsafe { ffi::openat(AT_FDCWD, c"/dev/null".as_ptr(), O_RDONLY) };
    ok(fd, Step::Stdio, null_fd);
    if null_fd != 0 {
        // SAFETY: as above.
        ok(fd, Step::Stdio, unsafe { ffi::dup2(null_fd, 0) });
        // SAFETY: null_fd was opened above.
        unsafe { ffi::close(null_fd) };
    }
    close_others(fd, &[fd, -1]);
    // SAFETY: program, argv and env are NUL-terminated and argv/env end in NULL.
    unsafe { ffi::execve(p.program.as_ptr(), p.argv.as_ptr(), p.env.as_ptr()) };
    fail(fd, Step::Exec)
}
