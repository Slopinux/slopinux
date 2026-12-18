//! QEMU-only PID 1 test of HTTP repositories (Stage 8 #10 part 2, D-118): the HTTP
//! half of acceptance criterion 7. The test host serves a signed repository (made
//! with the publisher commands by scripts/tests/spam-http-qemu-test.py) on QEMU
//! user networking; the guest reaches it at 10.0.2.2 on the port given as
//! `SPAM_HTTP_PORT` on the kernel command line (the kernel hands such words to
//! init's environment), and `SPAM_HTTP_ROOT` is the root metadata's SHA-256.
//!
//! Root only prepares: it loads the virtio network modules from /lib/modules,
//! configures eth0 (10.0.2.15/24) and lo with /bin/slopnet, and makes the user's
//! home. Then an ordinary user (uid 1000) with no root adds the repository by its
//! http:// URL and fingerprint, updates, installs a program with a dependency, runs
//! it, installs a second version side by side, switches, and removes both; nothing
//! outside the user's home changes. With eth0 down (no network at all) the user's
//! repo list, search, info, check and an install from the cache still work, and an
//! install that needs a download fails with a defined error. Finally root does the
//! same in the system scope, and the ordinary user cannot change it.
#![no_std]
#![no_main]
extern crate alloc;
use alloc::{
    ffi::CString,
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::{errln, ffi, outln};
use spam::fs::{self, Error, Fd, Result};

sloplibc::entry!(selftest);

const USER: u32 = 1000;
const HOME: &str = "/home/guest";

extern "C" {
    // sys/module.h (sloplibc): load a kernel module from a descriptor.
    fn finit_module(fd: ffi::c_int, params: *const ffi::c_char, flags: ffi::c_int) -> ffi::c_int;
}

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
        if outln!("spam-http-selftest: {}: {}", if ok { "PASS" } else { "FAIL" }, label).is_err() {
            self.failed += 1;
        }
    }
}

/// Runs `program` as `uid` (0: root) with HOME and PATH; stdout and stderr go to
/// the console. Returns the wait status.
fn spawn(uid: u32, program: &str, arguments: &[&str]) -> Result<i32> {
    let mut strings = alloc::vec![fs::cstr(program)?];
    for a in arguments {
        strings.push(fs::cstr(a)?);
    }
    let mut argv: Vec<*const ffi::c_char> = strings.iter().map(|s| s.as_ptr()).collect();
    argv.push(core::ptr::null());
    let home = if uid == 0 { "/root" } else { HOME };
    let env_strings: Vec<CString> = [format!("HOME={}", home), "PATH=/bin".to_string()]
        .iter()
        .map(|e| fs::cstr(e))
        .collect::<Result<_>>()?;
    let mut env: Vec<*const ffi::c_char> = env_strings.iter().map(|s| s.as_ptr()).collect();
    env.push(core::ptr::null());
    let path = fs::cstr(program)?;
    // SAFETY: single-threaded test process; the strings live in both processes.
    let pid = unsafe { ffi::fork() };
    if pid < 0 {
        return Err(Error::Io(ffi::errno()));
    }
    if pid == 0 {
        // SAFETY: disposable QEMU child; group then user, before exec.
        if unsafe { ffi::setgid(uid) } != 0 || unsafe { ffi::setuid(uid) } != 0 {
            // SAFETY: end only this child.
            unsafe { ffi::_exit(126) };
        }
        // SAFETY: terminated strings, NULL-terminated pointer arrays.
        unsafe { ffi::execve(path.as_ptr(), argv.as_ptr(), env.as_ptr()) };
        // SAFETY: exec failed; end only this child.
        unsafe { ffi::_exit(127) };
    }
    let mut status = 0;
    loop {
        // SAFETY: wait for our own child; status is writable.
        let waited = unsafe { ffi::waitpid(pid, &mut status, 0) };
        if waited == pid {
            return Ok(status);
        }
        if waited < 0 && ffi::errno() == ffi::EINTR {
            continue;
        }
        return Err(Error::Io(ffi::errno()));
    }
}

fn exited(status: &Result<i32>, code: i32) -> bool {
    matches!(status, Ok(s) if s & 0x7f == 0 && (s >> 8) & 0xff == code)
}

fn run(c: &mut Checks, uid: u32, program: &str, args: &[&str], code: i32, label: &str) {
    let got = spawn(uid, program, args);
    let ok = exited(&got, code);
    c.check(ok, label);
    if !ok {
        let _ = errln!("spam-http-selftest: {} {:?} gave {:?}", program, args, got);
    }
}

fn spam(c: &mut Checks, uid: u32, args: &[&str], code: i32, label: &str) {
    run(c, uid, "/bin/spam", args, code, label);
}

/// Every entry below `dir` except `skip`: type, mode, owner, size, mtime, link.
fn walk(dir: &Fd, prefix: &str, skip: &[&str], out: &mut Vec<String>) -> Result<()> {
    for name in dir.children(".")? {
        let path = format!("{}/{}", prefix, name);
        if skip.contains(&path.as_str()) {
            continue;
        }
        let st = fs::lstat(dir, &name)?;
        let link = if st.st_mode & ffi::S_IFMT == ffi::S_IFLNK { dir.readlink(&name)? } else { String::new() };
        out.push(format!(
            "{} {:o} {} {} {}.{} {}",
            path, st.st_mode, st.st_uid, st.st_size, st.st_mtim.tv_sec, st.st_mtim.tv_nsec, link
        ));
        if st.st_mode & ffi::S_IFMT == ffi::S_IFDIR {
            walk(&dir.dir(&name)?, &path, skip, out)?;
        }
    }
    Ok(())
}

fn outside_home() -> Result<Vec<String>> {
    let mut out = Vec::new();
    walk(&fs::absolute("/", false)?, "", &["/home", "/proc", "/sys", "/dev/console"], &mut out)?;
    Ok(out)
}

/// Loads /lib/modules/*.ko in the order of /lib/modules/load-order (D-071).
fn load_modules() -> Result<usize> {
    let list = fs::read_external("/lib/modules/load-order", 64 * 1024, false)?;
    let text = core::str::from_utf8(&list).map_err(|_| Error::Invalid("load-order"))?;
    let dir = fs::absolute("/lib/modules", false)?;
    let mut loaded = 0;
    for name in text.lines().filter(|l| !l.is_empty()) {
        let fd = dir.open(name, ffi::O_CLOEXEC)?;
        let empty = fs::cstr("")?;
        // SAFETY: an open module file, an empty parameter string, no flags.
        if unsafe { finit_module(fd.0, empty.as_ptr(), 0) } != 0 && ffi::errno() != 17 {
            return Err(Error::Io(ffi::errno()));
        }
        loaded += 1;
    }
    Ok(loaded)
}

fn test(c: &mut Checks) -> Result<()> {
    let port = fs::environment("SPAM_HTTP_PORT").ok_or(Error::Invalid("SPAM_HTTP_PORT"))?;
    let digest = fs::environment("SPAM_HTTP_ROOT").ok_or(Error::Invalid("SPAM_HTTP_ROOT"))?;
    let url = format!("http://10.0.2.2:{}/", port);
    let _ = outln!("spam-http-selftest: repository {} root {} clock {}", url, digest, fs::now()?);
    let modules = load_modules()?;
    let _ = outln!("spam-http-selftest: {} network modules loaded", modules);
    run(c, 0, "/bin/slopnet", &["link", "set", "lo", "up"], 0, "root: lo up");
    run(c, 0, "/bin/slopnet", &["addr", "add", "10.0.2.15/24", "dev", "eth0"], 0, "root: eth0 address");
    run(c, 0, "/bin/slopnet", &["link", "set", "eth0", "up"], 0, "root: eth0 up");
    let homes = fs::absolute("/home", true)?;
    homes.mode(0o755)?;
    let home = homes.mkdir_mode("guest", 0o755)?;
    // SAFETY: root setup in QEMU only; an open directory.
    fs::cvt(unsafe { ffi::fchown(home.0, USER, USER) })?;
    let u = USER;
    let before = outside_home()?;
    // The ordinary user: add by URL and fingerprint, update, install, run.
    spam(c, u, &["repo", "add", "web", &url, "--root-sha256", &digest], 0, "user: repo add http:// URL with its fingerprint");
    spam(c, u, &["update"], 0, "user: update over HTTP");
    spam(c, u, &["repo", "list"], 0, "user: repo list");
    spam(c, u, &["install", "hello@1"], 0, "user: install hello 1 and its dependency over HTTP");
    let link = format!("{}/.local/bin/hello", HOME);
    run(c, u, &link, &[], 0, "user: the installed program runs");
    spam(c, u, &["install", "hello"], 0, "user: install hello 2 side by side");
    spam(c, u, &["versions", "hello"], 0, "user: both versions");
    spam(c, u, &["use", "hello@1.0.0"], 0, "user: switch the default to 1.0.0");
    let alias = format!("{}/.local/share/spam/profiles/default/current/aliases/hello@2.0.0/bin/hello", HOME);
    run(c, u, &alias, &[], 0, "user: version 2 runs through its alias");
    run(c, u, &link, &[], 0, "user: the default (1.0.0) runs");
    spam(c, u, &["remove", "hello@2.0.0"], 0, "user: remove hello 2");
    spam(c, u, &["remove", "hello@1.0.0"], 0, "user: remove hello 1");
    spam(c, u, &["autoremove"], 0, "user: remove the dependency");
    spam(c, u, &["check"], 0, "user: check");
    spam(c, u, &["--system", "repo", "add", "web", &url, "--root-sha256", &digest], 1, "user: the system scope's repositories are refused");
    let after = outside_home()?;
    c.check(before == after, "nothing outside the user's home changed");
    if before != after {
        for line in after.iter().filter(|l| !before.contains(l)) {
            let _ = errln!("spam-http-selftest: changed: {}", line);
        }
    }
    // No network at all: the interface is down.
    run(c, 0, "/bin/slopnet", &["link", "set", "eth0", "down"], 0, "root: eth0 down");
    spam(c, u, &["repo", "list"], 0, "offline: repo list");
    spam(c, u, &["search", "hello"], 0, "offline: search");
    spam(c, u, &["info", "hello"], 0, "offline: info");
    spam(c, u, &["check"], 0, "offline: check");
    spam(c, u, &["install", "hello@1"], 0, "offline: install from the cache");
    run(c, u, &link, &[], 0, "offline: the program from the cache runs");
    spam(c, u, &["install", "extra"], 1, "offline: an install that needs a download fails");
    spam(c, u, &["update"], 1, "offline: update fails and is recorded");
    spam(c, u, &["install", "hello@2"], 1, "offline: the repository is unavailable after the failed update");
    spam(c, u, &["check"], 0, "offline: check after the failures");
    run(c, 0, "/bin/slopnet", &["link", "set", "eth0", "up"], 0, "root: eth0 up again");
    spam(c, u, &["update"], 0, "user: update succeeds again");
    // The system scope, as root.
    spam(c, 0, &["--system", "repo", "add", "web", &url, "--root-sha256", &digest], 0, "root: system repo add");
    spam(c, 0, &["--system", "install", "hello@1"], 0, "root: system install over HTTP");
    run(c, 0, "/var/lib/spam/profiles/default/current/tree/bin/hello", &[], 0, "root: the system program runs");
    spam(c, u, &["--system", "repo", "list"], 0, "user: may read the system scope's repositories");
    spam(c, u, &["--system", "install", "extra"], 1, "user: may not install into the system scope");
    spam(c, 0, &["--system", "remove", "hello@1.0.0"], 0, "root: system remove");
    spam(c, 0, &["--system", "check"], 0, "root: system check");
    Ok(())
}

fn selftest(_args: sloplibc::args::Args) -> i32 {
    // SAFETY: getpid has no arguments.
    if unsafe { ffi::getpid() } != 1 {
        let _ = errln!("spam-http-selftest: QEMU PID 1 only");
        return 2;
    }
    let mut c = Checks { run: 0, failed: 0 };
    if let Err(e) = test(&mut c) {
        let _ = errln!("spam-http-selftest: error {:?}", e);
        c.check(false, "integration setup or execution");
    }
    let _ = outln!(
        "spam-http-selftest: {} ({} checks)",
        if c.failed == 0 { "PASS" } else { "FAIL" },
        c.run
    );
    // SAFETY: only PID 1 in the disposable test VM reaches this fixed poweroff.
    if unsafe { ffi::slop_reboot(ffi::SLOP_REBOOT_POWER_OFF) } != 0 {
        let _ = errln!("spam-http-selftest: poweroff error");
    }
    loop {
        core::hint::spin_loop();
    }
}
