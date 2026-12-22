//! Declarations of the C sloplibc functions Rust code uses (D-065).
//!
//! Written by hand from `sloplibc/include/`; keep each one identical to its header.
//! The POSIX-style functions return -1 and set `errno`; read it with [`errno()`].

#![allow(non_camel_case_types)]

pub type c_char = i8;
pub type c_int = i32;
pub type c_uint = u32;
pub type c_ulong = u64;
pub type pid_t = i32;
pub type size_t = usize;
pub type ssize_t = isize;
pub type off_t = i64;
pub type pthread_key_t = c_uint;
pub type pthread_t = c_ulong;

#[repr(C)]
pub struct pthread_attr_t {
    pub stack_size: size_t,
    pub guard_size: size_t,
    pub detach_state: c_int,
    pub stack_addr: *mut c_void,
}

pub const PTHREAD_CREATE_JOINABLE: c_int = 0;
pub const PTHREAD_CREATE_DETACHED: c_int = 1;
pub const PTHREAD_STACK_MIN: size_t = 16384;
pub use core::ffi::c_void;

/// `errno.h`: the values Rust code tests for. x86_64 Linux numbers (D-006).
pub const EINTR: c_int = 4;
pub const EIO: c_int = 5;
pub const EBADF: c_int = 9;
pub const ENOMEM: c_int = 12;
pub const EINVAL: c_int = 22;
pub const ENODATA: c_int = 61;
pub const EBADMSG: c_int = 74;
pub const EOPNOTSUPP: c_int = 95;

// fcntl.h: x86_64 Linux values, kept identical to the C declarations.
pub const O_WRONLY: c_int = 1;
pub const O_CREAT: c_int = 0o100;
pub const O_EXCL: c_int = 0o200;
pub const O_DIRECTORY: c_int = 0o200000;
pub const O_TMPFILE: c_int = 0o20000000 | O_DIRECTORY;
pub const AT_SYMLINK_FOLLOW: c_int = 0x400;
pub const AT_EMPTY_PATH: c_int = 0x1000;
pub const O_NOFOLLOW: c_int = 0o400000;
pub const O_CLOEXEC: c_int = 0o2000000;
pub const O_PATH: c_int = 0o10000000;
pub const AT_FDCWD: c_int = -100;
pub const AT_SYMLINK_NOFOLLOW: c_int = 0x100;
/// `unlinkat` flag: remove a directory (fcntl.h).
pub const AT_REMOVEDIR: c_int = 0x200;

pub const ENOENT: c_int = 2;
pub const EEXIST: c_int = 17;
pub const EAGAIN: c_int = 11;
pub const O_RDWR: c_int = 2;
pub const O_NONBLOCK: c_int = 0o4000;
pub const O_ACCMODE: c_int = 0o3;
pub const F_GETFL: c_int = 3;
/// `sys/mman.h`: memfd_create flag.
pub const MFD_CLOEXEC: c_uint = 0x0001;
/// `sys/ioctl.h`: x86_64 Linux tty request and its structure.
pub const TIOCGWINSZ: c_ulong = 0x5413;
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct Winsize {
    pub ws_row: u16,
    pub ws_col: u16,
    pub ws_xpixel: u16,
    pub ws_ypixel: u16,
}
pub const S_IFMT: c_uint = 0o170000;
pub const S_IFREG: c_uint = 0o100000;
pub const S_IFDIR: c_uint = 0o040000;
pub const S_IFLNK: c_uint = 0o120000;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Timespec {
    pub tv_sec: i64,
    pub tv_nsec: i64,
}
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Stat {
    pub st_dev: u64,
    pub st_ino: u64,
    pub st_nlink: u64,
    pub st_mode: u32,
    pub st_uid: u32,
    pub st_gid: u32,
    pub slop_pad0: u32,
    pub st_rdev: u64,
    pub st_size: i64,
    pub st_blksize: i64,
    pub st_blocks: i64,
    pub st_atim: Timespec,
    pub st_mtim: Timespec,
    pub st_ctim: Timespec,
    pub slop_reserved: [i64; 3],
}
#[repr(C)]
pub struct Dirent {
    pub d_ino: u64,
    pub d_off: i64,
    pub d_reclen: u16,
    pub d_type: u8,
    pub d_name: [c_char; 256],
}
#[repr(C)]
pub struct DIR {
    _private: [u8; 0],
}

/// `sched.h`: namespace flags (D-112).
pub const CLONE_NEWNS: c_int = 0x0002_0000;
pub const CLONE_NEWCGROUP: c_int = 0x0200_0000;
pub const CLONE_NEWUTS: c_int = 0x0400_0000;
pub const CLONE_NEWIPC: c_int = 0x0800_0000;
pub const CLONE_NEWUSER: c_int = 0x1000_0000;
pub const CLONE_NEWPID: c_int = 0x2000_0000;
pub const CLONE_NEWNET: c_int = 0x4000_0000;
pub const EUSERS: c_int = 87;
pub const EPERM: c_int = 1;
pub const ENOTDIR: c_int = 20;
pub const EROFS: c_int = 30;

/// `sys/mount.h`
pub const MS_RDONLY: c_ulong = 1;
pub const MS_NOSUID: c_ulong = 2;
pub const MS_NODEV: c_ulong = 4;
pub const MS_NOEXEC: c_ulong = 8;
pub const MS_REMOUNT: c_ulong = 32;
pub const MS_BIND: c_ulong = 4096;
pub const MS_MOVE: c_ulong = 8192;
pub const MS_REC: c_ulong = 16384;
pub const MS_PRIVATE: c_ulong = 1 << 18;
pub const MNT_DETACH: c_int = 2;

/// `sys/statfs.h`: x86_64 `struct statfs` (120 bytes).
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Statfs {
    pub f_type: i64,
    pub f_bsize: i64,
    pub f_blocks: u64,
    pub f_bfree: u64,
    pub f_bavail: u64,
    pub f_files: u64,
    pub f_ffree: u64,
    pub f_fsid: [c_int; 2],
    pub f_namelen: i64,
    pub f_frsize: i64,
    pub f_flags: i64,
    pub f_spare: [i64; 4],
}

/// `poll.h`
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Pollfd {
    pub fd: c_int,
    pub events: i16,
    pub revents: i16,
}
pub const POLLIN: i16 = 0x001;
pub const POLLHUP: i16 = 0x010;

/// `fcntl.h`
pub const F_GETFD: c_int = 1;
pub const F_SETFL: c_int = 4;
pub const F_DUPFD_CLOEXEC: c_int = 1030;
pub const S_IFIFO: c_uint = 0o010000;

/// `signal.h`: the C `struct sigaction` and `sigset_t`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct SigSet {
    pub bits: u64,
}
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct SigAction {
    /// 0 = SIG_DFL, 1 = SIG_IGN, otherwise an extern C handler (signature per SA_SIGINFO).
    pub sa_handler: usize,
    pub sa_mask: SigSet,
    pub sa_flags: c_int,
}
pub const SIG_DFL: usize = 0;
pub const SIG_IGN: usize = 1;
pub const SA_SIGINFO: c_int = 4;
pub const SA_ONSTACK: c_int = 0x08000000;
pub const SA_RESTART: c_int = 0x10000000;
pub const SS_DISABLE: c_int = 2;
pub const SIGSTKSZ: usize = 65536;
pub const SIGSEGV: c_int = 11;
pub const SIGBUS: c_int = 7;

#[repr(C)]
pub struct SignalStack {
    pub ss_sp: *mut c_void,
    pub ss_flags: c_int,
    pub ss_size: size_t,
}

/// Fault signal view only: si_addr overlaps other payloads for non-faults.
#[repr(C)]
pub struct SigInfo {
    pub si_signo: c_int,
    pub si_errno: c_int,
    pub si_code: c_int,
    pub si_addr: *mut c_void,
    reserved: [u8; 104],
}

#[repr(C)]
pub struct Iovec {
    pub iov_base: *mut c_void,
    pub iov_len: size_t,
}
pub const SIG_SETMASK: c_int = 2;
pub const SIGCHLD: c_int = 17;
pub const SA_NOCLDWAIT: c_int = 2;
/// `sys/ioctl.h`
pub const TIOCSCTTY: core::ffi::c_ulong = 0x540E;

/// `sys/prctl.h` (D-112).
pub const PR_SET_PDEATHSIG: c_int = 1;
pub const PR_GET_DUMPABLE: c_int = 3;
pub const PR_SET_DUMPABLE: c_int = 4;
pub const PR_CAPBSET_DROP: c_int = 24;
pub const PR_SET_SECUREBITS: c_int = 28;
pub const PR_SET_NO_NEW_PRIVS: c_int = 38;
pub const PR_GET_NO_NEW_PRIVS: c_int = 39;
pub const PR_CAP_AMBIENT: c_int = 47;
pub const PR_CAP_AMBIENT_CLEAR_ALL: c_ulong = 4;
pub const SECBIT_NOROOT: c_ulong = 1 << 0;
pub const SECBIT_NOROOT_LOCKED: c_ulong = 1 << 1;
pub const SECBIT_NO_SETUID_FIXUP: c_ulong = 1 << 2;
pub const SECBIT_NO_SETUID_FIXUP_LOCKED: c_ulong = 1 << 3;
pub const SECBIT_KEEP_CAPS_LOCKED: c_ulong = 1 << 5;
pub const SECBIT_NO_CAP_AMBIENT_RAISE: c_ulong = 1 << 6;
pub const SECBIT_NO_CAP_AMBIENT_RAISE_LOCKED: c_ulong = 1 << 7;

/// `sys/resource.h` (D-112).
pub const RLIMIT_CPU: c_int = 0;
pub const RLIMIT_FSIZE: c_int = 1;
pub const RLIMIT_CORE: c_int = 4;
pub const RLIMIT_NPROC: c_int = 6;
pub const RLIMIT_NOFILE: c_int = 7;
pub const RLIMIT_AS: c_int = 9;
pub const RLIM_INFINITY: u64 = !0;
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct Rlimit {
    pub rlim_cur: u64,
    pub rlim_max: u64,
}
/// `unistd.h`: close_range flags.
pub const CLOSE_RANGE_CLOEXEC: c_uint = 4;

/// `sys/capability.h` (D-112): version 3 header and its two data elements.
pub const SLOP_CAPABILITY_VERSION_3: c_uint = 0x2008_0522;
pub const SLOP_CAPABILITY_U32S: usize = 2;
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct CapHeader {
    pub version: c_uint,
    pub pid: c_int,
}
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct CapData {
    pub effective: c_uint,
    pub permitted: c_uint,
    pub inheritable: c_uint,
}

/// `slopcrypto.h`: the streaming SHA-256 context.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Sha256Ctx {
    pub state: [c_uint; 8],
    pub bit_length: u64,
    pub block: [u8; 64],
    pub used: size_t,
}

// sys/auxv.h and sys/mman.h (x86_64).
pub const AT_PAGESZ: c_ulong = 6;
pub const AT_MINSIGSTKSZ: c_ulong = 51;
pub const PROT_NONE: c_int = 0;
pub const PROT_READ: c_int = 1;
pub const PROT_WRITE: c_int = 2;
pub const MAP_PRIVATE: c_int = 2;
pub const MAP_ANONYMOUS: c_int = 0x20;
pub const MAP_FAILED: *mut c_void = usize::MAX as *mut c_void;

/// `time.h`: the wall clock.
pub const CLOCK_REALTIME: c_int = 0;
/// `sys/reboot.h`
pub const SLOP_REBOOT_POWER_OFF: c_uint = 0x4321_fedc;

extern "C" {
    /// `errno.h`: the calling thread's writable error slot.
    fn __errno_location() -> *mut c_int;
    /// `unistd.h`: the process environment, set up by the startup code.
    fn slop_environ() -> *const *const c_char;

    pub fn getauxval(key: c_ulong) -> c_ulong;
    pub fn mmap(
        addr: *mut c_void, length: size_t, prot: c_int, flags: c_int, fd: c_int, offset: off_t,
    ) -> *mut c_void;
    pub fn mprotect(addr: *mut c_void, length: size_t, prot: c_int) -> c_int;
    pub fn munmap(addr: *mut c_void, length: size_t) -> c_int;

    // pthread.h: return error numbers directly rather than setting errno.
    pub fn pthread_create(
        thread: *mut pthread_t,
        attr: *const pthread_attr_t,
        run: unsafe extern "C" fn(*mut c_void) -> *mut c_void,
        arg: *mut c_void,
    ) -> c_int;
    pub fn pthread_join(thread: pthread_t, result: *mut *mut c_void) -> c_int;
    pub fn pthread_detach(thread: pthread_t) -> c_int;
    pub fn pthread_self() -> pthread_t;
    pub fn pthread_equal(a: pthread_t, b: pthread_t) -> c_int;
    pub fn pthread_exit(result: *mut c_void) -> !;
    pub fn pthread_attr_init(attr: *mut pthread_attr_t) -> c_int;
    pub fn pthread_getattr_np(thread: pthread_t, attr: *mut pthread_attr_t) -> c_int;
    pub fn pthread_attr_getstack(
        attr: *const pthread_attr_t, base: *mut *mut c_void, size: *mut size_t,
    ) -> c_int;
    pub fn pthread_attr_destroy(attr: *mut pthread_attr_t) -> c_int;
    pub fn pthread_attr_setstacksize(attr: *mut pthread_attr_t, size: size_t) -> c_int;
    pub fn pthread_attr_getstacksize(attr: *const pthread_attr_t, size: *mut size_t) -> c_int;
    pub fn pthread_attr_setguardsize(attr: *mut pthread_attr_t, size: size_t) -> c_int;
    pub fn pthread_attr_getguardsize(attr: *const pthread_attr_t, size: *mut size_t) -> c_int;
    pub fn pthread_attr_setdetachstate(attr: *mut pthread_attr_t, state: c_int) -> c_int;
    pub fn pthread_attr_getdetachstate(attr: *const pthread_attr_t, state: *mut c_int) -> c_int;
    pub fn __cxa_thread_atexit_impl(
        run: unsafe extern "C" fn(*mut c_void), arg: *mut c_void, dso: *mut c_void,
    ) -> c_int;
    pub fn pthread_key_create(
        key: *mut pthread_key_t,
        destructor: Option<unsafe extern "C" fn(*mut c_void)>,
    ) -> c_int;
    pub fn pthread_key_delete(key: pthread_key_t) -> c_int;
    pub fn pthread_getspecific(key: pthread_key_t) -> *mut c_void;
    pub fn pthread_setspecific(key: pthread_key_t, value: *const c_void) -> c_int;

    // stdlib.h
    pub fn malloc(size: size_t) -> *mut c_void;
    pub fn posix_memalign(out: *mut *mut c_void, alignment: size_t, size: size_t) -> c_int;
    pub fn realloc(ptr: *mut c_void, size: size_t) -> *mut c_void;
    pub fn free(ptr: *mut c_void);
    pub fn exit(status: c_int) -> !;
    pub fn abort() -> !;

    // string.h
    pub fn strlen(s: *const c_char) -> size_t;

    // unistd.h
    pub fn read(fd: c_int, buf: *mut c_void, count: size_t) -> ssize_t;
    pub fn write(fd: c_int, buf: *const c_void, count: size_t) -> ssize_t;
    pub fn pread(fd: c_int, buf: *mut c_void, count: size_t, offset: off_t) -> ssize_t;
    pub fn pwrite(fd: c_int, buf: *const c_void, count: size_t, offset: off_t) -> ssize_t;
    pub fn readv(fd: c_int, vec: *const Iovec, count: c_int) -> ssize_t;
    pub fn writev(fd: c_int, vec: *const Iovec, count: c_int) -> ssize_t;
    pub fn preadv(fd: c_int, vec: *const Iovec, count: c_int, offset: off_t) -> ssize_t;
    pub fn pwritev(fd: c_int, vec: *const Iovec, count: c_int, offset: off_t) -> ssize_t;
    pub fn execvp(file: *const c_char, argv: *const *const c_char) -> c_int;
    pub fn realpath(path: *const c_char, resolved: *mut c_char) -> *mut c_char;
    pub fn close(fd: c_int) -> c_int;
    pub fn getpid() -> pid_t;
    pub fn kill(pid: pid_t, signal: c_int) -> c_int;
    pub fn fork() -> pid_t;
    pub fn execve(
        path: *const c_char,
        argv: *const *const c_char,
        env: *const *const c_char,
    ) -> c_int;
    pub fn waitpid(pid: pid_t, status: *mut c_int, options: c_int) -> pid_t;
    pub fn setuid(uid: c_uint) -> c_int;
    pub fn setgid(gid: c_uint) -> c_int;
    pub fn fchown(fd: c_int, uid: c_uint, gid: c_uint) -> c_int;
    pub fn _exit(status: c_int) -> !;

    // fcntl.h, sys/stat.h, unistd.h
    pub fn openat(dirfd: c_int, path: *const c_char, flags: c_int, ...) -> c_int;
    pub fn mkdirat(dirfd: c_int, path: *const c_char, mode: c_uint) -> c_int;
    pub fn symlinkat(target: *const c_char, dirfd: c_int, path: *const c_char) -> c_int;
    pub fn fchmod(fd: c_int, mode: c_uint) -> c_int;
    pub fn chmod(path: *const c_char, mode: c_uint) -> c_int;
    pub fn umask(mask: c_uint) -> c_uint;
    pub fn utimensat(dirfd: c_int, path: *const c_char, times: *const Timespec, flags: c_int) -> c_int;
    pub fn fsync(fd: c_int) -> c_int;
    pub fn fcntl(fd: c_int, cmd: c_int, ...) -> c_int;

    pub fn fstat(fd: c_int, st: *mut Stat) -> c_int;
    pub fn fstatat(fd: c_int, path: *const c_char, st: *mut Stat, flags: c_int) -> c_int;
    pub fn fgetxattr(fd: c_int, name: *const c_char, value: *mut c_void, size: size_t) -> ssize_t;
    pub fn readlinkat(fd: c_int, path: *const c_char, buf: *mut c_char, size: size_t) -> ssize_t;
    pub fn renameat(oldfd: c_int, old: *const c_char, newfd: c_int, new: *const c_char) -> c_int;
    pub fn linkat(oldfd: c_int, old: *const c_char, newfd: c_int, new: *const c_char, flags: c_int) -> c_int;
    pub fn unlinkat(fd: c_int, path: *const c_char, flags: c_int) -> c_int;
    pub fn flock(fd: c_int, operation: c_int) -> c_int;
    pub fn getuid() -> c_uint;
    pub fn getgid() -> c_uint;
    pub fn geteuid() -> c_uint;
    pub fn getegid() -> c_uint;
    pub fn getcwd(buffer: *mut c_char, size: size_t) -> *mut c_char;
    /// Read-only through this thread's next getenv or exit, even with writers.
    pub fn getenv(name: *const c_char) -> *mut c_char;
    pub fn setenv(name: *const c_char, value: *const c_char, overwrite: c_int) -> c_int;
    pub fn unsetenv(name: *const c_char) -> c_int;
    pub fn fdopendir(fd: c_int) -> *mut DIR;
    pub fn readdir(dir: *mut DIR) -> *mut Dirent;
    pub fn closedir(dir: *mut DIR) -> c_int;
    pub fn slop_getrandom(buffer: *mut c_void, length: size_t) -> c_int;

    // sys/mman.h
    pub fn memfd_create(name: *const c_char, flags: c_uint) -> c_int;

    // unistd.h and sys/ioctl.h (the third argument is a pointer, sys/ioctl.h)
    pub fn isatty(fd: c_int) -> c_int;
    pub fn ioctl(fd: c_int, request: c_ulong, arg: *mut c_void) -> c_int;

    // time.h (`clockid_t` is `int`, sys/types.h)
    pub fn clock_gettime(clock_id: c_int, tp: *mut Timespec) -> c_int;

    // slopcrypto.h (linked only by programs using slopcrypto)
    pub fn slop_sha256(data: *const c_void, length: size_t, out: *mut u8);
    pub fn slop_sha256_init(ctx: *mut Sha256Ctx);
    pub fn slop_sha256_update(ctx: *mut Sha256Ctx, data: *const c_void, length: size_t);
    pub fn slop_sha256_final(ctx: *mut Sha256Ctx, out: *mut u8);
    pub fn slop_ed25519_public_key(seed: *const u8, key: *mut u8);
    pub fn slop_ed25519_sign(
        seed: *const u8,
        message: *const c_void,
        length: size_t,
        signature: *mut u8,
    );
    pub fn slop_ed25519_verify(
        key: *const u8,
        message: *const c_void,
        length: size_t,
        signature: *const u8,
    ) -> c_int;
    pub fn slop_ecdsa_p256_sha256_verify(
        public_key: *const u8,
        message: *const c_void,
        length: size_t,
        signature: *const u8,
    ) -> c_int;
    pub fn slop_ecdsa_p384_sha384_verify(
        public_key: *const u8,
        message: *const c_void,
        length: size_t,
        signature: *const u8,
    ) -> c_int;
    pub fn slop_rsa_pkcs1_v15_verify(
        modulus: *const u8,
        modulus_length: size_t,
        exponent: *const u8,
        exponent_length: size_t,
        hash: c_int,
        message: *const c_void,
        length: size_t,
        signature: *const u8,
        signature_length: size_t,
    ) -> c_int;
    pub fn slop_rsa_pss_verify(
        modulus: *const u8,
        modulus_length: size_t,
        exponent: *const u8,
        exponent_length: size_t,
        hash: c_int,
        message: *const c_void,
        length: size_t,
        signature: *const u8,
        signature_length: size_t,
    ) -> c_int;

    // slopcrypto.h, for the TLS 1.3 protocol in sloptls (Stage 8 #13 part 4, D-117);
    // slop_sha256_init/update/final are declared above with the SPAM ones.
    pub fn slop_hmac_sha256(
        key: *const c_void,
        key_length: size_t,
        data: *const c_void,
        length: size_t,
        out: *mut u8,
    );
    pub fn slop_hkdf_sha256_extract(
        salt: *const c_void,
        salt_length: size_t,
        ikm: *const c_void,
        ikm_length: size_t,
        prk: *mut u8,
    ) -> c_int;
    pub fn slop_hkdf_sha256_expand(
        prk: *const u8,
        prk_length: size_t,
        info: *const c_void,
        info_length: size_t,
        out: *mut u8,
        out_length: size_t,
    ) -> c_int;
    pub fn slop_chacha20_poly1305_seal(
        key: *const u8,
        nonce: *const u8,
        aad: *const c_void,
        aad_length: size_t,
        plaintext: *const c_void,
        length: size_t,
        ciphertext: *mut u8,
        tag: *mut u8,
    ) -> c_int;
    pub fn slop_chacha20_poly1305_open(
        key: *const u8,
        nonce: *const u8,
        aad: *const c_void,
        aad_length: size_t,
        ciphertext: *const c_void,
        length: size_t,
        tag: *const u8,
        plaintext: *mut u8,
    ) -> c_int;
    pub fn slop_aes128_gcm_seal(
        key: *const u8,
        nonce: *const u8,
        aad: *const c_void,
        aad_length: size_t,
        plaintext: *const c_void,
        length: size_t,
        ciphertext: *mut u8,
        tag: *mut u8,
    ) -> c_int;
    pub fn slop_aes128_gcm_open(
        key: *const u8,
        nonce: *const u8,
        aad: *const c_void,
        aad_length: size_t,
        ciphertext: *const c_void,
        length: size_t,
        tag: *const u8,
        plaintext: *mut u8,
    ) -> c_int;
    pub fn slop_x25519(out: *mut u8, scalar: *const u8, point: *const u8) -> c_int;
    pub fn slop_x25519_public_key(public_key: *mut u8, scalar: *const u8) -> c_int;
    pub fn slop_p256_public_key(public_key: *mut u8, private_key: *const u8) -> c_int;
    pub fn slop_p256_ecdh(shared: *mut u8, private_key: *const u8, peer_public_key: *const u8) -> c_int;
    pub fn slop_constant_time_equal(left: *const c_void, right: *const c_void, length: size_t) -> c_int;
    pub fn slop_wipe(buffer: *mut c_void, length: size_t);

    // sched.h, sys/mount.h, unistd.h: namespaces and root changes (D-112)
    pub fn unshare(flags: c_int) -> c_int;
    pub fn slop_clone(flags: c_ulong) -> pid_t;
    pub fn pivot_root(new_root: *const c_char, put_old: *const c_char) -> c_int;
    pub fn chroot(path: *const c_char) -> c_int;
    pub fn sethostname(name: *const c_char, len: size_t) -> c_int;

    // Process, file system and descriptor calls used by the build sandbox (D-112).
    pub fn mount(
        source: *const c_char,
        target: *const c_char,
        filesystemtype: *const c_char,
        mountflags: c_ulong,
        data: *const c_void,
    ) -> c_int;
    pub fn umount2(target: *const c_char, flags: c_int) -> c_int;
    pub fn chdir(path: *const c_char) -> c_int;
    pub fn statfs(path: *const c_char, buf: *mut Statfs) -> c_int;
    pub fn fstatfs(fd: c_int, buf: *mut Statfs) -> c_int;
    pub fn pipe2(fds: *mut c_int, flags: c_int) -> c_int;
    pub fn poll(fds: *mut Pollfd, nfds: u64, timeout: c_int) -> c_int;
    pub fn dup2(oldfd: c_int, newfd: c_int) -> c_int;
    pub fn setsid() -> pid_t;
    pub fn getresuid(ruid: *mut c_uint, euid: *mut c_uint, suid: *mut c_uint) -> c_int;
    pub fn getresgid(rgid: *mut c_uint, egid: *mut c_uint, sgid: *mut c_uint) -> c_int;
    pub fn getgroups(size: c_int, list: *mut c_uint) -> c_int;
    pub fn sigaction(signum: c_int, act: *const SigAction, oldact: *mut SigAction) -> c_int;
    pub fn sigaltstack(stack: *const SignalStack, old: *mut SignalStack) -> c_int;
    pub fn raise(signal: c_int) -> c_int;
    pub fn sigprocmask(how: c_int, set: *const SigSet, oldset: *mut SigSet) -> c_int;
    pub fn nanosleep(req: *const Timespec, rem: *mut Timespec) -> c_int;
    pub fn setgroups(size: size_t, list: *const c_uint) -> c_int;
    pub fn setresuid(ruid: c_uint, euid: c_uint, suid: c_uint) -> c_int;
    pub fn mknod(path: *const c_char, mode: c_uint, dev: u64) -> c_int;

    // sys/resource.h, unistd.h (D-112)
    pub fn getrlimit(resource: c_int, limit: *mut Rlimit) -> c_int;
    pub fn setrlimit(resource: c_int, limit: *const Rlimit) -> c_int;
    pub fn close_range(first: c_uint, last: c_uint, flags: c_uint) -> c_int;

    // sys/prctl.h, sys/capability.h (D-112)
    pub fn prctl(option: c_int, arg2: c_ulong, arg3: c_ulong, arg4: c_ulong, arg5: c_ulong) -> c_int;
    pub fn capget(header: *mut CapHeader, data: *mut CapData) -> c_int;
    pub fn capset(header: *mut CapHeader, data: *const CapData) -> c_int;

    // sys/reboot.h
    pub fn slop_reboot(cmd: c_uint) -> c_int;
}

const _: () = assert!(core::mem::size_of::<Sha256Ctx>() == 112);
const _: () = assert!(core::mem::offset_of!(Sha256Ctx, bit_length) == 32);
const _: () = assert!(core::mem::offset_of!(Sha256Ctx, used) == 104);

/// The current value of `errno`.
pub fn errno() -> c_int {
    // SAFETY: startup initialized this thread's slot. Do not retain its address.
    unsafe { __errno_location().read() }
}

/// The process environment: `NAME=value` strings, NULL-terminated (may be null).
pub fn environ() -> *const *const c_char {
    // SAFETY: libc locks the pointer read. Users must exclude mutations
    // throughout any unsafe traversal of the returned array.
    unsafe { slop_environ() }
}

/// Set errno before APIs whose null return can also mean end-of-input.
/// # Safety
/// No concurrent access to this thread's error slot, including from a handler.
pub unsafe fn set_errno(value: c_int) {
    // SAFETY: the caller guarantees exclusive access for the duration of the write.
    unsafe {
        __errno_location().write(value);
    }
}
const _: () = assert!(core::mem::size_of::<Stat>() == 144);
const _: () = assert!(core::mem::size_of::<CapHeader>() == 8);
const _: () = assert!(core::mem::size_of::<Rlimit>() == 16);
const _: () = assert!(core::mem::size_of::<Statfs>() == 120);
const _: () = assert!(core::mem::offset_of!(Statfs, f_flags) == 80);
const _: () = assert!(core::mem::size_of::<Pollfd>() == 8);
const _: () = assert!(core::mem::size_of::<SigAction>() == 24);
const _: () = assert!(core::mem::size_of::<CapData>() == 12);
const _: () = assert!(core::mem::offset_of!(Stat, st_mode) == 24);
const _: () = assert!(core::mem::offset_of!(Stat, st_size) == 48);
const _: () = assert!(core::mem::offset_of!(Dirent, d_name) == 19);
