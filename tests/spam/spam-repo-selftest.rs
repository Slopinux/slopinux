//! QEMU-only PID 1 integration of SPAM repositories (Stage 8 #9 part 2, D-114;
//! acceptance criterion 7, signed local repository half). Root writes a signed
//! repository in /srv/repo with the library's `repo_sign` and test seeds (never
//! production keys). As uid/gid 1000 with no root: `repo add`, `update`,
//! `search`, `info`, `install` of a program with a dependency by name, running
//! it, a second version side by side, switching, removing; nothing outside that
//! user's home changes. As root: the same repository in the system scope, the
//! program run by the user through the system profile, and the user refused
//! every change to the system scope while read-only queries work.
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
    fs::{self, Error, Fd, Result},
    package::{self, Content, Entry},
    repo_metadata::{hex, Header, Key, MetaRef, RoleKeys, Root, Snapshot, Targets, Timestamp},
    repo_sign, repository,
};

sloplibc::entry!(selftest);

const ENOTDIR: i32 = 20;
const EACCES: i32 = 13;
const GUEST: u32 = 1000;
const GUEST_ENV: [&str; 2] = ["HOME=/home/guest", "PATH=/bin"];
const ROOT_ENV: [&str; 2] = ["HOME=/root-home-unused", "PATH=/bin"];
const SYSTEM_PATH: &str = "/var/lib/spam/profiles/default/current/tree/bin:/bin";
const REPO: &str = "/srv/repo";
const NAME: &str = "main";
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
        if outln!("spam-repo-selftest: {}: {}", if ok { "PASS" } else { "FAIL" }, label).is_err() {
            self.failed += 1;
        }
    }
}

/// Run `program` as `uid` (None: root) with `environment`; with `search`, look
/// `program` up in that PATH like execvp. Returns the wait status.
fn spawn(uid: Option<u32>, program: &str, arguments: &[&str], environment: &[&str], search: Option<&str>) -> Result<i32> {
    let mut candidates: Vec<CString> = Vec::new();
    match search {
        Some(path) => {
            for dir in path.split(':') {
                candidates.push(fs::cstr(&format!("{}/{}", dir, program))?);
            }
        }
        None => candidates.push(fs::cstr(program)?),
    }
    let mut strings = alloc::vec![fs::cstr(program)?];
    for a in arguments {
        strings.push(fs::cstr(a)?);
    }
    let mut argv: Vec<*const ffi::c_char> = strings.iter().map(|s| s.as_ptr()).collect();
    argv.push(core::ptr::null());
    let env_strings: Vec<CString> = environment.iter().map(|e| fs::cstr(e)).collect::<Result<_>>()?;
    let mut env: Vec<*const ffi::c_char> = env_strings.iter().map(|s| s.as_ptr()).collect();
    env.push(core::ptr::null());
    // SAFETY: single-threaded test process; the strings live in both processes.
    let pid = unsafe { ffi::fork() };
    if pid < 0 {
        return Err(Error::Io(ffi::errno()));
    }
    if pid == 0 {
        if let Some(uid) = uid {
            // SAFETY: disposable QEMU child; group then user, before exec.
            if unsafe { ffi::setgid(uid) } != 0 || unsafe { ffi::setuid(uid) } != 0 {
                // SAFETY: end only this child.
                unsafe { ffi::_exit(126) };
            }
        }
        for candidate in &candidates {
            // SAFETY: terminated strings, NULL-terminated pointer arrays.
            unsafe { ffi::execve(candidate.as_ptr(), argv.as_ptr(), env.as_ptr()) };
            if !matches!(ffi::errno(), ffi::ENOENT | ENOTDIR | EACCES) {
                break;
            }
        }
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

/// `spam ARGS` as the guest (Some) or root (None), expecting exit `code`.
fn spam(c: &mut Checks, uid: Option<u32>, args: &[&str], code: i32, label: &str) {
    let env: &[&str] = if uid.is_some() { &GUEST_ENV } else { &ROOT_ENV };
    let got = spawn(uid, "/bin/spam", args, env, None);
    let ok = exited(&got, code);
    c.check(ok, label);
    if !ok {
        let _ = errln!("spam-repo-selftest: {:?} gave {:?}", args, got);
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

/// The names in the directory `path`, opened by this root selftest without
/// spam's state-path rule: `fs::absolute` refuses an ancestor owned by another
/// user than the caller, such as the guest's home for root.
fn names(path: &str) -> Result<Vec<String>> {
    let path = fs::cstr(path)?;
    // SAFETY: terminated path; read-only directory flags; the last component is
    // not followed.
    let fd = Fd(fs::cvt(unsafe {
        ffi::openat(ffi::AT_FDCWD, path.as_ptr(), ffi::O_DIRECTORY | ffi::O_CLOEXEC | ffi::O_NOFOLLOW)
    })?);
    fd.children(".")
}

fn kind(path: &str) -> Option<u32> {
    lstat(path).map(|st| st.st_mode & ffi::S_IFMT)
}

/// Every entry below `dir` except the paths in `skip`: type and mode, owner,
/// size, modification time and link text.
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

/// The whole filesystem outside the guest's home (and /proc, /sys if present).
/// /dev/console is left out: the kernel updates a terminal's timestamps when
/// this selftest writes its results to it.
fn outside_home() -> Result<Vec<String>> {
    let mut out = Vec::new();
    walk(&fs::absolute("/", false)?, "", &["/home/guest", "/proc", "/sys", "/dev/console"], &mut out)?;
    Ok(out)
}

fn snapshot_var() -> Result<Vec<String>> {
    let mut out = Vec::new();
    walk(&fs::absolute("/var/lib/spam", false)?, "/var/lib/spam", &[], &mut out)?;
    Ok(out)
}

fn seed(i: usize) -> [u8; 32] {
    repo_fixture::seed(i)
}

fn role(keys: &[usize], threshold: u64) -> RoleKeys {
    RoleKeys {
        keys: keys.iter().map(|&i| repo_sign::public_key(&seed(i))).collect(),
        threshold,
    }
}

fn header(version: u64, now: u64, days: u64) -> Header {
    Header {
        repository: NAME.to_string(),
        version,
        issued: now - 60,
        expires: now + days * DAY,
    }
}

fn sign<T: spam::repo_metadata::Document + PartialEq>(doc: &T, signers: &[usize]) -> Result<Vec<u8>> {
    let seeds: Vec<[u8; 32]> = signers.iter().map(|&i| seed(i)).collect();
    repo_sign::sign(doc, &seeds).map_err(|_| Error::Invalid("sign test metadata"))
}

/// Write a file below `dir`, creating directories (root-owned, 0755/0644).
fn put(dir: &Fd, path: &str, bytes: &[u8]) -> Result<()> {
    let mut parts: Vec<&str> = path.split('/').collect();
    let leaf = parts.pop().ok_or(Error::Invalid("path"))?;
    let mut held = dir.dir(".")?;
    for part in parts {
        held = match held.dir(part) {
            Ok(d) => d,
            Err(_) => held.mkdir_mode(part, 0o755)?,
        };
    }
    held.write_new_mode(leaf, bytes, 0o644)
}

fn archive(name: &str, version: &str, entries: Vec<Entry>, runtime: &str, description: &str) -> Result<Vec<u8>> {
    let metadata = format!(
        "[package]\nname = '{}'\nversion = '{}'\narchitecture = ['x86_64']\ndescription = '{}'\nlicense = 'MIT'\nmaintainer = 'Slopinux tests'\n[dependencies]\nruntime = [{}]\nbuild = []\noptional = []\n",
        name, version, description, runtime
    );
    Ok(package::build(&metadata, &entries, &seed(repo_fixture::PUBLISHER))?)
}

/// The signed repository: hello 1.0.0 and 2.0.0 (each needs libgreet) and
/// libgreet 1.0.0. Returns the SHA-256 (hex) of root metadata version 1.
fn repository_files(now: u64) -> Result<String> {
    let hello = fs::read_external("/bin/slophello", 1024 * 1024, false)?;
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
    let publisher: Key = package::public_key(&seed(repo_fixture::PUBLISHER));
    let files = [
        ("packages/libgreet-1.0.0.slpkg", archive("libgreet", "1.0.0", library, "", "Greeting library")?),
        ("packages/hello-1.0.0.slpkg", archive("hello", "1.0.0", program(&hello), "'libgreet@>=1.0.0'", "Says hello")?),
        ("packages/hello-2.0.0.slpkg", archive("hello", "2.0.0", program(&hello), "'libgreet@>=1.0.0'", "Says hello")?),
    ];
    // World-readable, root-owned: every user may read the repository.
    fs::absolute("/srv", true)?.mode(0o755)?;
    let top = fs::absolute(REPO, true)?;
    top.mode(0o755)?;
    let mut entries = Vec::new();
    for (path, bytes) in &files {
        put(&top, path, bytes)?;
        entries.push(repository::describe(bytes, path, &[publisher]).map_err(|_| Error::Invalid("describe"))?);
    }
    let root = Root {
        header: header(1, now, 365),
        root: role(&[0, 1, 2], 2),
        timestamp: role(&[3], 1),
        snapshot: role(&[4], 1),
        targets: role(&[5], 1),
    };
    let root_bytes = sign(&root, &[0, 1])?;
    put(&top, &repository::root_path(1), &root_bytes)?;
    let targets = sign(&Targets { header: header(1, now, 30), packages: entries, recipes: Vec::new(), unread: Vec::new(), removed: Vec::new() }, &[5])?;
    let snapshot = sign(&Snapshot { header: header(1, now, 7), targets: MetaRef::describe(1, &targets) }, &[4])?;
    let timestamp = sign(&Timestamp { header: header(1, now, 1), snapshot: MetaRef::describe(1, &snapshot) }, &[3])?;
    put(&top, &repository::targets_path(1), &targets)?;
    put(&top, &repository::snapshot_path(1), &snapshot)?;
    put(&top, repository::TIMESTAMP_PATH, &timestamp)?;
    Ok(hex(&package::sha256(&root_bytes)))
}

fn user(c: &mut Checks, digest: &str) -> Result<()> {
    let g = Some(GUEST);
    let before = outside_home()?;
    let state = "/home/guest/.local/share/spam";
    spam(c, g, &["repo", "add", NAME, REPO, "--root-sha256", digest], 0, "user: repo add of a signed local repository");
    spam(c, g, &["repo", "list"], 0, "user: repo list");
    spam(c, g, &["update"], 0, "user: update");
    spam(c, g, &["search", "HELLO"], 0, "user: search");
    spam(c, g, &["info", "hello"], 0, "user: info of a package that is not installed");
    spam(c, g, &["install", "hello@1"], 0, "user: install hello@1 by name with its dependency");
    c.check(kind("/home/guest/.local/bin/hello") == Some(ffi::S_IFLNK), "user: ~/.local/bin/hello is linked");
    c.check(
        kind(&format!("{}/profiles/default/current/tree/lib/greet", state)) == Some(ffi::S_IFLNK),
        "user: the dependency libgreet came from the repository",
    );
    c.check(
        exited(&spawn(g, "/home/guest/.local/bin/hello", &[], &GUEST_ENV, None), 0),
        "user: the installed program runs through ~/.local/bin",
    );
    spam(c, g, &["install", "hello@2"], 0, "user: a second version side by side");
    spam(c, g, &["current", "hello"], 0, "user: current");
    spam(c, g, &["use", "hello@1.0.0"], 0, "user: switch to 1.0.0");
    c.check(
        exited(&spawn(g, &format!("{}/profiles/default/current/aliases/hello@2.0.0/bin/hello", state), &[], &GUEST_ENV, None), 0),
        "user: the other version runs through its alias",
    );
    c.check(exited(&spawn(g, "/home/guest/.local/bin/hello", &[], &GUEST_ENV, None), 0), "user: the switched default runs");
    spam(c, g, &["check"], 0, "user: check");
    let cache = format!("{}/cache", state);
    c.check(
        matches!(fs::absolute(&cache, false), Err(Error::Invalid("unsafe state path ancestor"))),
        "user: spam's state-path rule refuses the guest's home for root",
    );
    let cached = names(&cache);
    c.check(
        cached.as_ref().is_ok_and(|f| f.len() == 3),
        "user: three cached archives (hello 1 and 2, libgreet) before cache clean",
    );
    spam(c, g, &["cache", "clean", "--yes"], 0, "user: cache clean");
    let left = names(&cache);
    c.check(left.as_ref().is_ok_and(Vec::is_empty), "user: the cache is empty");
    if !left.as_ref().is_ok_and(Vec::is_empty) {
        let _ = errln!("spam-repo-selftest: cache before {:?}, after {:?}", cached, left);
    }
    spam(c, g, &["check"], 0, "user: check after cache clean");
    spam(c, g, &["remove", "hello@2.0.0"], 0, "user: remove 2.0.0");
    spam(c, g, &["remove", "hello"], 0, "user: remove 1.0.0");
    spam(c, g, &["autoremove"], 0, "user: autoremove removes the dependency");
    spam(c, g, &["info", "libgreet"], 0, "user: libgreet is shown from the repository again");
    c.check(kind("/home/guest/.local/bin/hello").is_none(), "user: the link is removed");
    // Every change to the system scope is refused for an ordinary user.
    spam(c, g, &["--system", "repo", "add", NAME, REPO, "--root-sha256", digest], 1, "user: --system repo add refused");
    spam(c, g, &["--system", "install", "hello"], 1, "user: --system install refused");
    spam(c, g, &["--system", "update"], 1, "user: --system update refused");
    let after = outside_home()?;
    c.check(before == after, "user: nothing outside the user's home changed");
    if before != after {
        for line in after.iter().filter(|l| !before.contains(l)) {
            let _ = errln!("spam-repo-selftest: changed: {}", line);
        }
    }
    Ok(())
}

fn system(c: &mut Checks, digest: &str) -> Result<()> {
    spam(c, None, &["repo", "add", NAME, REPO, "--root-sha256", digest], 0, "system: root adds the repository (system scope)");
    spam(c, None, &["install", "hello@1"], 0, "system: root installs hello@1 with its dependency");
    let mode = |p: &str| lstat(p).map(|st| (st.st_uid, st.st_mode & 0o7777));
    c.check(mode("/var/lib/spam/repositories") == Some((0, 0o755)), "system: repositories/ is root 0755");
    c.check(mode("/var/lib/spam/repositories/list.json") == Some((0, 0o644)), "system: list.json is root 0644");
    c.check(mode("/var/lib/spam/cache") == Some((0, 0o755)), "system: cache/ is root 0755");
    let cache = fs::absolute("/var/lib/spam/cache", false)?;
    let files = cache.children(".")?;
    c.check(
        files.len() == 2 && files.iter().all(|f| mode(&format!("/var/lib/spam/cache/{}", f)) == Some((0, 0o644))),
        "system: two cached archives, root 0644",
    );
    c.check(
        exited(&spawn(Some(GUEST), "hello", &[], &["HOME=/home/guest", "PATH=/var/lib/spam/profiles/default/current/tree/bin:/bin"], Some(SYSTEM_PATH)), 0),
        "system: the user runs the system program through the system profile",
    );
    let before = snapshot_var()?;
    let g = Some(GUEST);
    spam(c, g, &["--system", "repo", "list"], 0, "system: the user lists the system repositories");
    spam(c, g, &["--system", "search", "hello"], 0, "system: the user searches the system repositories");
    spam(c, g, &["--system", "info", "hello"], 0, "system: the user reads installed info");
    spam(c, g, &["--system", "info", "hello@2"], 0, "system: the user reads repository info");
    spam(c, g, &["--system", "repo", "add", "other", REPO, "--root-sha256", digest], 1, "system: the user cannot add");
    spam(c, g, &["--system", "repo", "remove", NAME], 1, "system: the user cannot remove");
    spam(c, g, &["--system", "repo", "update"], 1, "system: the user cannot update");
    spam(c, g, &["--system", "install", "hello@2"], 1, "system: the user cannot install");
    spam(c, g, &["--system", "cache", "clean", "--yes"], 1, "system: the user cannot clean the cache");
    c.check(snapshot_var()? == before, "system: the user's commands changed nothing in /var/lib/spam");
    spam(c, None, &["update"], 0, "system: root updates");
    spam(c, None, &["check"], 0, "system: check");
    // Stage 8 #12 part 7 (D-138): cache clean removes the downloaded archives only.
    spam(c, None, &["cache", "clean"], 1, "system: cache clean without --yes is refused");
    spam(c, None, &["cache", "clean", "--dry-run", "--yes"], 0, "system: cache clean dry run");
    c.check(cache.children(".")?.len() == 2, "system: the dry run removed nothing");
    spam(c, None, &["cache", "clean", "--yes"], 0, "system: root cleans the cache");
    c.check(cache.children(".")?.is_empty(), "system: the cache is empty");
    c.check(mode("/var/lib/spam/cache") == Some((0, 0o755)), "system: cache/ stays, root 0755");
    c.check(mode("/var/lib/spam/repositories/list.json") == Some((0, 0o644)), "system: the repository list stays");
    spam(c, None, &["check"], 0, "system: check after cache clean");
    spam(c, None, &["install", "hello@2"], 0, "system: install fetches into the cache again");
    c.check(cache.children(".")?.len() == 1, "system: one archive fetched again");
    spam(c, None, &["repo", "remove", NAME], 0, "system: root removes the repository");
    spam(c, None, &["info", "hello"], 0, "system: the installed package stays");
    Ok(())
}

fn test(c: &mut Checks) -> Result<()> {
    let home = fs::absolute("/home", true)?;
    home.mode(0o755)?;
    let guest = home.mkdir("guest")?;
    // SAFETY: root setup in QEMU only: the test account's private home.
    fs::cvt(unsafe { ffi::fchown(guest.0, GUEST, GUEST) })?;
    let now = fs::now()?;
    c.check(now > 1_700_000_000, "the guest clock is plausible");
    let digest = repository_files(now)?;
    user(c, &digest)?;
    system(c, &digest)?;
    Ok(())
}

fn selftest(_args: sloplibc::args::Args) -> i32 {
    // SAFETY: getpid has no arguments.
    if unsafe { ffi::getpid() } != 1 {
        let _ = errln!("spam-repo-selftest: QEMU PID 1 only");
        return 2;
    }
    let mut c = Checks { run: 0, failed: 0 };
    if let Err(e) = test(&mut c) {
        let _ = errln!("spam-repo-selftest: error {:?}", e);
        c.check(false, "integration setup or execution");
    }
    let _ = outln!(
        "spam-repo-selftest: {} ({} checks)",
        if c.failed == 0 { "PASS" } else { "FAIL" },
        c.run
    );
    // SAFETY: only PID 1 in the disposable test VM reaches this fixed poweroff.
    if unsafe { ffi::slop_reboot(ffi::SLOP_REBOOT_POWER_OFF) } != 0 {
        let _ = errln!("spam-repo-selftest: poweroff error");
    }
    loop {
        core::hint::spin_loop();
    }
}
