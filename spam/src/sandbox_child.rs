//! The sandbox's own side (D-112): everything that runs in the child created by
//! `sandbox::run`, which is PID 1 of a new PID namespace inside a new user namespace.
//! It builds the root, locks itself down, starts the script, copies the script's
//! output into the caller's output and reports the script's status.
//!
//! Every string the child needs is prepared by the parent in `Prepared`; the child
//! allocates only for the overlap check (the ancestor lists, mountinfo of at most
//! 1 MiB and the in-filesystem paths), before the script starts. Each step is
//! checked; on failure it reports the step and errno to the parent and exits, before
//! the script runs.

use crate::sandbox::{
    Error, Identity, Spec, Step, BUILD_GID, BUILD_UID, MESSAGE, REPORT_LOST, REPORT_OUTPUT, REPORT_SETUP, REPORT_STATUS,
    TMPFS_MAGIC,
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

const SIGKILL: u64 = 9;
const ESRCH: i32 = 3;
const ECHILD: i32 = 10;
const EIO: i32 = 5;
const EFBIG: i32 = 27;
const EOPNOTSUPP: i32 = 95;
const ESTALE: i32 = 116;
const POLLOUT: i16 = 4;
const AT_FDCWD: i32 = ffi::AT_FDCWD;
const S_IFCHR: u32 = 0o020000;
/// statfs(2) f_flags bits.
const ST_RDONLY: i64 = 1;
const ST_NODEV: i64 = 4;
const ST_NOEXEC: i64 = 8;
const CAP_LIMIT: u64 = 64;
/// ioctl(2) request: how many bytes a pipe holds.
const FIONREAD: core::ffi::c_ulong = 0x541B;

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
    /// The input that is the base system's /bin and the device and inode
    /// `sandbox::check_base_bin` checked.
    base_bin: Option<(usize, (u64, u64))>,
}

fn c(s: &str) -> Result<CString, Error> {
    CString::new(s).map_err(|_| Error::Invalid("NUL in a string"))
}

impl Prepared {
    pub(crate) fn new(spec: &Spec, id: Identity, base_bin: Option<(usize, (u64, u64))>) -> Result<Self, Error> {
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
            // Only the fixed build ID exists inside, mapped to the caller's own IDs.
            uid_map: c(&alloc::format!("{} {} 1\n", BUILD_UID, id.uid))?,
            gid_map: c(&alloc::format!("{} {} 1\n", BUILD_GID, id.gid))?,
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
            base_bin,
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

/// Every signal back to its default action and an empty signal mask, so neither the
/// sandbox's init (which must see SIGCHLD to wait) nor the script depends on the
/// caller's signal state (an ignored signal stays ignored across execve).
fn reset_signals(fd: i32) {
    let default = ffi::SigAction::default();
    for signal in 1..=64 {
        if signal == 9 || signal == 19 {
            continue; // SIGKILL and SIGSTOP cannot be changed
        }
        // SAFETY: sets SIG_DFL with an empty mask and no flags.
        ok(fd, Step::Signals, unsafe { ffi::sigaction(signal, &default, core::ptr::null_mut()) });
    }
    let empty = ffi::SigSet { bits: 0 };
    // SAFETY: sets an empty mask; no old mask is read.
    ok(fd, Step::Signals, unsafe { ffi::sigprocmask(ffi::SIG_SETMASK, &empty, core::ptr::null_mut()) });
}

/// A close-on-exec duplicate of `old` numbered 3 or above (0-2 are replaced later).
fn above_stdio(fd: i32, old: i32) -> i32 {
    // SAFETY: duplicates a descriptor of this process.
    let new = unsafe { ffi::fcntl(old, ffi::F_DUPFD_CLOEXEC, 3) };
    ok(fd, Step::InitStdio, new);
    new
}

/// The (device, inode) of a directory and of each of its ancestors up to the root,
/// found through "..", so an input and the build area that name the same tree
/// through different host paths (a bind mount) are recognised.
fn lineage(fd: i32, start: i32) -> Vec<(u64, u64)> {
    let mut out = Vec::new();
    // SAFETY: duplicates the descriptor so the walk can close its own copies.
    let mut dir = unsafe { ffi::fcntl(start, ffi::F_DUPFD_CLOEXEC, 3) };
    ok(fd, Step::Overlap, dir);
    for _ in 0..4096 {
        let st = fstat(fd, Step::Overlap, dir);
        if out.last() == Some(&(st.st_dev, st.st_ino)) {
            break; // ".." of the root is the root
        }
        out.push((st.st_dev, st.st_ino));
        // SAFETY: dir is open; ".." is opened as a path descriptor only.
        let up = unsafe { ffi::openat(dir, c"..".as_ptr(), ffi::O_PATH | ffi::O_DIRECTORY | ffi::O_CLOEXEC) };
        // SAFETY: dir was opened above and is replaced.
        unsafe { ffi::close(dir) };
        ok(fd, Step::Overlap, up);
        dir = up;
    }
    // SAFETY: the last descriptor of the walk.
    unsafe { ffi::close(dir) };
    out
}

/// A small /proc file, read completely (at most `max` bytes, else EFBIG).
fn read_small(fd: i32, path: &CStr, max: usize) -> Vec<u8> {
    // SAFETY: path terminated; read-only.
    let f = unsafe { ffi::openat(AT_FDCWD, path.as_ptr(), ffi::O_CLOEXEC) };
    ok(fd, Step::Overlap, f);
    let mut out = Vec::new();
    let mut chunk = [0u8; 4096];
    loop {
        // SAFETY: chunk is writable for its length.
        let n = unsafe { ffi::read(f, chunk.as_mut_ptr().cast(), chunk.len()) };
        if n < 0 {
            fail(fd, Step::Overlap);
        }
        if n == 0 {
            break;
        }
        if out.len() + n as usize > max {
            fail_with(fd, Step::Overlap, EFBIG);
        }
        out.extend_from_slice(&chunk[..n as usize]);
    }
    // SAFETY: f was opened above.
    unsafe { ffi::close(f) };
    out
}

/// The filesystem (device) of an opened directory and its path inside it, from its
/// mount's entry in mountinfo (found by the mount id in fdinfo) and its path in this
/// mount namespace. Anything unexpected (a malformed or ambiguous mountinfo, a
/// deleted or unreachable directory) refuses the build (EINVAL); an overlay
/// filesystem, whose lower directories cannot be compared this way, is refused
/// (EOPNOTSUPP).
fn place(fd: i32, mountinfo: &[u8], dir: i32) -> ((u32, u32), String) {
    let digits = fd_path(dir);
    let info_path = {
        let mut p = [0u8; 40];
        let prefix = b"/proc/self/fdinfo/";
        p[..prefix.len()].copy_from_slice(prefix);
        let number = &digits[b"/proc/self/fd/".len()..];
        let len = number.iter().position(|b| *b == 0).unwrap_or(number.len());
        p[prefix.len()..prefix.len() + len].copy_from_slice(&number[..len]);
        p
    };
    let info_c = CStr::from_bytes_until_nul(&info_path).unwrap_or(c"/");
    let info = read_small(fd, info_c, 4096);
    let text = core::str::from_utf8(&info).unwrap_or("");
    let Some(id) = crate::sandbox_mounts::fdinfo_mount_id(text) else { fail_with(fd, Step::Overlap, ffi::EINVAL) };
    let all = core::str::from_utf8(mountinfo).unwrap_or("");
    let Some(mount) = crate::sandbox_mounts::find(all, id) else { fail_with(fd, Step::Overlap, ffi::EINVAL) };
    if mount.fstype == "overlay" {
        fail_with(fd, Step::Overlap, EOPNOTSUPP);
    }
    let mut target = [0u8; 4097];
    // SAFETY: the link path is terminated; target is writable for 4096 bytes.
    let n = unsafe { ffi::readlinkat(AT_FDCWD, digits.as_ptr().cast(), target.as_mut_ptr().cast(), 4096) };
    if n <= 0 || n >= 4096 {
        fail_with(fd, Step::Overlap, ffi::EINVAL);
    }
    let path = core::str::from_utf8(&target[..n as usize]).unwrap_or("");
    if path.ends_with(" (deleted)") {
        fail_with(fd, Step::Overlap, ffi::EINVAL);
    }
    match crate::sandbox_mounts::filesystem_path(&mount, path) {
        Some(inside) => (mount.dev, inside),
        None => fail_with(fd, Step::Overlap, ffi::EINVAL),
    }
}

/// The child's whole life; never returns.
pub(crate) fn main(p: &Prepared, report_fd: i32, life: i32) -> ! {
    let fd = report_fd;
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
    reset_signals(fd);
    // The report pipe and the caller's output move above 0-2, which become the
    // sandbox's /dev/null once it exists.
    let fd = above_stdio(fd, fd);
    let output = above_stdio(fd, p.output);

    // Identity inside the user namespace: only the build ID exists there, standing for
    // the caller's own IDs.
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
            if st.st_uid != unsafe { ffi::getuid() } || st.st_mode & 0o7777 != 0o700 {
                fail_with(fd, step, ffi::EPERM);
            }
            if locked(fd, step, sources[i]) & ffi::MS_RDONLY != 0 {
                fail_with(fd, step, ffi::EROFS);
            }
        }
    }
    // The base system's /bin opened here must be the directory the caller checked
    // (a caller-owned ancestor could have been renamed in between).
    if let Some((i, (dev, ino))) = p.base_bin {
        let st = fstat(fd, Step::BaseBin, sources[i]);
        if st.st_dev != dev || st.st_ino != ino {
            fail_with(fd, Step::BaseBin, ESTALE);
        }
    }
    // The build area must not be an input, lie inside one or contain one, by any
    // path. Two independent checks: device and inode along each tree's ancestors
    // (walked through "..", which crosses directories inside one mount and nested
    // btrfs-style subvolumes), and each directory's path inside its filesystem from
    // mountinfo (which sees through a bind mount of a subdirectory, where ".." of the
    // mount's root leads to the mount point instead of the real parent).
    let build_index = p.binds.len() - 1;
    let build_line = lineage(fd, sources[build_index]);
    let mountinfo = read_small(fd, c"/proc/self/mountinfo", crate::sandbox_mounts::MAX_MOUNTINFO);
    let build_place = place(fd, &mountinfo, sources[build_index]);
    for &input in sources.iter().take(build_index) {
        let input_line = lineage(fd, input);
        if build_line.contains(&input_line[0]) || input_line.contains(&build_line[0]) {
            fail_with(fd, Step::Overlap, ffi::EEXIST);
        }
        let input_place = place(fd, &mountinfo, input);
        if input_place.0 == build_place.0 && crate::sandbox_mounts::nested(&input_place.1, &build_place.1) {
            fail_with(fd, Step::Overlap, ffi::EEXIST);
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
    // The init's own 0-2 (the caller's, possibly a terminal) become /dev/null.
    // SAFETY: path terminated; read-write.
    let null_fd = unsafe { ffi::openat(AT_FDCWD, c"/dev/null".as_ptr(), ffi::O_RDWR) };
    ok(fd, Step::InitStdio, null_fd);
    for target in 0..3 {
        if null_fd != target {
            // SAFETY: duplicates a descriptor of this process.
            ok(fd, Step::InitStdio, unsafe { ffi::dup2(null_fd, target) });
        }
    }
    if null_fd > 2 {
        // SAFETY: null_fd was opened above.
        unsafe { ffi::close(null_fd) };
    }
    // SAFETY: the name is readable for its length.
    ok(fd, Step::Hostname, unsafe { ffi::sethostname(HOSTNAME.as_ptr().cast(), HOSTNAME.len()) });
    // SAFETY: path terminated.
    ok(fd, Step::WorkDir, unsafe { ffi::chdir(p.workdir.as_ptr()) });
    // A new session: no controlling terminal, so no terminal input can be injected.
    // SAFETY: no arguments.
    ok(fd, Step::Session, unsafe { ffi::setsid() });

    // No core dumps anywhere. The specification's limits are set in the script's own
    // process only (exec_script): this process must always be able to copy output
    // and reap, and it only ever copies bytes and reaps (D-112).
    let zero = ffi::Rlimit { rlim_cur: 0, rlim_max: 0 };
    // SAFETY: zero is a valid struct rlimit.
    ok(fd, Step::ResourceLimits, unsafe { ffi::setrlimit(ffi::RLIMIT_CORE, &zero) });
    close_others(fd, &[fd, output]);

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

    // The script writes into a pipe of the sandbox's own; this process copies it into
    // the caller's output, which the script never holds (so it cannot reopen, read,
    // truncate or chmod the caller's file through /proc/self/fd).
    let mut relay = [-1i32; 2];
    // SAFETY: the array has room for two descriptors.
    ok(fd, Step::Relay, unsafe { ffi::pipe2(relay.as_mut_ptr(), ffi::O_CLOEXEC) });
    // Only the read end is non-blocking (the script's end stays as a normal pipe).
    // Set before the fork: no setup step can fail once the script exists.
    // SAFETY: F_SETFL with O_NONBLOCK on our own pipe end.
    ok(fd, Step::Relay, unsafe { ffi::fcntl(relay[0], ffi::F_SETFL, ffi::O_NONBLOCK) });
    // SAFETY: fork in a single-threaded process.
    let script = unsafe { ffi::fork() };
    ok(fd, Step::Fork, script);
    if script == 0 {
        exec_script(p, fd, relay[1]);
    }
    // From here on the init reports no setup failure: the script may be running. (The
    // script's own process reports its steps before its exec, when nothing of the
    // script has run yet.)
    // SAFETY: the script holds the write end now.
    unsafe { ffi::close(relay[1]) };
    let status = relay_and_wait(fd, script, relay[0], output);
    report(fd, REPORT_STATUS, Step::Wait, status);
    // Exiting as PID 1 makes the kernel kill every process left in the namespace
    // (any still dying from `end_descendants`).
    // SAFETY: ends this process.
    unsafe { ffi::_exit(0) }
}

/// Ends the sandbox because the script's output could not be written (errno): the
/// report says so and this process exits, so the kernel kills the script and
/// everything else in the namespace at once (D-112).
fn output_failed(fd: i32, errno: i32) -> ! {
    report(fd, REPORT_OUTPUT, Step::Relay, errno);
    // SAFETY: ends this process; the namespace goes with it.
    unsafe { ffi::_exit(127) }
}

/// The init's loop until the script has ended: one poll over the script's pipe and
/// the caller's output, at most 100 ms, with every finished process reaped on each
/// round (this is the namespace's PID 1), so a stalled output never stops reaping.
/// The output is written only when poll reports it writable and at most 4,096 bytes
/// at a time (a blocking pipe then takes the whole chunk; EAGAIN from a non-blocking
/// one waits for the next round). Any other write error ends the sandbox
/// (`output_failed`): output is never dropped silently. Once the script has ended,
/// every other process of the namespace is killed (`end_descendants`) and only what
/// the pipe holds at that moment is still copied, so neither a process that keeps
/// writing or cannot be ended nor a pipe that never reports end of file holds up the
/// result; then the script's wait status is returned. The caller's time limit bounds
/// every wait, the copy into a stalled output included.
fn relay_and_wait(fd: i32, script: i32, from: i32, to: i32) -> i32 {
    let mut buffer = [0u8; 4096];
    let (mut start, mut end) = (0usize, 0usize);
    let mut open = true;
    let mut status: Option<i32> = None;
    // Set when the script has ended: the bytes of the pipe still to copy.
    let mut left: Option<usize> = None;
    loop {
        loop {
            let mut st = 0;
            // SAFETY: reaps any child without blocking; st is writable.
            let r = unsafe { ffi::waitpid(-1, &mut st, 1 /* WNOHANG */) };
            if r == script {
                status = Some(st);
            } else if r > 0 {
                continue; // an orphan
            } else if r < 0 {
                let e = ffi::errno();
                if e == ffi::EINTR {
                    continue;
                }
                if e != ECHILD {
                    lost(fd, e);
                }
            }
            if r <= 0 {
                break;
            }
        }
        if status.is_some() && left.is_none() {
            left = Some(if open { end_descendants(fd, from) } else { 0 });
        }
        let want = left.map_or(buffer.len(), |l| l.min(buffer.len()));
        if start == end && open && want > 0 {
            // SAFETY: buffer is writable for `want` bytes; `from` is non-blocking.
            let n = unsafe { ffi::read(from, buffer.as_mut_ptr().cast(), want) };
            if n > 0 {
                start = 0;
                end = n as usize;
                left = left.map(|l| l - end);
            } else if n == 0 || (ffi::errno() != ffi::EAGAIN && ffi::errno() != ffi::EINTR) {
                open = false; // end of file, or a pipe that cannot be read any more
            } else if left.is_some() && ffi::errno() == ffi::EAGAIN {
                left = Some(0); // nothing more arrives for the init to take
            }
        }
        if start == end {
            if let (Some(st), Some(l)) = (status, left) {
                if l == 0 || !open {
                    // The script has ended and what the pipe held then is copied.
                    return st;
                }
            }
        }
        let mut pfd = if start < end {
            ffi::Pollfd { fd: to, events: POLLOUT, revents: 0 }
        } else {
            ffi::Pollfd { fd: if open { from } else { -1 }, events: ffi::POLLIN, revents: 0 }
        };
        // SAFETY: one pollfd (a negative fd is ignored, making this a 100 ms wait).
        let ready = unsafe { ffi::poll(&mut pfd, 1, 100) };
        if ready > 0 && start < end {
            let chunk = (end - start).min(4096);
            // SAFETY: the slice is readable for `chunk` bytes.
            let w = unsafe { ffi::write(to, buffer[start..].as_ptr().cast(), chunk) };
            if w > 0 {
                start += w as usize;
            } else {
                let e = if w == 0 { EIO } else { ffi::errno() };
                if e != ffi::EAGAIN && e != ffi::EINTR {
                    output_failed(fd, e);
                }
            }
        }
    }
}

/// Ends every process left in the namespace once the script has ended, the way the
/// time limit does (D-112): SIGKILL at once, no grace period. `kill(-1)` from the
/// namespace's PID 1 reaches every other process of the namespace and nothing
/// outside it. Returns how many bytes the pipe holds now: only those are still
/// copied, whatever a process that is still dying writes after this point. A failure
/// is reported as lost and ends the sandbox, like a failed wait.
fn end_descendants(fd: i32, from: i32) -> usize {
    // SAFETY: a signal to every process of this PID namespace except this one.
    if unsafe { ffi::kill(-1, SIGKILL as i32) } != 0 && ffi::errno() != ESRCH {
        lost(fd, ffi::errno());
    }
    let mut held: i32 = 0;
    // SAFETY: FIONREAD writes one int, which `held` is.
    if unsafe { ffi::ioctl(from, FIONREAD, (&raw mut held).cast()) } != 0 {
        lost(fd, ffi::errno());
    }
    usize::try_from(held).unwrap_or(0)
}

/// Ends the sandbox after a failure of the init's own wait or cleanup (errno): the
/// parent concludes `Lost` from the report, and the kernel kills what is left.
fn lost(fd: i32, errno: i32) -> ! {
    report(fd, REPORT_LOST, Step::Wait, errno);
    // SAFETY: ends this process; the namespace goes with it.
    unsafe { ffi::_exit(127) }
}

// Linux x86_64 seccomp_data and classic BPF (D-112). No allocation after fork.
fn filter_script(fd: i32) {
    #[repr(C)]
    #[derive(Clone, Copy)]
    struct Insn { code: u16, yes: u8, no: u8, k: u32 }
    #[repr(C)]
    struct Program { len: u16, filter: *const Insn }
    const fn op(code: u16, yes: u8, no: u8, k: u32) -> Insn {
        Insn { code, yes, no, k }
    }
    const DENY: Insn = op(6, 0, 0, 0x50000 | ffi::EPERM as u32);
    const ALLOW: Insn = op(6, 0, 0, 0x7fff0000);
    const BLOCK: &[u32] = &[
        101, 310, 311, 438, // ptrace, process_vm_readv/writev, pidfd_getfd
        155, 161, 165, 166, 272, 308, // pivot_root, chroot, mount, umount2, unshare, setns
        428, 429, 430, 431, 432, 433, 442, // new mount API through mount_setattr
        298, 321, 323, 425, 426, 427, // perf_event_open, bpf, userfaultfd, io_uring
        248, 249, 250, // add_key, request_key, keyctl
    ];
    const HEAD: &[Insn] = &[
        op(0x20, 0, 0, 4), // LD W ABS arch
        op(0x15, 1, 0, 0xc000003e), // JEQ AUDIT_ARCH_X86_64
        DENY,
        op(0x20, 0, 0, 0), // nr
        op(0x35, 0, 1, 0x40000000), // JGE x32 bit
        DENY,
        op(0x15, 0, 1, 435), // clone3: flags behind pointer; let libc retry clone
        op(6, 0, 0, 0x50000 | 38), // ENOSYS
        op(0x15, 0, 4, 56), // clone
        op(0x20, 0, 0, 16), // low word of args[0]
        op(0x45, 0, 1, 0x7e020000), // JSET CLONE_NEW{CGROUP,UTS,IPC,USER,PID,NET,NS}
        DENY,
        ALLOW,
    ];
    let mut code = [ALLOW; HEAD.len() + 2 * BLOCK.len() + 1];
    code[..HEAD.len()].copy_from_slice(HEAD);
    for (pair, nr) in code[HEAD.len()..].as_chunks_mut::<2>().0.iter_mut().zip(BLOCK) {
        pair[0] = op(0x15, 0, 1, *nr);
        pair[1] = DENY;
    }
    let program = Program { len: code.len() as u16, filter: code.as_ptr() };
    // SAFETY: PR_SET_SECCOMP, SECCOMP_MODE_FILTER; both arrays live until return.
    ok(fd, Step::Seccomp, unsafe { ffi::prctl(22, 2, &program as *const Program as u64, 0, 0) });
}

/// The script's process: standard descriptors, limits, filter, then exec.
/// Its stdout and stderr are the relay pipe, stdin the sandbox's /dev/null.
fn exec_script(p: &Prepared, fd: i32, relay: i32) -> ! {
    // SAFETY: duplicates descriptors of this process (relay is 3 or above).
    ok(fd, Step::Stdio, unsafe { ffi::dup2(relay, 1) });
    // SAFETY: as above.
    ok(fd, Step::Stdio, unsafe { ffi::dup2(relay, 2) });
    close_others(fd, &[fd, -1]);
    // The specification's limits bind the script and everything it starts, not the
    // init. RLIMIT_NPROC still counts every process of the sandbox's user namespace.
    for (resource, value) in p.limits {
        if let Some(v) = value {
            let l = ffi::Rlimit { rlim_cur: v, rlim_max: v };
            // SAFETY: l is a valid struct rlimit.
            ok(fd, Step::ResourceLimits, unsafe { ffi::setrlimit(resource, &l) });
        }
    }
    filter_script(fd);
    // SAFETY: program, argv and env are NUL-terminated and argv/env end in NULL.
    unsafe { ffi::execve(p.program.as_ptr(), p.argv.as_ptr(), p.env.as_ptr()) };
    fail(fd, Step::Exec)
}
