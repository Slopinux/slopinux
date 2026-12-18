//! QEMU-only PID 1 test of HTTPS repositories (Stage 8 #13 part 6, D-120): ROADMAP
//! criterion 11's system test through the `spam` commands. The test host
//! (scripts/tests/spam-https-qemu-test.py) makes a private CA and server
//! certificates with `openssl`, publishes a signed repository with the real
//! publisher commands and serves it over TLS 1.3 (Python's `ssl`) on 127.0.0.1;
//! the guest reaches it at 10.0.2.2 over QEMU user networking, with no internet.
//! Kernel command line words (the kernel hands them to init's environment):
//! `SPAM_HTTPS_PORTS=GOOD,OTHER_CA,WRONG_NAME,EXPIRED` (four TLS servers of the
//! same repository with those certificates), `SPAM_HTTPS_CONTROL=PORT` (a plain
//! TCP control channel of the test host: `ca` returns the CA certificate in PEM,
//! `publish` publishes the second release, `tamper` and `clear` set and clear a
//! rule that flips one byte of one archive) and `SPAM_HTTPS_ROOT=HEX` (the root
//! metadata's SHA-256). Nothing about the CA or the certificates is in the image.
//!
//! Root only prepares: network modules, eth0 and lo with /bin/slopnet, the user's
//! home, `/etc/hosts` naming 10.0.2.2 `repo.test` (a DNS name for the certificate
//! test), and the CA file in the user's home. Then an ordinary user (uid 1000) with
//! no root adds the repository by `https://repo.test:PORT/` with `--ca` and
//! `--root-sha256`, updates, installs a program with a dependency, runs it,
//! upgrades through a second published release, and meets the refusals (a server
//! certificate from another CA, a wrong host name, an expired certificate, a
//! tampered archive), each with its specific message and nothing changed. With
//! eth0 down the read-only commands and a cached install still work. Finally root
//! does the same in the system scope by the IP literal, and the user can read but
//! not change it.
#![no_std]
#![no_main]
extern crate alloc;
use alloc::{
    ffi::CString,
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::{errln, ffi, net as c, outln};
use spam::fs::{self, Error, Fd, Result};

sloplibc::entry!(selftest);

const USER: u32 = 1000;
const HOME: &str = "/home/guest";

extern "C" {
    // sys/module.h (sloplibc): load a kernel module from a descriptor.
    fn finit_module(fd: ffi::c_int, params: *const ffi::c_char, flags: ffi::c_int) -> ffi::c_int;
    // unistd.h (sloplibc).
    fn pipe(fds: *mut ffi::c_int) -> ffi::c_int;
    fn dup2(old: ffi::c_int, new: ffi::c_int) -> ffi::c_int;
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
        if outln!("spam-https-selftest: {}: {}", if ok { "PASS" } else { "FAIL" }, label).is_err() {
            self.failed += 1;
        }
    }
}

/// Runs `program` as `uid` (0: root) with HOME and PATH. Standard output and
/// error go to the console, or with `capture` into a pipe that is returned.
/// Returns the wait status and the captured bytes.
fn spawn(uid: u32, program: &str, arguments: &[&str], capture: bool) -> Result<(i32, Vec<u8>)> {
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
    let mut fds = [-1, -1];
    // SAFETY: a writable array of two descriptors.
    if capture && unsafe { pipe(fds.as_mut_ptr()) } != 0 {
        return Err(Error::Io(ffi::errno()));
    }
    // SAFETY: single-threaded test process; the strings live in both processes.
    let pid = unsafe { ffi::fork() };
    if pid < 0 {
        return Err(Error::Io(ffi::errno()));
    }
    if pid == 0 {
        // SAFETY: disposable QEMU child: the pipe's write end becomes standard
        // output and error; group then user; exec.
        unsafe {
            if capture && (dup2(fds[1], 1) < 0 || dup2(fds[1], 2) < 0) {
                ffi::_exit(125);
            }
            if capture {
                ffi::close(fds[0]);
                ffi::close(fds[1]);
            }
            if ffi::setgid(uid) != 0 || ffi::setuid(uid) != 0 {
                ffi::_exit(126);
            }
            ffi::execve(path.as_ptr(), argv.as_ptr(), env.as_ptr());
            ffi::_exit(127);
        }
    }
    let mut out = Vec::new();
    if capture {
        // SAFETY: our own write end; the child holds its copy.
        unsafe { ffi::close(fds[1]) };
        let mut buffer = [0u8; 4096];
        loop {
            // SAFETY: the buffer is writable for its length.
            let n = unsafe { ffi::read(fds[0], buffer.as_mut_ptr().cast(), buffer.len()) };
            if n < 0 && ffi::errno() == ffi::EINTR {
                continue;
            }
            if n <= 0 {
                break;
            }
            out.extend_from_slice(&buffer[..n as usize]);
        }
        // SAFETY: our own read end.
        unsafe { ffi::close(fds[0]) };
    }
    let mut status = 0;
    loop {
        // SAFETY: wait for our own child; status is writable.
        let waited = unsafe { ffi::waitpid(pid, &mut status, 0) };
        if waited == pid {
            return Ok((status, out));
        }
        if waited < 0 && ffi::errno() == ffi::EINTR {
            continue;
        }
        return Err(Error::Io(ffi::errno()));
    }
}

fn exited(status: &Result<(i32, Vec<u8>)>, code: i32) -> bool {
    matches!(status, Ok((s, _)) if s & 0x7f == 0 && (s >> 8) & 0xff == code)
}

fn run(c: &mut Checks, uid: u32, program: &str, args: &[&str], code: i32, label: &str) {
    let got = spawn(uid, program, args, false);
    let ok = exited(&got, code);
    c.check(ok, label);
    if !ok {
        let _ = errln!("spam-https-selftest: {} {:?} gave {:?}", program, args, got.map(|g| g.0));
    }
}

fn spam(c: &mut Checks, uid: u32, args: &[&str], code: i32, label: &str) {
    run(c, uid, "/bin/spam", args, code, label);
}

/// Runs spam with its output captured: the exit code must be `code` and the
/// output must contain every one of `texts`. The output is shown on failure.
fn spam_says(c: &mut Checks, uid: u32, args: &[&str], code: i32, texts: &[&str], label: &str) {
    let got = spawn(uid, "/bin/spam", args, true);
    let output = got.as_ref().map(|g| String::from_utf8_lossy(&g.1).into_owned()).unwrap_or_default();
    let ok = exited(&got, code) && texts.iter().all(|t| output.contains(t));
    c.check(ok, label);
    if !ok {
        let _ = errln!("spam-https-selftest: spam {:?} gave {:?}: {}", args, got.as_ref().map(|g| g.0), output);
    }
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

/// `walk` from an absolute path, opened component by component from `/` (root
/// reads the user's directories, which `fs::absolute` would refuse as another
/// owner's).
fn tree(path: &str, skip: &[&str]) -> Result<Vec<String>> {
    let mut dir = fs::absolute("/", false)?;
    for component in path.split('/').filter(|c| !c.is_empty()) {
        dir = dir.dir(component)?;
    }
    let mut out = Vec::new();
    walk(&dir, path.trim_end_matches('/'), skip, &mut out)?;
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

/// One request on the test host's control channel (10.0.2.2:`port`): sends
/// `command` and a line feed, returns everything the host answers until it
/// closes the connection.
fn control(port: u16, command: &str) -> Result<Vec<u8>> {
    // SAFETY: plain integer arguments.
    let fd = unsafe { c::socket(c::AF_INET, c::SOCK_STREAM, 0) };
    if fd < 0 {
        return Err(Error::Io(ffi::errno()));
    }
    let fd = Fd(fd);
    let addr = c::SockaddrIn { sin_family: c::AF_INET as u16, sin_port: port.to_be(), sin_addr: [10, 0, 2, 2], sin_zero: [0; 8] };
    // SAFETY: a valid sockaddr_in of its own size.
    if unsafe { c::connect(fd.0, core::ptr::addr_of!(addr).cast(), core::mem::size_of::<c::SockaddrIn>() as u32) } != 0 {
        return Err(Error::Io(ffi::errno()));
    }
    let line = format!("{}\n", command);
    // SAFETY: the bytes of `line`, its length.
    if unsafe { ffi::write(fd.0, line.as_ptr().cast(), line.len()) } != line.len() as isize {
        return Err(Error::Io(ffi::errno()));
    }
    fd.read_to_end(1 << 20)
}

/// `name` below `parent`, made with `mode` unless it exists.
fn directory(parent: &Fd, name: &str, mode: u32) -> Result<Fd> {
    match parent.mkdir_mode(name, mode) {
        Err(Error::Io(17)) => parent.dir(name),
        other => other,
    }
}

fn ports() -> Result<[u16; 4]> {
    let text = fs::environment("SPAM_HTTPS_PORTS").ok_or(Error::Invalid("SPAM_HTTPS_PORTS"))?;
    let ports: Vec<u16> = text.split(',').filter_map(|p| p.parse().ok()).collect();
    ports.try_into().map_err(|_| Error::Invalid("SPAM_HTTPS_PORTS needs four ports"))
}

fn test(c: &mut Checks) -> Result<()> {
    let [good, other_ca, wrong_name, expired] = ports()?;
    let ctl: u16 = fs::environment("SPAM_HTTPS_CONTROL")
        .and_then(|p| p.parse().ok())
        .ok_or(Error::Invalid("SPAM_HTTPS_CONTROL"))?;
    let digest = fs::environment("SPAM_HTTPS_ROOT").ok_or(Error::Invalid("SPAM_HTTPS_ROOT"))?;
    let url = format!("https://repo.test:{}/", good);
    let _ = outln!("spam-https-selftest: repository {} root {} clock {}", url, digest, fs::now()?);
    let modules = load_modules()?;
    let _ = outln!("spam-https-selftest: {} network modules loaded", modules);
    run(c, 0, "/bin/slopnet", &["link", "set", "lo", "up"], 0, "root: lo up");
    run(c, 0, "/bin/slopnet", &["addr", "add", "10.0.2.15/24", "dev", "eth0"], 0, "root: eth0 address");
    run(c, 0, "/bin/slopnet", &["link", "set", "eth0", "up"], 0, "root: eth0 up");
    // A DNS name for the server: the test host as repo.test (no DNS server).
    let root_dir = fs::absolute("/", false)?;
    let etc = directory(&root_dir, "etc", 0o755)?;
    etc.write_new_mode("hosts", b"10.0.2.2 repo.test\n", 0o644)?;
    let ca = control(ctl, "ca")?;
    c.check(ca.starts_with(b"-----BEGIN CERTIFICATE-----"), "the test host's CA certificate arrived");
    let homes = fs::absolute("/home", true)?;
    homes.mode(0o755)?;
    let home = directory(&homes, "guest", 0o755)?;
    home.write_new_mode("ca.pem", &ca, 0o644)?;
    // SAFETY: root setup in QEMU only; open descriptors.
    fs::cvt(unsafe { ffi::fchown(home.0, USER, USER) })?;
    let ca_file = home.open("ca.pem", 0)?;
    // SAFETY: as above.
    fs::cvt(unsafe { ffi::fchown(ca_file.0, USER, USER) })?;
    let root_home = directory(&root_dir, "root", 0o700)?;
    root_home.write_new_mode("ca.pem", &ca, 0o644)?;
    let u = USER;
    let user_ca = format!("{}/ca.pem", HOME);
    let state = format!("{}/.local/share/spam", HOME);
    let before = tree("/", &["/home", "/proc", "/sys", "/dev/console"])?;
    // The ordinary user: add by https:// URL, CA file and fingerprint.
    spam_says(c, u, &["repo", "add", "web", &url, "--root-sha256", &digest], 2, &["needs --ca FILE"], "user: https:// without --ca is refused");
    spam_says(c, u, &["repo", "add", "web", &url, "--root-sha256", &digest, "--ca", &user_ca], 0, &["repository added", "CA file sha256"], "user: repo add https:// with --ca and --root-sha256");
    spam(c, u, &["update"], 0, "user: update over HTTPS");
    spam_says(c, u, &["repo", "list"], 0, &["web https://repo.test:", " ok "], "user: repo list");
    spam(c, u, &["install", "hello@1"], 0, "user: install hello 1 and its dependency over HTTPS");
    let link = format!("{}/.local/bin/hello", HOME);
    run(c, u, &link, &[], 0, "user: the installed program runs");
    // A second release published on the test host, then the upgrade.
    let published = control(ctl, "publish")?;
    c.check(published == b"ok\n", "the test host published release 2");
    spam(c, u, &["update"], 0, "user: update to release 2");
    spam(c, u, &["install", "hello"], 0, "user: install hello 2 (upgrade)");
    spam_says(c, u, &["current", "hello"], 0, &["2.0.0"], "user: hello 2.0.0 is current");
    run(c, u, &link, &[], 0, "user: the upgraded program runs");
    // Refusals: each leaves the user's state exactly as it was.
    let snapshot = tree(&state, &[])?;
    for (port, name, text, what) in [
        (other_ca, "other", "unknown CA", "a server certificate from another CA"),
        (wrong_name, "wrong", "does not match the host name", "a certificate for another host name"),
        (expired, "old", "has expired", "an expired server certificate"),
    ] {
        let bad = format!("https://repo.test:{}/", port);
        spam_says(c, u, &["repo", "add", name, &bad, "--root-sha256", &digest, "--ca", &user_ca], 1, &[text, "was not added"], &format!("user: {} is refused", what));
    }
    c.check(tree(&state, &[])? == snapshot, "the refused adds changed nothing");
    let tampered = control(ctl, "tamper")?;
    c.check(tampered == b"ok\n", "the test host tampers with the extra archive");
    spam_says(c, u, &["install", "extra"], 1, &["SHA-256 differs", "nothing was installed"], "user: a tampered archive is refused");
    let _ = control(ctl, "clear")?;
    spam(c, u, &["check"], 0, "user: check after the refusals");
    spam_says(c, u, &["--system", "repo", "add", "web", &url, "--root-sha256", &digest, "--ca", &user_ca], 1, &["root"], "user: the system scope's repositories are refused");
    let after = tree("/", &["/home", "/proc", "/sys", "/dev/console"])?;
    c.check(before == after, "nothing outside the user's home changed");
    if before != after {
        for line in after.iter().filter(|l| !before.contains(l)) {
            let _ = errln!("spam-https-selftest: changed: {}", line);
        }
    }
    // No network at all: read-only commands and a cached install still work.
    run(c, 0, "/bin/slopnet", &["link", "set", "eth0", "down"], 0, "root: eth0 down");
    spam(c, u, &["repo", "list"], 0, "offline: repo list");
    spam(c, u, &["search", "hello"], 0, "offline: search");
    spam(c, u, &["info", "hello"], 0, "offline: info");
    spam(c, u, &["check"], 0, "offline: check");
    spam(c, u, &["remove", "hello@1.0.0"], 0, "offline: remove hello 1");
    spam(c, u, &["install", "hello@1"], 0, "offline: install hello 1 from the cache");
    spam(c, u, &["install", "extra"], 1, "offline: an install that needs a download fails");
    run(c, 0, "/bin/slopnet", &["link", "set", "eth0", "up"], 0, "root: eth0 up again");
    // The system scope, as root, by the IP literal (a certificate with an
    // iPAddress entry).
    let ip_url = format!("https://10.0.2.2:{}/", good);
    spam(c, 0, &["--system", "repo", "add", "web", &ip_url, "--root-sha256", &digest, "--ca", "/root/ca.pem"], 0, "root: system repo add by IP address");
    spam(c, 0, &["--system", "install", "hello"], 0, "root: system install over HTTPS");
    run(c, 0, "/var/lib/spam/profiles/default/current/tree/bin/hello", &[], 0, "root: the system program runs");
    spam_says(c, u, &["--system", "repo", "list"], 0, &["web https://10.0.2.2:", "CA file sha256"], "user: may read the system scope's repositories");
    spam(c, u, &["--system", "repo", "remove", "web"], 1, "user: may not remove the system repository");
    spam(c, u, &["--system", "install", "extra"], 1, "user: may not install into the system scope");
    spam(c, 0, &["--system", "check"], 0, "root: system check");
    spam(c, 0, &["--system", "repo", "remove", "web"], 0, "root: system repo remove");
    Ok(())
}

fn selftest(_args: sloplibc::args::Args) -> i32 {
    // SAFETY: getpid has no arguments.
    if unsafe { ffi::getpid() } != 1 {
        let _ = errln!("spam-https-selftest: QEMU PID 1 only");
        return 2;
    }
    let mut c = Checks { run: 0, failed: 0 };
    if let Err(e) = test(&mut c) {
        let _ = errln!("spam-https-selftest: error {:?}", e);
        c.check(false, "integration setup or execution");
    }
    let _ = outln!(
        "spam-https-selftest: {} ({} checks)",
        if c.failed == 0 { "PASS" } else { "FAIL" },
        c.run
    );
    // SAFETY: only PID 1 in the disposable test VM reaches this fixed poweroff.
    if unsafe { ffi::slop_reboot(ffi::SLOP_REBOOT_POWER_OFF) } != 0 {
        let _ = errln!("spam-https-selftest: poweroff error");
    }
    loop {
        core::hint::spin_loop();
    }
}
