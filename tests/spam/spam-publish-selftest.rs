//! QEMU-only PID 1 integration of repository publishing (Stage 8 #9 part 3,
//! D-116; acceptance criteria 7, local-repository half, and 9, with no fixture
//! program writing metadata). Root prepares the two users' homes and
//! three signed `.slpkg` archives (built here with `package::build` and a fixed
//! test seed, as every test makes packages until `spam build` exists).
//! Root also checks it cannot publish into another user's repository.
//! The CLI runs as ordinary users: the publisher (uid
//! 1000) generates keys, creates a repository in its home, publishes a program
//! and its dependency, rotates the targets key and publishes a second version;
//! a second user (uid 1001) adds the repository by its fingerprint, installs,
//! runs the program, updates and upgrades. Then criterion 9: expired metadata
//! (refused, repaired by `repo sign`), an older `repository.json` (rollback),
//! a tampered metadata file, a tampered archive and metadata signed by unknown
//! keys are each refused; nothing outside the users' homes and /srv changes.
#![no_std]
#![no_main]
extern crate alloc;
#[path = "repo-fixture.rs"]
mod repo_fixture;
use alloc::{
    ffi::CString,
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::{errln, ffi, outln};
use spam::{
    date,
    fs::{self, Error, Fd, Result},
    package::{self, Content, Entry},
    repo_metadata::hex,
};

sloplibc::entry!(selftest);

const PUBLISHER: u32 = 1000;
const OTHER: u32 = 1001;
const REPO: &str = "/home/guest/repo";
const KEYS: &str = "/home/guest/keys";
const DAY: u64 = 86_400;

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
        if outln!("spam-publish-selftest: {}: {}", if ok { "PASS" } else { "FAIL" }, label).is_err() {
            self.failed += 1;
        }
    }
}

fn home(uid: u32) -> &'static str {
    if uid == PUBLISHER {
        "/home/guest"
    } else {
        "/home/other"
    }
}

/// Runs `program` as `uid` with HOME set to that user's home. Returns the wait status.
fn spawn(uid: u32, program: &str, arguments: &[&str]) -> Result<i32> {
    let mut strings = alloc::vec![fs::cstr(program)?];
    for a in arguments {
        strings.push(fs::cstr(a)?);
    }
    let mut argv: Vec<*const ffi::c_char> = strings.iter().map(|s| s.as_ptr()).collect();
    argv.push(core::ptr::null());
    let env_strings: Vec<CString> = [format!("HOME={}", home(uid)), "PATH=/bin".to_string()]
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

fn spam(c: &mut Checks, uid: u32, args: &[&str], code: i32, label: &str) {
    let got = spawn(uid, "/bin/spam", args);
    let ok = exited(&got, code);
    c.check(ok, label);
    if !ok {
        let _ = errln!("spam-publish-selftest: {:?} gave {:?}", args, got);
    }
}

fn lstat(path: &str) -> Option<ffi::Stat> {
    let path = fs::cstr(path).ok()?;
    let mut st = core::mem::MaybeUninit::<ffi::Stat>::zeroed();
    // SAFETY: terminated path; st has the C stat layout; no-follow lookup.
    if unsafe { ffi::fstatat(ffi::AT_FDCWD, path.as_ptr(), st.as_mut_ptr(), 0x100) } != 0 {
        return None;
    }
    // SAFETY: fstatat succeeded.
    Some(unsafe { st.assume_init() })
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
        out.push(format!("{} {:o} {} {} {}.{} {}", path, st.st_mode, st.st_uid, st.st_size, st.st_mtim.tv_sec, st.st_mtim.tv_nsec, link));
        if st.st_mode & ffi::S_IFMT == ffi::S_IFDIR {
            walk(&dir.dir(&name)?, &path, skip, out)?;
        }
    }
    Ok(())
}

fn outside_homes() -> Result<Vec<String>> {
    let mut out = Vec::new();
    walk(&fs::absolute("/", false)?, "", &["/home", "/srv", "/proc", "/sys", "/dev/console"], &mut out)?;
    Ok(out)
}

/// Opens a directory by absolute path, no symbolic links followed (root's test
/// helper: unlike `fs::absolute` it accepts directories of other users).
fn dir(path: &str) -> Result<Fd> {
    let mut fd = fs::absolute("/", false)?;
    for part in path.split('/').filter(|p| !p.is_empty()) {
        fd = fd.dir(part)?;
    }
    Ok(fd)
}

fn chown(fd: &Fd, uid: u32) -> Result<()> {
    // SAFETY: root setup in QEMU only; fd is an open directory or file.
    fs::cvt(unsafe { ffi::fchown(fd.0, uid, uid) }).map(|_| ())
}

fn read(path: &str) -> Result<Vec<u8>> {
    fs::read_external(path, 128 * 1024 * 1024, false)
}

/// Replaces `path` with `bytes` (root, 0644).
fn put(path: &str, bytes: &[u8]) -> Result<()> {
    let (dir, leaf) = path.rsplit_once('/').ok_or(Error::Invalid("path"))?;
    let d = self::dir(dir)?;
    let _ = d.unlink(leaf);
    d.write_new_mode(leaf, bytes, 0o644)
}

/// Copies the tree `from` to a new directory `to` (root, 0755/0644).
fn copy_tree(from: &Fd, parent: &Fd, name: &str) -> Result<()> {
    let to = parent.mkdir_mode(name, 0o755)?;
    for child in from.children(".")? {
        if child == ".lock" {
            continue;
        }
        let st = fs::lstat(from, &child)?;
        if st.st_mode & ffi::S_IFMT == ffi::S_IFDIR {
            copy_tree(&from.dir(&child)?, &to, &child)?;
        } else {
            let bytes = from.read(&child, 128 * 1024 * 1024, false)?;
            to.write_new_mode(&child, &bytes, 0o644)?;
        }
    }
    Ok(())
}

fn flip(path: &str, needle: &[u8]) -> Result<()> {
    let mut bytes = read(path)?;
    let at = bytes.windows(needle.len()).position(|w| w == needle).unwrap_or(bytes.len() / 2);
    if let Some(b) = bytes.get_mut(at) {
        *b ^= 1;
    }
    put(path, &bytes)
}

fn newest(path: &str) -> Result<String> {
    let d = dir(path)?;
    let mut best = 0u64;
    for name in d.children(".")? {
        if let Some(n) = name.strip_suffix(".json").and_then(|n| n.parse::<u64>().ok()) {
            best = best.max(n);
        }
    }
    Ok(format!("{}/{}.json", path, best))
}

fn archive(name: &str, version: &str, entries: Vec<Entry>, runtime: &str) -> Result<Vec<u8>> {
    let metadata = format!(
        "[package]\nname = '{}'\nversion = '{}'\narchitecture = ['x86_64']\ndescription = 'Published by an ordinary user'\nlicense = 'MIT'\nmaintainer = 'Slopinux tests'\n[dependencies]\nruntime = [{}]\nbuild = []\noptional = []\n",
        name, version, runtime
    );
    Ok(package::build(&metadata, &entries, &repo_fixture::seed(repo_fixture::PUBLISHER))?)
}

/// Root's setup: homes and the archives in /srv/pkgs.
fn setup() -> Result<()> {
    let top = fs::absolute("/home", true)?;
    top.mode(0o755)?;
    for (name, uid) in [("guest", PUBLISHER), ("other", OTHER)] {
        let h = top.mkdir_mode(name, 0o755)?;
        chown(&h, uid)?;
    }
    let keys = top.dir("guest")?.mkdir_mode("keys", 0o700)?;
    chown(&keys, PUBLISHER)?;
    fs::absolute("/srv", true)?.mode(0o755)?;
    let pkgs = fs::absolute("/srv/pkgs", true)?;
    pkgs.mode(0o755)?;
    let hello = read("/bin/slophello")?;
    let program = |payload: &[u8]| {
        alloc::vec![
            Entry { path: "bin".to_string(), mode: 0o755, content: Content::Directory },
            Entry { path: "bin/hello".to_string(), mode: 0o755, content: Content::File(payload.to_vec()) },
        ]
    };
    let library = alloc::vec![
        Entry { path: "lib".to_string(), mode: 0o755, content: Content::Directory },
        Entry { path: "lib/greet".to_string(), mode: 0o644, content: Content::File(b"greetings\n".to_vec()) },
    ];
    pkgs.write_new_mode("libgreet-1.0.0.slpkg", &archive("libgreet", "1.0.0", library, "")?, 0o644)?;
    pkgs.write_new_mode("hello-1.0.0.slpkg", &archive("hello", "1.0.0", program(&hello), "'libgreet@>=1.0.0'")?, 0o644)?;
    pkgs.write_new_mode("hello-2.0.0.slpkg", &archive("hello", "2.0.0", program(&hello), "'libgreet@>=1.0.0'")?, 0o644)?;
    let publisher = package::public_key(&repo_fixture::seed(repo_fixture::PUBLISHER));
    pkgs.write_new_mode("publisher.pub", format!("{}\n", hex(&publisher)).as_bytes(), 0o644)?;
    Ok(())
}

fn key(name: &str) -> String {
    format!("{}/{}", KEYS, name)
}

fn test(c: &mut Checks) -> Result<()> {
    let now = fs::now()?;
    c.check(now > 1_700_000_000, "the guest clock is plausible");
    setup()?;
    let before = outside_homes()?;
    let far = date::format(now + 365 * DAY);
    let exp = |role: &str| format!("{}={}", role, far);
    let u = PUBLISHER;
    // Keys, by the publisher.
    for name in ["root", "timestamp", "snapshot", "targets", "targets2"] {
        spam(c, u, &["key", "generate", &key(name)], 0, &format!("publisher: key generate {}", name));
    }
    let st = lstat(&key("root"));
    c.check(st.is_some_and(|s| s.st_mode & 0o777 == 0o600 && s.st_uid == u), "publisher: the private key is mode 0600 and the user's");
    c.check(lstat(&format!("{}.pub", key("root"))).is_some_and(|s| s.st_mode & 0o777 == 0o644), "publisher: the public key is 0644");
    spam(c, u, &["key", "generate", &key("root")], 1, "publisher: an existing key is never replaced");
    spam(c, u, &["key", "generate", "/srv/pkgs/k"], 1, "publisher: no key where the user cannot write");
    // create
    let pubs: Vec<String> = ["root", "timestamp", "snapshot", "targets"].iter().map(|r| format!("{}={}.pub", r, key(r))).collect();
    let mut args: Vec<String> = ["repo", "create", REPO, "--name", "main"].iter().map(|s| s.to_string()).collect();
    for p in &pubs {
        args.extend(["--role-key".to_string(), p.clone()]);
    }
    for r in ["root", "targets", "snapshot", "timestamp"] {
        args.extend(["--expires".to_string(), exp(r)]);
        args.extend(["--signing-key".to_string(), key(r)]);
    }
    let refs: Vec<&str> = args.iter().map(String::as_str).collect();
    spam(c, u, &refs, 0, "publisher: repo create as an ordinary user");
    let digest = hex(&package::sha256(&read(&format!("{}/metadata/root/1.json", REPO))?));
    c.check(lstat(REPO).is_some_and(|s| s.st_uid == u && s.st_mode & 0o777 == 0o755), "publisher: the repository is the user's, mode 0755");
    c.check(matches!(spam::publish_repo::open(REPO, false), Err(Error::Repo("repository", _))),
        "publisher: even root must own the repository to publish");
    c.check(lstat(&format!("{}/repository.json", REPO)).is_some_and(|s| s.st_mode & 0o777 == 0o644), "publisher: repository files are 0644");
    let publish = |c: &mut Checks, files: &[&str], targets: &str, label: &str| {
        let mut a: Vec<String> = ["repo", "publish", REPO].iter().map(|s| s.to_string()).collect();
        a.extend(files.iter().map(|f| format!("/srv/pkgs/{}", f)));
        a.extend(["--root-sha256", &digest, "--publisher-key", "/srv/pkgs/publisher.pub"].iter().map(|s| s.to_string()));
        for r in ["targets", "snapshot", "timestamp"] {
            a.extend(["--expires".to_string(), exp(r)]);
        }
        for k in [targets, "snapshot", "timestamp"] {
            a.extend(["--signing-key".to_string(), key(k)]);
        }
        let refs: Vec<&str> = a.iter().map(String::as_str).collect();
        spam(c, u, &refs, 0, label);
    };
    publish(c, &["libgreet-1.0.0.slpkg", "hello-1.0.0.slpkg"], "targets", "publisher: publish a program and its dependency");
    // The second user adds it by its fingerprint and installs.
    let o = OTHER;
    spam(c, o, &["repo", "add", "main", REPO, "--root-sha256", &digest], 0, "user: repo add by fingerprint");
    spam(c, o, &["install", "hello"], 0, "user: install hello and its dependency by name");
    c.check(exited(&spawn(o, "/home/other/.local/bin/hello", &[]), 0), "user: the installed program runs");
    // Rotate the targets key, then publish a second version with the new key.
    let mut rot: Vec<String> = ["repo", "rotate-key", REPO, "--root-sha256", &digest, "--role", "targets"].iter().map(|s| s.to_string()).collect();
    rot.extend(["--old".to_string(), format!("{}.pub", key("targets")), "--new".to_string(), format!("{}.pub", key("targets2"))]);
    for r in ["root", "targets", "snapshot", "timestamp"] {
        rot.extend(["--expires".to_string(), exp(r)]);
    }
    for k in ["root", "targets", "targets2", "snapshot", "timestamp"] {
        rot.extend(["--signing-key".to_string(), key(k)]);
    }
    let refs: Vec<&str> = rot.iter().map(String::as_str).collect();
    spam(c, u, &refs, 0, "publisher: rotate the targets key");
    c.check(lstat(&format!("{}/metadata/root/2.json", REPO)).is_some(), "publisher: root version 2 is in place");
    publish(c, &["hello-2.0.0.slpkg"], "targets2", "publisher: publish hello 2.0.0 with the new targets key");
    spam(c, o, &["update"], 0, "user: update follows the key rotation");
    spam(c, o, &["install", "hello@2"], 0, "user: upgrade by installing the new version");
    spam(c, o, &["current", "hello"], 0, "user: current hello");
    c.check(exited(&spawn(o, "/home/other/.local/bin/hello", &[]), 0), "user: the new version runs");
    // Expired metadata, refused until the publisher re-signs.
    let soon = date::format(fs::now()? + 3);
    spam(c, u, &["repo", "sign", REPO, "--root-sha256", &digest, "--expires", &format!("timestamp={}", soon), "--signing-key", &key("timestamp")], 0, "publisher: sign a timestamp that expires in 3 s");
    spam(c, o, &["update"], 0, "user: update before the expiry");
    let deadline = fs::now()? + 4;
    while fs::now()? < deadline {
        core::hint::spin_loop();
    }
    spam(c, o, &["update"], 1, "user: expired metadata is refused");
    spam(c, o, &["install", "libgreet"], 1, "user: no install from an expired repository");
    spam(c, u, &["repo", "sign", REPO, "--root-sha256", &digest, "--expires", &exp("timestamp"), "--signing-key", &key("timestamp")], 0, "publisher: re-sign the timestamp");
    spam(c, o, &["update"], 0, "user: update after re-signing");
    // Rollback: an older repository.json put back.
    let entry = format!("{}/repository.json", REPO);
    let older = read(&entry)?;
    spam(c, u, &["repo", "sign", REPO, "--root-sha256", &digest, "--expires", &exp("timestamp"), "--signing-key", &key("timestamp")], 0, "publisher: a newer timestamp");
    spam(c, o, &["update"], 0, "user: update to the newer timestamp");
    let current = read(&entry)?;
    put(&entry, &older)?;
    spam(c, o, &["update"], 1, "user: an older repository.json is refused (rollback)");
    put(&entry, &current)?;
    spam(c, o, &["update"], 0, "user: update once the newest file is back");
    // Tampered copies, each checked by a client of its own (--root in the user's home).
    let src = dir(REPO)?;
    let srv = fs::absolute("/srv", false)?;
    copy_tree(&src, &srv, "tampered-meta")?;
    flip(&newest("/srv/tampered-meta/metadata/targets")?, b"hello")?;
    spam(c, o, &["repo", "add", "main", "/srv/tampered-meta", "--root-sha256", &digest, "--root", "/home/other/t1"], 1, "user: tampered targets metadata is refused");
    copy_tree(&src, &srv, "tampered-package")?;
    let v2 = hex(&package::sha256(&read("/srv/pkgs/hello-2.0.0.slpkg")?));
    flip(&format!("/srv/tampered-package/packages/{}.slpkg", v2), b"bin/hello")?;
    spam(c, o, &["repo", "add", "main", "/srv/tampered-package", "--root-sha256", &digest, "--root", "/home/other/t2"], 0, "user: a copy with a tampered archive adds (its metadata is intact)");
    spam(c, o, &["install", "hello@2", "--root", "/home/other/t2"], 1, "user: the tampered archive is refused");
    // Unknown keys: another repository named main, made by the publisher with other keys.
    for name in ["x-root", "x-timestamp", "x-snapshot", "x-targets"] {
        spam(c, u, &["key", "generate", &key(name)], 0, &format!("publisher: key generate {}", name));
    }
    let mut other: Vec<String> = ["repo", "create", "/home/guest/stranger", "--name", "main"].iter().map(|s| s.to_string()).collect();
    for r in ["root", "timestamp", "snapshot", "targets"] {
        other.extend(["--role-key".to_string(), format!("{}={}.pub", r, key(&format!("x-{}", r)))]);
        other.extend(["--expires".to_string(), exp(r), "--signing-key".to_string(), key(&format!("x-{}", r))]);
    }
    let refs: Vec<&str> = other.iter().map(String::as_str).collect();
    spam(c, u, &refs, 0, "publisher: a second repository with other keys");
    copy_tree(&src, &srv, "foreign")?;
    put("/srv/foreign/repository.json", &read("/home/guest/stranger/repository.json")?)?;
    spam(c, o, &["repo", "add", "main", "/srv/foreign", "--root-sha256", &digest, "--root", "/home/other/t3"], 1, "user: metadata signed by unknown keys is refused");
    spam(c, o, &["check"], 0, "user: check");
    let after = outside_homes()?;
    c.check(before == after, "nothing outside the users' homes and /srv changed");
    if before != after {
        for line in after.iter().filter(|l| !before.contains(l)) {
            let _ = errln!("spam-publish-selftest: changed: {}", line);
        }
    }
    Ok(())
}

fn selftest(_args: sloplibc::args::Args) -> i32 {
    // SAFETY: getpid has no arguments.
    if unsafe { ffi::getpid() } != 1 {
        let _ = errln!("spam-publish-selftest: QEMU PID 1 only");
        return 2;
    }
    let mut c = Checks { run: 0, failed: 0 };
    if let Err(e) = test(&mut c) {
        let _ = errln!("spam-publish-selftest: error {:?}", e);
        c.check(false, "integration setup or execution");
    }
    let _ = outln!(
        "spam-publish-selftest: {} ({} checks)",
        if c.failed == 0 { "PASS" } else { "FAIL" },
        c.run
    );
    // SAFETY: only PID 1 in the disposable test VM reaches this fixed poweroff.
    if unsafe { ffi::slop_reboot(ffi::SLOP_REBOOT_POWER_OFF) } != 0 {
        let _ = errln!("spam-publish-selftest: poweroff error");
    }
    loop {
        core::hint::spin_loop();
    }
}
