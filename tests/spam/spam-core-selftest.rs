//! QEMU-only PID 1 integration: execute the real CLI as uid/gid 1000, run an
//! installed original ELF, exercise reasons/queries/removal, then power off.
#![no_std]
#![no_main]
extern crate alloc;
use alloc::{ffi::CString, vec::Vec};
use sloplibc::{errln, ffi, outln};
use spam::{
    fs::{self, Error, Result},
    package,
};
#[path = "package-fixture.rs"]
mod fixture;
sloplibc::entry!(selftest);
/// Linux errno values not declared by the sloplibc FFI crate.
const EACCES: i32 = 13;
const ENOTDIR: i32 = 20;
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
        if outln!(
            "spam-core-selftest: {}: {}",
            if ok { "PASS" } else { "FAIL" },
            label
        )
        .is_err()
        {
            self.failed += 1;
        }
    }
}
fn spawn(program: &str, arguments: &[&str]) -> Result<i32> {
    spawn_with(Some(1000), program, arguments, &["HOME=/home/guest", "PATH=/bin"], None)
}
/// Run a program as `uid` (gid = uid; None keeps root) with `environment`. With
/// `search`, `program` is a bare name looked up in that PATH like execvp: each
/// entry in order, skipping entries where it is missing.
fn spawn_with(
    uid: Option<u32>,
    program: &str,
    arguments: &[&str],
    environment: &[&str],
    search: Option<&str>,
) -> Result<i32> {
    let mut candidates: Vec<CString> = Vec::new();
    match search {
        Some(path) => {
            for dir in path.split(':') {
                candidates.push(fs::cstr(&alloc::format!("{}/{}", dir, program))?);
            }
        }
        None => candidates.push(fs::cstr(program)?),
    }
    let mut strings: Vec<CString> = Vec::new();
    strings.push(fs::cstr(program)?);
    for arg in arguments {
        strings.push(fs::cstr(arg)?);
    }
    let mut pointers: Vec<*const ffi::c_char> = strings.iter().map(|s| s.as_ptr()).collect();
    pointers.push(core::ptr::null());
    let environment: Vec<CString> = environment
        .iter()
        .map(|e| fs::cstr(e))
        .collect::<Result<_>>()?;
    let mut env: Vec<*const ffi::c_char> = environment.iter().map(|s| s.as_ptr()).collect();
    env.push(core::ptr::null());
    // SAFETY: single-threaded test process; argv/env allocations stay alive in both processes.
    let pid = unsafe { ffi::fork() };
    if pid < 0 {
        return Err(Error::Io(ffi::errno()));
    }
    if pid == 0 {
        if let Some(uid) = uid {
            // SAFETY: this is a disposable QEMU child; drop group then user before exec.
            if unsafe { ffi::setgid(uid) } != 0 || unsafe { ffi::setuid(uid) } != 0 {
                // SAFETY: terminate only this failed test child, without parent cleanup.
                unsafe { ffi::_exit(126) };
            }
        }
        for candidate in &candidates {
            // SAFETY: program/argv/env strings are terminated, pointer arrays end in NULL.
            unsafe { ffi::execve(candidate.as_ptr(), pointers.as_ptr(), env.as_ptr()) };
            if !matches!(ffi::errno(), ffi::ENOENT | ENOTDIR | EACCES) {
                break;
            }
        }
        // SAFETY: exec failed; end only this test child.
        unsafe { ffi::_exit(127) };
    }
    let mut status = 0;
    loop {
        // SAFETY: wait only for our child; status points to writable memory.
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
fn command(c: &mut Checks, args: &[&str], expected: i32, label: &str) {
    let mut all = args.to_vec();
    all.extend_from_slice(&["--root", "/home/guest/state"]);
    let status = spawn("/bin/spam", &all);
    c.check(
        matches!(status,Ok(s) if s&0x7f==0 && (s>>8)&255==expected),
        label,
    );
    if !matches!(status,Ok(s) if s&0x7f==0 && (s>>8)&255==expected) {
        let _ = errln!("spam-core-selftest: status {:?}", status);
    }
}
fn test(c: &mut Checks) -> Result<()> {
    let home = fs::absolute("/home", true)?;
    home.mode(0o755)?;
    let guest = home.mkdir("guest")?;
    // SAFETY: root setup inside QEMU only; give the test account its private home.
    fs::cvt(unsafe { ffi::fchown(guest.0, 1000, 1000) })?;
    let input = fs::absolute("/input", true)?;
    let payload = fs::read_external("/bin/slophello", 1024 * 1024, false)?;
    let mut entries = fixture::entries();
    entries[1].content = package::Content::File(payload.clone());
    let raw = package::build(fixture::METADATA, &entries, &fixture::SEED)?;
    input.write_new("package.slpkg", &raw)?;
    input.write_new("key.pub", &package::public_key(&fixture::SEED))?;
    let mut bad = raw.clone();
    let last = bad.len() - 1;
    bad[last] ^= 1;
    input.write_new("bad.slpkg", &bad)?;
    for name in ["package.slpkg", "key.pub", "bad.slpkg"] {
        input.open(name, 0)?.mode(0o644)?;
    }
    let metadata = fixture::METADATA.replace("runtime = []", "runtime = ['dep@>=1.0.0']");
    input.write_new(
        "dependent.slpkg",
        &package::build(&metadata, &entries, &fixture::SEED)?,
    )?;
    let dep_meta = fixture::METADATA.replace("name = 'fixture'", "name = 'dep'");
    let mut dep_entries = fixture::entries();
    dep_entries.truncate(2);
    dep_entries[1].path = "bin/dep".into();
    input.write_new(
        "dep.slpkg",
        &package::build(&dep_meta, &dep_entries, &fixture::SEED)?,
    )?;
    input.open("dependent.slpkg", 0)?.mode(0o644)?;
    input.open("dep.slpkg", 0)?.mode(0o644)?;
    // Stage 8 #7: a second version of the same original ELF fixture.
    let second = package::build(
        &fixture::METADATA.replace("version = '1.2.3'", "version = '2.0.0'"),
        &entries,
        &fixture::SEED,
    )?;
    input.write_new("second.slpkg", &second)?;
    input.open("second.slpkg", 0)?.mode(0o644)?;
    let digests = [
        spam::database::hex(&package::sha256(&raw)),
        spam::database::hex(&package::sha256(&second)),
    ];
    let engines = alias_fixtures(&input, &payload)?;
    input.mode(0o755)?;
    // Reproduce PR #100's CI mount: uid 1001 owns a searchable 0755 ancestor
    // above uid 1000's private directory. Neither state nor keys may trust it.
    let foreign = fs::absolute("/foreign-workspace", true)?;
    let private = foreign.mkdir("private")?;
    private.write_new("key.pub", &package::public_key(&fixture::SEED))?;
    private.open("key.pub", 0)?.mode(0o644)?;
    // SAFETY: change only disposable fixture directories in this QEMU guest.
    fs::cvt(unsafe { ffi::fchown(private.0, 1000, 1000) })?;
    // SAFETY: the foreign uid models the CI workspace owner, not the test caller.
    fs::cvt(unsafe { ffi::fchown(foreign.0, 1001, 1001) })?;
    foreign.mode(0o755)?;
    c.check(
        spawn(
            "/bin/spam",
            &[
                "list",
                "--json",
                "--root",
                "/foreign-workspace/private/state",
            ],
        )? == 1 << 8,
        "foreign-owned workspace ancestor is refused despite a private leaf",
    );
    command(
        c,
        &[
            "install",
            "/input/package.slpkg",
            "--key",
            "/foreign-workspace/private/key.pub",
        ],
        1,
        "foreign-owned key ancestor is refused",
    );
    c.check(
        private.children(".")? == ["key.pub"],
        "foreign workspace refusal creates no package state",
    );
    command(
        c,
        &["list", "--json"],
        0,
        "ordinary user starts with an empty database",
    );
    command(
        c,
        &["install", "/input/package.slpkg", "--key", "/input/key.pub"],
        0,
        "ordinary user installs a signed local package",
    );
    command(
        c,
        &["list", "--json"],
        0,
        "list reads the published database",
    );
    command(
        c,
        &["owns", "bin/hello"],
        0,
        "owns finds the installed file",
    );
    command(c, &["files", "fixture"], 0, "files lists active paths");
    command(
        c,
        &["verify", "fixture"],
        0,
        "verify checks installed bytes and profile links",
    );
    command(c, &["check"], 0, "check validates the complete state");
    let status = spawn("/home/guest/state/profiles/default/current/tree/bin/hello", &[])?;
    c.check(status == 0, "ordinary user runs the installed original ELF");
    command(
        c,
        &["mark-dependency", "fixture"],
        0,
        "mark dependency publishes atomically",
    );
    command(
        c,
        &["protect", "fixture"],
        0,
        "protect retains the underlying reason",
    );
    command(
        c,
        &["info", "fixture", "--json"],
        0,
        "info exposes reason and protection",
    );
    command(
        c,
        &["unprotect", "fixture"],
        0,
        "unprotect publishes atomically",
    );
    command(
        c,
        &["mark-explicit", "fixture"],
        0,
        "mark explicit publishes atomically",
    );
    command(
        c,
        &["remove", "fixture", "--dry-run"],
        0,
        "dry-run remove succeeds without publication",
    );
    c.check(
        spawn("/home/guest/state/profiles/default/current/tree/bin/hello", &[])? == 0,
        "dry-run preserves the executable",
    );
    command(
        c,
        &["install", "/input/bad.slpkg", "--key", "/input/key.pub"],
        1,
        "tampered package is refused",
    );
    command(
        c,
        &["check"],
        0,
        "tampering leaves the active generation intact",
    );
    command(
        c,
        &[
            "install",
            "--system",
            "/input/package.slpkg",
            "--key",
            "/input/key.pub",
        ],
        1,
        "ordinary user cannot request system installation (permission, exit 1)",
    );
    command(
        c,
        &["remove", "fixture"],
        0,
        "remove publishes an empty profile",
    );
    command(
        c,
        &["list", "--json"],
        0,
        "list reads the empty replacement generation",
    );
    command(
        c,
        &["check"],
        0,
        "empty profile and database remain consistent",
    );
    command(
        c,
        &["verify", "fixture"],
        1,
        "removed package is not reported as installed",
    );
    c.check(
        spawn("/home/guest/state/profiles/default/current/tree/bin/hello", &[])? == 127 << 8,
        "removed executable is no longer active",
    );
    command(
        c,
        &[
            "install",
            "/input/dependent.slpkg",
            "--with",
            "/input/dep.slpkg",
            "--key",
            "/input/key.pub",
        ],
        0,
        "recursive signed dependency install as ordinary user",
    );
    command(
        c,
        &["deps", "fixture", "--json"],
        0,
        "dependency closure reconstructed from signed archives",
    );
    command(
        c,
        &["rdeps", "dep", "--json"],
        0,
        "reverse dependency closure as ordinary user",
    );
    command(
        c,
        &["graph", "fixture", "--json"],
        0,
        "profile dependency graph as ordinary user",
    );
    command(
        c,
        &["remove", "dep"],
        1,
        "removal cannot break a dependency",
    );
    command(
        c,
        &["remove", "fixture"],
        0,
        "explicit removal leaves the dependency installed",
    );
    command(
        c,
        &["verify", "dep"],
        0,
        "dependency stays active until autoremove",
    );
    command(
        c,
        &["autoremove", "--dry-run"],
        0,
        "autoremove can preview the complete graph",
    );
    command(
        c,
        &["verify", "dep"],
        0,
        "autoremove dry run preserves dependency",
    );
    command(
        c,
        &["autoremove"],
        0,
        "autoremove publishes unused dependencies together",
    );
    command(
        c,
        &["verify", "dep"],
        1,
        "unused dependency no longer active",
    );
    command(
        c,
        &["check"],
        0,
        "graph and generation consistent after autoremove",
    );
    versions(c, &digests)?;
    alias_trees(c, &engines)?;
    env_shell(c)?;
    let path = fs::cstr("/var/lib/spam")?;
    let mut stat = core::mem::MaybeUninit::uninit();
    // SAFETY: fixed read-only lookup in the disposable guest.
    let rc = unsafe { ffi::fstatat(ffi::AT_FDCWD, path.as_ptr(), stat.as_mut_ptr(), 0x100) };
    c.check(
        rc == -1 && ffi::errno() == ffi::ENOENT,
        "user operations did not create system package state",
    );
    system(c)?;
    root_user_scope(c)?;
    setuid_copies(c)?;
    foreign_homes(c)?;
    Ok(())
}
/// Stage 8 #12 part 5 (D-136): `spam env shell NAME` as uid/gid 1000 replaces
/// itself with the real slopsh, whose PATH has the profile's programs first and
/// whose SPAM_ENV names the profile; the shell's exit status is spam's.
fn env_shell(c: &mut Checks) -> Result<()> {
    let key = "/input/key.pub";
    command(c, &["profile", "create", "envwork"], 0, "env shell: create a named profile");
    command(
        c,
        &["install", "/input/package.slpkg", "--key", key, "--profile", "envwork"],
        0,
        "env shell: install a program into it",
    );
    let script = "hello || exit 9\n\
case $SPAM_ENV:$PATH in envwork:/home/guest/state/profiles/envwork/current/tree/bin:/bin) exit 5 ;; esac\n\
exit 6\n";
    let input = fs::absolute("/input", false)?;
    input.write_new("env-shell.sh", script.as_bytes())?;
    let env = ["HOME=/home/guest", "PATH=/bin", "SHELL=/bin/slopsh"];
    let args = ["env", "shell", "envwork", "--root", "/home/guest/state"];
    let got = spawn_stdin(1000, "/bin/spam", &args, &env, "/input/env-shell.sh")?;
    c.check(
        got & 0x7f == 0 && (got >> 8) & 255 == 5,
        "env shell: slopsh runs the profile's program through PATH, sees SPAM_ENV, and its status is spam's",
    );
    if got & 0x7f != 0 || (got >> 8) & 255 != 5 {
        let _ = errln!("spam-core-selftest: env shell status {}", got);
    }
    let nested = ["HOME=/home/guest", "PATH=/bin", "SHELL=/bin/slopsh", "SPAM_ENV=envwork"];
    let got = spawn_stdin(1000, "/bin/spam", &args, &nested, "/input/env-shell.sh")?;
    c.check(got & 0x7f == 0 && (got >> 8) & 255 == 1, "env shell: refused inside another env shell");
    Ok(())
}
/// Run `program` as `uid` with stdin read from `stdin` (opened as root first).
fn spawn_stdin(uid: u32, program: &str, arguments: &[&str], environment: &[&str], stdin: &str) -> Result<i32> {
    let input = fs::cstr(stdin)?;
    let mut strings: Vec<CString> = alloc::vec![fs::cstr(program)?];
    for arg in arguments {
        strings.push(fs::cstr(arg)?);
    }
    let mut pointers: Vec<*const ffi::c_char> = strings.iter().map(|s| s.as_ptr()).collect();
    pointers.push(core::ptr::null());
    let environment: Vec<CString> = environment.iter().map(|e| fs::cstr(e)).collect::<Result<_>>()?;
    let mut env: Vec<*const ffi::c_char> = environment.iter().map(|s| s.as_ptr()).collect();
    env.push(core::ptr::null());
    // SAFETY: single-threaded test process; argv/env allocations stay alive in both processes.
    let pid = unsafe { ffi::fork() };
    if pid < 0 {
        return Err(Error::Io(ffi::errno()));
    }
    if pid == 0 {
        // SAFETY: a disposable QEMU child: the lowest free descriptor after
        // closing 0 becomes stdin; then drop group and user before exec.
        unsafe {
            ffi::close(0);
            if ffi::openat(ffi::AT_FDCWD, input.as_ptr(), 0) != 0 || ffi::setgid(uid) != 0 || ffi::setuid(uid) != 0 {
                ffi::_exit(126);
            }
            ffi::execve(strings[0].as_ptr(), pointers.as_ptr(), env.as_ptr());
            ffi::_exit(127);
        }
    }
    let mut status = 0;
    loop {
        // SAFETY: wait only for our child; status points to writable memory.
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
/// The active tree's link for bin/hello, read as root without following it.
fn active_hello() -> Option<alloc::string::String> {
    fs::Fd(ffi::AT_FDCWD)
        .readlink("/home/guest/state/profiles/default/current/tree/bin/hello")
        .ok()
}
/// Stage 8 #7 as uid/gid 1000: two versions side by side, alias paths, `use`,
/// pin and removal of both.
fn versions(c: &mut Checks, digests: &[alloc::string::String; 2]) -> Result<()> {
    let key = "/input/key.pub";
    command(c, &["install", "/input/package.slpkg", "--key", key], 0, "install version 1.2.3");
    command(c, &["install", "/input/second.slpkg", "--key", key], 0, "install version 2.0.0 beside it");
    command(c, &["versions", "fixture", "--json"], 0, "versions lists both and the aliases");
    for alias in ["fixture@1", "fixture@2", "fixture@1.2.3", "fixture"] {
        let path = alloc::format!("/home/guest/state/profiles/default/current/aliases/{}/bin/hello", alias);
        c.check(spawn(&path, &[])? == 0, "ordinary user runs a version through its alias");
    }
    c.check(
        active_hello().is_some_and(|l| l.contains(digests[1].as_str())),
        "the explicit second version is the active default",
    );
    command(c, &["use", "fixture@1"], 0, "use switches the default version");
    c.check(
        active_hello().is_some_and(|l| l.contains(digests[0].as_str())),
        "current/tree/bin/hello now belongs to version 1.2.3",
    );
    command(c, &["current", "fixture"], 0, "current prints the default");
    command(c, &["pin", "fixture@1.2.3"], 0, "pin holds the default");
    command(c, &["use", "fixture@2"], 1, "use is refused while pinned");
    command(c, &["remove", "fixture@1.2.3"], 1, "the pinned version cannot be removed");
    command(c, &["unpin", "fixture"], 0, "unpin clears the hold");
    command(c, &["remove", "fixture"], 1, "bare remove with two versions is ambiguous");
    command(c, &["remove", "fixture@1.2.3"], 0, "remove the default version");
    c.check(
        active_hello().is_some_and(|l| l.contains(digests[1].as_str())),
        "the remaining version becomes the default",
    );
    command(c, &["pin", "fixture"], 0, "pin the only remaining version");
    command(c, &["remove", "fixture"], 1, "a pinned only version cannot be removed");
    command(c, &["remove", "fixture@2.0.0"], 1, "nor by its exact version");
    command(c, &["unpin", "fixture"], 0, "unpin before removing it");
    command(c, &["remove", "fixture@2.0.0"], 0, "remove the second version");
    command(c, &["check"], 0, "state and aliases consistent after removing both");
    c.check(
        spawn("/home/guest/state/profiles/default/current/aliases/fixture@2/bin/hello", &[])? == 127 << 8,
        "removed versions are no longer reachable through aliases",
    );
    Ok(())
}
/// The PATH `login` gives guest (D-093 decision 11, slopauth/src/auth.c).
const LOGIN_PATH: &str =
    "/home/guest/.local/bin:/var/lib/spam/profiles/default/current/tree/bin:/bin";
const ROOT_ENV: [&str; 2] = ["HOME=/root-home-unused", "PATH=/bin"];
const GUEST_ENV: [&str; 2] = ["HOME=/home/guest", "PATH=/bin"];
fn status(code: i32) -> i32 {
    code << 8
}
/// Run /bin/spam as root (uid None) or guest with that account's environment.
fn spam_as(c: &mut Checks, uid: Option<u32>, args: &[&str], expected: i32, label: &str) {
    let env: &[&str] = if uid.is_some() { &GUEST_ENV } else { &ROOT_ENV };
    let got = spawn_with(uid, "/bin/spam", args, env, None);
    let ok = matches!(got, Ok(s) if s == status(expected));
    c.check(ok, label);
    if !ok {
        let _ = errln!("spam-core-selftest: status {:?}", got);
    }
}
fn mode_of(path: &str) -> Option<(u32, u32)> {
    let path = fs::cstr(path).ok()?;
    let mut st = core::mem::MaybeUninit::<ffi::Stat>::zeroed();
    // SAFETY: terminated path, st has the C stat layout; no-follow lookup.
    if unsafe { ffi::fstatat(ffi::AT_FDCWD, path.as_ptr(), st.as_mut_ptr(), 0x100) } != 0 {
        return None;
    }
    // SAFETY: fstatat succeeded.
    let st = unsafe { st.assume_init() };
    Some((st.st_uid, st.st_mode & 0o7777))
}
/// A recursive listing of /var/lib/spam (path, mode, link text) as root, to
/// prove an ordinary user's operations change nothing there.
fn system_snapshot(dir: &fs::Fd, prefix: &str, out: &mut Vec<alloc::string::String>) -> Result<()> {
    for name in dir.children(".")? {
        let st = fs::lstat(dir, &name)?;
        let path = alloc::format!("{}/{}", prefix, name);
        let link = if st.st_mode & ffi::S_IFMT == ffi::S_IFLNK {
            dir.readlink(&name)?
        } else {
            alloc::string::String::new()
        };
        out.push(alloc::format!("{} {:o} {} {}", path, st.st_mode, st.st_uid, link));
        if st.st_mode & ffi::S_IFMT == ffi::S_IFDIR {
            system_snapshot(&dir.dir(&name)?, &path, out)?;
        }
    }
    Ok(())
}
fn snapshot_var() -> Result<Vec<alloc::string::String>> {
    let mut out = Vec::new();
    system_snapshot(&fs::absolute("/var/lib/spam", false)?, "", &mut out)?;
    Ok(out)
}
/// A child as guest tries to create an entry in a system state directory.
fn guest_can_write(dir: &str) -> Result<bool> {
    // SAFETY: disposable QEMU child; it only drops privileges and tries one mkdir.
    let pid = unsafe { ffi::fork() };
    if pid < 0 {
        return Err(Error::Io(ffi::errno()));
    }
    if pid == 0 {
        let path = fs::cstr(&alloc::format!("{}/intruder", dir)).unwrap_or_default();
        // SAFETY: drop to guest, then one mkdir; the child ends with _exit.
        let code = unsafe {
            if ffi::setgid(1000) != 0 || ffi::setuid(1000) != 0 {
                126
            } else if ffi::mkdirat(ffi::AT_FDCWD, path.as_ptr(), 0o777) == 0 {
                0
            } else {
                1
            }
        };
        // SAFETY: end only this child.
        unsafe { ffi::_exit(code) };
    }
    let mut st = 0;
    // SAFETY: wait for our child.
    while unsafe { ffi::waitpid(pid, &mut st, 0) } != pid {
        if ffi::errno() != ffi::EINTR {
            return Err(Error::Io(ffi::errno()));
        }
    }
    Ok(st == 0)
}
/// Stage 8 #8 (D-093): the system scope as root, used by an ordinary user
/// through login's PATH; the user's own install shadows it and changes nothing
/// outside the user's home.
fn system(c: &mut Checks) -> Result<()> {
    let input = fs::absolute("/input", false)?;
    let meta = |name: &str, version: &str| {
        fixture::METADATA
            .replace("name = 'fixture'", &alloc::format!("name = '{}'", name))
            .replace("version = '1.2.3'", &alloc::format!("version = '{}'", version))
    };
    let hello = fs::read_external("/bin/slophello", 1024 * 1024, false)?;
    let spam_binary = fs::read_external("/bin/spam", 8 * 1024 * 1024, false)?;
    let tool = |payload: &[u8], file_mode: u32, dir_mode: u32| {
        let mut e = fixture::entries();
        e.truncate(3); // bin, bin/hello, bin/link: no owner-only "empty" file
        e[0].mode = dir_mode;
        e[1].mode = file_mode;
        e[1].content = package::Content::File(payload.to_vec());
        e
    };
    for (file, name, version, entries) in [
        ("sys.slpkg", "tool", "1.0.0", tool(&hello, 0o755, 0o755)),
        ("sys2.slpkg", "other", "1.0.0", {
            let mut e = tool(&hello, 0o755, 0o755);
            e.truncate(2);
            e[1].path = "bin/other".into();
            e
        }),
        ("private.slpkg", "private", "1.0.0", tool(&hello, 0o700, 0o755)),
        ("privdir.slpkg", "privdir", "1.0.0", tool(&hello, 0o755, 0o750)),
        ("writable.slpkg", "writable", "1.0.0", tool(&hello, 0o775, 0o755)),
        ("writabledir.slpkg", "writabledir", "1.0.0", tool(&hello, 0o755, 0o775)),
        ("sys3.slpkg", "third", "1.0.0", {
            let mut e = tool(&hello, 0o755, 0o755);
            e.truncate(2);
            e[1].path = "bin/third".into();
            e
        }),
        ("usertool.slpkg", "tool", "2.0.0", tool(&spam_binary, 0o755, 0o755)),
        ("needsother.slpkg", "needsother", "1.0.0", {
            let mut e = tool(&hello, 0o755, 0o755);
            e.truncate(2);
            e[1].path = "bin/needsother".into();
            e
        }),
    ] {
        let metadata = meta(name, version);
        let metadata = if name == "needsother" {
            metadata.replace("runtime = []", "runtime = ['other']")
        } else {
            metadata
        };
        input.write_new(file, &package::build(&metadata, &entries, &fixture::SEED)?)?;
        input.open(file, 0)?.mode(0o644)?;
    }
    let key = "/input/key.pub";
    // As root: --system installs for every user under /var/lib/spam.
    spam_as(c, None, &["install", "/input/sys.slpkg", "--key", key, "--system"], 0,
        "root installs into the system scope with --system");
    spam_as(c, None, &["install", "/input/sys2.slpkg", "--key", key], 0,
        "root without a scope flag uses the system scope");
    spam_as(c, None, &["list", "--json"], 0, "root lists the system scope");
    spam_as(c, None, &["check", "--system"], 0, "system state is consistent");
    spam_as(c, None, &["verify", "tool"], 0, "system package verifies");
    c.check(mode_of("/root-home-unused").is_none(), "the system scope does not use root's HOME");
    for (path, expected) in [
        ("/var", (0, 0o755)),
        ("/var/lib", (0, 0o755)),
        ("/var/lib/spam", (0, 0o755)),
        ("/var/lib/spam/.lock", (0, 0o600)),
        ("/var/lib/spam/store", (0, 0o755)),
        ("/var/lib/spam/profiles", (0, 0o755)),
        ("/var/lib/spam/profiles/default", (0, 0o755)),
        ("/var/lib/spam/profiles/default/generations", (0, 0o755)),
        ("/var/lib/spam/profiles/default/current/tree", (0, 0o755)),
        ("/var/lib/spam/profiles/default/current/aliases", (0, 0o755)),
        ("/var/lib/spam/profiles/default/current/database.json", (0, 0o644)),
        ("/var/lib/spam/profiles/default/current/previous.json", (0, 0o644)),
    ] {
        c.check(mode_of(path) == Some(expected), "system state is root-owned, readable, writable only by root");
    }
    let digest = spam::database::hex(&package::sha256(&fs::read_external(
        "/input/sys.slpkg",
        package::MAX_PACKAGE,
        false,
    )?));
    c.check(
        mode_of(&alloc::format!("/var/lib/spam/store/{}/root", digest)) == Some((0, 0o755))
            && mode_of(&alloc::format!("/var/lib/spam/store/{}/package.slpkg", digest)) == Some((0, 0o644)),
        "system store objects are searchable and readable by everyone",
    );
    c.check(mode_of("/home/guest/.local/bin/hello").is_none(), "system installs link nothing into a home");
    // Decision 10: entries not readable by everyone (or writable by others) are refused.
    let before = snapshot_var()?;
    for (file, label) in [
        ("/input/private.slpkg", "a system package with an owner-only file is refused"),
        ("/input/privdir.slpkg", "a system package with a non-searchable directory is refused"),
        ("/input/writable.slpkg", "a system package with a group-writable file is refused"),
        ("/input/writabledir.slpkg", "a system package with a group-writable directory is refused"),
    ] {
        spam_as(c, None, &["install", file, "--key", key, "--system"], 1, label);
    }
    c.check(snapshot_var()? == before, "refused system installs change nothing");
    spam_as(c, None, &["profile", "create", "tools"], 0, "root creates a named system profile");
    c.check(
        mode_of("/var/lib/spam/profiles/tools") == Some((0, 0o755)),
        "a system profile directory is 0755 root",
    );
    // As an ordinary user: the program is found through login's PATH.
    let guest_path = alloc::format!("PATH={}", LOGIN_PATH);
    let env = ["HOME=/home/guest", guest_path.as_str()];
    let run_hello = || spawn_with(Some(1000), "hello", &[], &env, Some(LOGIN_PATH));
    c.check(run_hello()? == 0, "an ordinary user runs the system program through login's PATH");
    c.check(
        spawn_with(Some(1000), "other", &[], &env, Some(LOGIN_PATH))? == 0,
        "the root-without-flag install is on everyone's PATH too",
    );
    let before = snapshot_var()?;
    spam_as(c, Some(1000), &["install", "/input/sys.slpkg", "--key", key, "--system"], 1,
        "--system is refused for an ordinary user");
    spam_as(c, Some(1000), &["remove", "tool", "--system"], 1,
        "an ordinary user cannot remove a system package");
    for dir in ["/var/lib/spam", "/var/lib/spam/profiles/default", "/var/lib/spam/store",
                "/var/lib/spam/profiles/default/current/tree/bin"] {
        c.check(!guest_can_write(dir)?, "an ordinary user cannot write system state");
    }
    // The user's own install lands in their home and shadows the system one.
    spam_as(c, Some(1000), &["install", "/input/usertool.slpkg", "--key", key], 0,
        "an ordinary user installs into their own scope (no flag, no --root)");
    c.check(
        fs::Fd(ffi::AT_FDCWD).readlink("/home/guest/.local/bin/hello").ok().as_deref()
            == Some("/home/guest/.local/share/spam/profiles/default/current/tree/bin/hello"),
        "the user's program is linked into ~/.local/bin",
    );
    c.check(
        mode_of("/home/guest/.local/bin").is_some_and(|(uid, _)| uid == 1000),
        "~/.local/bin belongs to the user",
    );
    // The user's hello is a copy of spam: with no arguments it exits 2 (usage);
    // the system's hello is slophello and exits 0.
    c.check(run_hello()? == status(2), "~/.local/bin shadows the system profile on PATH");
    c.check(
        spawn_with(Some(1000), "/var/lib/spam/profiles/default/current/tree/bin/hello", &[], &env, None)? == 0,
        "the system program is still there",
    );
    spam_as(c, Some(1000), &["list", "--json"], 0, "the user's scope lists only their package");
    spam_as(c, Some(1000), &["remove", "other"], 1,
        "a system package is not visible in the user scope (decision 8)");
    spam_as(c, Some(1000), &["install", "/input/needsother.slpkg", "--key", key], 1,
        "a requirement satisfied only in the system scope is not satisfied (decision 8)");
    spam_as(c, Some(1000), &["check"], 0, "user scope consistent");
    spam_as(c, Some(1000), &["remove", "tool"], 0, "the user removes their package");
    c.check(mode_of("/home/guest/.local/bin/hello").is_none(), "the user's link is removed");
    c.check(run_hello()? == 0, "the system program is found again");
    c.check(snapshot_var()? == before, "nothing in /var/lib/spam changed during the user's operations");
    system_reader(c)?;
    system_aliases(c)?;
    system_history(c)?;
    Ok(())
}
/// Stage 8 #12 part 1 (D-131) in the system scope: an ordinary user reads the
/// history without the lock and cannot roll back or clean; root rolls back,
/// undoes the rollback and cleans, and the state stays consistent.
fn system_history(c: &mut Checks) -> Result<()> {
    let before = snapshot_var()?;
    spam_as(c, Some(1000), &["history", "--system", "--json"], 0, "an ordinary user reads the system history");
    spam_as(c, Some(1000), &["transaction", "list", "--system"], 0, "an ordinary user reads the system transaction list");
    spam_as(c, Some(1000), &["rollback", "--system"], 1, "an ordinary user cannot roll the system scope back");
    spam_as(c, Some(1000), &["rollback", "--system", "--dry-run"], 1, "nor preview a system rollback");
    spam_as(c, Some(1000), &["clean", "--system", "--yes"], 1, "an ordinary user cannot clean the system scope");
    c.check(snapshot_var()? == before, "the user's history commands change nothing in /var/lib/spam");
    spam_as(c, None, &["rollback", "--system"], 0, "root rolls the system scope back one step");
    spam_as(c, None, &["check", "--system"], 0, "the system state is consistent after the rollback");
    spam_as(c, None, &["rollback"], 0, "root undoes the rollback (root without a flag: system scope)");
    spam_as(c, None, &["clean", "--system"], 1, "clean without --yes is refused");
    let generations = "/var/lib/spam/profiles/default/generations";
    let count = || fs::absolute(generations, false).and_then(|d| d.children(".")).map(|n| n.len()).ok();
    let before_clean = count();
    spam_as(c, None, &["clean", "--system", "--yes"], 0, "root cleans the system scope's old states");
    let after_clean = count();
    c.check(
        matches!((before_clean, after_clean), (Some(b), Some(a)) if a < b),
        "clean removed at least one of the system scope's old states",
    );
    if !matches!((before_clean, after_clean), (Some(b), Some(a)) if a < b) {
        let _ = errln!("spam-core-selftest: generations before clean {:?}, after {:?}", before_clean, after_clean);
    }
    spam_as(c, None, &["check", "--system"], 0, "the system state is consistent after clean");
    spam_as(c, None, &["verify", "launch@1.0.0", "--system"], 0, "a kept package still verifies after clean");
    c.check(
        mode_of("/var/lib/spam/profiles/default/generations") == Some((0, 0o755)),
        "clean leaves the system generations directory root-owned 0755",
    );
    Ok(())
}
/// D-090 alias trees in the system scope (D-093): root installs the PR #106
/// review shape; the trees are root-owned 0755 directories linking into the
/// shared store, and an ordinary user runs a link into a dependency through
/// every alias and validates the trees read-only, without the lock.
fn system_aliases(c: &mut Checks) -> Result<()> {
    let key = "/input/key.pub";
    let aliases = "/var/lib/spam/profiles/default/current/aliases";
    spam_as(c, None, &["install", "/input/launch1.slpkg", "--with", "/input/engine1.slpkg", "--key", key, "--system"], 0,
        "root installs launch with its engine into the system scope");
    spam_as(c, None, &["install", "/input/launch2.slpkg", "--with", "/input/engine2.slpkg", "--key", key], 0,
        "root installs the second launch and engine");
    for alias in ["launch@1.0.0", "launch@2.0.0", "engine@1.0.0"] {
        c.check(
            mode_of(&alloc::format!("{}/{}", aliases, alias)) == Some((0, 0o755)),
            "a system alias tree is a root-owned 0755 directory",
        );
    }
    c.check(
        fs::Fd(ffi::AT_FDCWD)
            .readlink(&alloc::format!("{}/launch@1.0.0/lib/engine", aliases))
            .ok()
            .is_some_and(|l| l.starts_with("/var/lib/spam/store/")),
        "a system alias tree links into the scope's shared store",
    );
    let before = snapshot_var()?;
    let env = ["HOME=/home/guest", "PATH=/bin"];
    for alias in ["launch@1.0.0", "launch@1", "launch@2.0.0", "launch"] {
        let path = alloc::format!("{}/{}/bin/launch", aliases, alias);
        c.check(
            spawn_with(Some(1000), &path, &[], &env, None)? == 0,
            "an ordinary user runs a system link into a dependency through its alias",
        );
    }
    for args in [
        &["verify", "launch@1.0.0", "--system"][..],
        &["verify", "engine@2.0.0", "--system"],
        &["versions", "launch", "--system", "--json"],
        &["check", "--system", "--json"],
    ] {
        spam_as(c, Some(1000), args, 0, "an ordinary user validates system alias trees read-only");
    }
    c.check(snapshot_var()? == before, "validating system alias trees changed nothing");
    spam_as(c, None, &["check"], 0, "root's check passes with system alias trees");
    Ok(())
}
/// D-093 answer I: an ordinary user may run read-only queries against the
/// system scope; they never write, never need the root-only lock and answer
/// from one generation, also while root holds the lock during a mutation.
/// Every change stays refused.
fn system_reader(c: &mut Checks) -> Result<()> {
    let key = "/input/key.pub";
    let hello = "/var/lib/spam/profiles/default/current/tree/bin/hello";
    let queries: [&[&str]; 14] = [
        &["list", "--system", "--json"],
        &["list", "--system"],
        &["info", "tool", "--system"],
        &["files", "tool", "--system"],
        &["owns", hello, "--system"],
        &["versions", "tool", "--system"],
        &["current", "tool", "--system"],
        &["deps", "tool", "--system"],
        &["rdeps", "tool", "--system"],
        &["graph", "tool", "--system"],
        &["verify", "tool", "--system"],
        &["check", "--system", "--json"],
        &["profile", "list", "--system"],
        &["list", "--system", "--profile", "tools"],
    ];
    let before = snapshot_var()?;
    for args in queries {
        spam_as(c, Some(1000), args, 0, "an ordinary user runs a read-only system query");
    }
    for args in [
        &["install", "/input/sys3.slpkg", "--key", key, "--system"][..],
        &["install", "/input/sys3.slpkg", "--key", key, "--system", "--dry-run"],
        &["mark-dependency", "tool", "--system"],
        &["autoremove", "--system"],
        &["profile", "create", "mine", "--system"],
        &["profile", "remove", "tools", "--system"],
    ] {
        spam_as(c, Some(1000), args, 1, "every system change stays refused for an ordinary user");
    }
    c.check(snapshot_var()? == before, "system queries by an ordinary user change nothing");
    // Root holds the scope lock and has a pending pointer, as in the middle of
    // a mutation: the user's queries answer from the active generation.
    let lock = fs::absolute("/var/lib/spam", false)?.open(".lock", ffi::O_RDWR)?;
    // SAFETY: lock is an open regular file; LOCK_EX|LOCK_NB never blocks.
    c.check(unsafe { ffi::flock(lock.0, 6) } == 0, "root holds the system lock");
    let profile = fs::absolute("/var/lib/spam/profiles/default", false)?;
    profile.link("current.next", "generations/g-00000000000000000000000000000000")?;
    let before = snapshot_var()?;
    for args in [&["list", "--system"][..], &["info", "tool", "--system"], &["verify", "tool", "--system"],
                 &["check", "--system"], &["profile", "list", "--system"]] {
        spam_as(c, Some(1000), args, 0, "a system query works while root holds the lock");
    }
    spam_as(c, Some(1000), &["info", "third", "--system"], 1, "the query answers from the active generation");
    spam_as(c, None, &["list"], 1, "root's own query waits for the lock (busy)");
    c.check(snapshot_var()? == before, "the user's check repaired nothing (read-only)");
    drop(lock);
    spam_as(c, None, &["check"], 0, "root's check recovers the pending pointer");
    c.check(mode_of("/var/lib/spam/profiles/default/current.next").is_none(), "pending pointer removed by root");
    spam_as(c, None, &["install", "/input/sys3.slpkg", "--key", key], 0, "root installs another system package");
    let before = snapshot_var()?;
    spam_as(c, Some(1000), &["info", "third", "--system"], 0, "the user sees root's new package");
    spam_as(c, Some(1000), &["check", "--system"], 0, "the user checks the new generation");
    c.check(snapshot_var()? == before, "nothing in /var/lib/spam changed by the user's queries");
    spam_as(c, None, &["remove", "third"], 0, "root removes it again");
    Ok(())
}
/// Run spam as root with a chosen HOME.
fn spam_root_home(c: &mut Checks, home: &str, args: &[&str], expected: i32, label: &str) {
    let home = alloc::format!("HOME={}", home);
    let got = spawn_with(None, "/bin/spam", args, &[home.as_str(), "PATH=/bin"], None);
    let ok = matches!(got, Ok(s) if s == status(expected));
    c.check(ok, label);
    if !ok {
        let _ = errln!("spam-core-selftest: status {:?}", got);
    }
}
/// Run a program as guest with a chosen HOME.
fn guest_home(c: &mut Checks, program: &str, home: &str, args: &[&str], expected: i32, label: &str) {
    let home = alloc::format!("HOME={}", home);
    let got = spawn_with(Some(1000), program, args, &[home.as_str(), "PATH=/bin"], None);
    let ok = matches!(got, Ok(s) if s == status(expected));
    c.check(ok, label);
    if !ok {
        let _ = errln!("spam-core-selftest: status {:?}", got);
    }
}
/// D-093 answer J: --user as root is root's own user scope under root's HOME;
/// it never touches /var/lib/spam.
fn root_user_scope(c: &mut Checks) -> Result<()> {
    let key = "/input/key.pub";
    let roothome = fs::absolute("/roothome", true)?;
    roothome.mode(0o700)?;
    let before = snapshot_var()?;
    spam_root_home(c, "/roothome", &["install", "/input/usertool.slpkg", "--key", key, "--user"], 0,
        "root installs into its own user scope with --user");
    c.check(
        fs::Fd(ffi::AT_FDCWD).readlink("/roothome/.local/bin/hello").ok().as_deref()
            == Some("/roothome/.local/share/spam/profiles/default/current/tree/bin/hello"),
        "root's user-scope program is linked into root's ~/.local/bin",
    );
    c.check(mode_of("/roothome/.local/share/spam") == Some((0, 0o700)), "root's user state is private");
    spam_root_home(c, "/roothome", &["list", "--user", "--json"], 0, "root lists its user scope");
    spam_root_home(c, "/roothome", &["check", "--user"], 0, "root checks its user scope");
    spam_root_home(c, "/roothome", &["remove", "tool", "--user"], 0, "root removes from its user scope");
    c.check(mode_of("/roothome/.local/bin/hello").is_none(), "root's user link is removed");
    spam_root_home(c, "/", &["list", "--user"], 1, "--user as root needs a HOME other than /");
    c.check(snapshot_var()? == before, "root's user scope never touches /var/lib/spam");
    Ok(())
}
/// PR #110 review item 6: a setuid-root or setgid-root copy of spam refuses to
/// run at all, so it can never act for another user.
fn setuid_copies(c: &mut Checks) -> Result<()> {
    let key = "/input/key.pub";
    let input = fs::absolute("/input", false)?;
    let binary = fs::read_external("/bin/spam", 8 * 1024 * 1024, false)?;
    for (name, mode) in [("spam-setuid", 0o4755), ("spam-setgid", 0o2755)] {
        input.write_new(name, &binary)?;
        input.open(name, 0)?.mode(mode)?;
    }
    let before = snapshot_var()?;
    for program in ["/input/spam-setuid", "/input/spam-setgid"] {
        guest_home(c, program, "/home/guest", &["install", "/input/sys3.slpkg", "--key", key, "--system"], 1,
            "a setuid or setgid copy of spam refuses a system install by a user");
        guest_home(c, program, "/home/guest", &["list"], 1, "a setuid or setgid copy refuses every command");
    }
    c.check(snapshot_var()? == before, "the setuid and setgid copies changed nothing");
    c.check(mode_of("/home/guest/.local/share/spam/profiles/default/current").is_some(), "guest state untouched");
    guest_home(c, "/bin/spam", "/home/guest", &["--version"], 0, "the ordinary binary still runs");
    Ok(())
}
fn chown_dir(dir: &fs::Fd, uid: u32) -> Result<()> {
    // SAFETY: disposable fixture directory in this QEMU guest.
    fs::cvt(unsafe { ffi::fchown(dir.0, uid, uid) }).map(|_| ())
}
/// PR #110 review items 4 and 8 and answer (c): a ~/.local/bin owned by another
/// user is never used and a refused first install creates no state; a HOME
/// inside another user's home is refused and nothing is created there.
fn foreign_homes(c: &mut Checks) -> Result<()> {
    let key = "/input/key.pub";
    let homes = fs::absolute("/home", false)?;
    let other = homes.mkdir("guest2")?;
    chown_dir(&other, 1000)?;
    let local = other.mkdir(".local")?;
    chown_dir(&local, 1000)?;
    let bin = local.mkdir("bin")?;
    bin.mode(0o755)?;
    chown_dir(&bin, 1001)?;
    guest_home(c, "/bin/spam", "/home/guest2", &["install", "/input/usertool.slpkg", "--key", key], 1,
        "an install that would link into another user's ~/.local/bin is refused");
    c.check(mode_of("/home/guest2/.local/bin/hello").is_none(), "nothing is linked into a foreign ~/.local/bin");
    c.check(mode_of("/home/guest2/.local/share").is_none(), "the refused first install created no state");
    guest_home(c, "/bin/spam", "/home/guest2", &["check"], 0, "check with a foreign ~/.local/bin and no state");
    // Item 8: HOME pointing into another user's home is refused, nothing created.
    let foreign = homes.mkdir("foreign")?;
    foreign.mode(0o755)?;
    chown_dir(&foreign, 1001)?;
    guest_home(c, "/bin/spam", "/home/foreign", &["install", "/input/usertool.slpkg", "--key", key], 1,
        "HOME inside another user's home: install refused");
    guest_home(c, "/bin/spam", "/home/foreign", &["list"], 1, "HOME inside another user's home: list refused");
    c.check(mode_of("/home/foreign/.local").is_none(), "nothing created in another user's home");
    Ok(())
}
/// The PR #106 review shape: engine provides lib/engine (the original ELF), launch
/// depends on it and provides bin/launch -> ../lib/engine. Two versions of each;
/// launch 1.0.0 needs engine < 2, launch 2.0.0 needs engine >= 2. Returns the
/// engine archive digests.
fn alias_fixtures(input: &fs::Fd, payload: &[u8]) -> Result<[alloc::string::String; 2]> {
    use alloc::string::ToString;
    let mut digests = [alloc::string::String::new(), alloc::string::String::new()];
    for (n, version) in ["1.0.0", "2.0.0"].iter().enumerate() {
        let meta = |name: &str, runtime: &str| {
            fixture::METADATA
                .replace("name = 'fixture'", &alloc::format!("name = '{}'", name))
                .replace("version = '1.2.3'", &alloc::format!("version = '{}'", version))
                .replace("runtime = []", runtime)
        };
        let engine = package::build(
            &meta("engine", "runtime = []"),
            &[
                package::Entry { path: "lib".to_string(), mode: 0o755, content: package::Content::Directory },
                package::Entry {
                    path: "lib/engine".to_string(),
                    mode: 0o755,
                    content: package::Content::File(payload.to_vec()),
                },
            ],
            &fixture::SEED,
        )?;
        let edge = if n == 0 { "<2.0.0" } else { ">=2.0.0" };
        let launch = package::build(
            &meta("launch", &alloc::format!("runtime = ['engine@{}']", edge)),
            &[
                package::Entry { path: "bin".to_string(), mode: 0o755, content: package::Content::Directory },
                package::Entry {
                    path: "bin/launch".to_string(),
                    mode: 0o777,
                    content: package::Content::Symlink("../lib/engine".to_string()),
                },
            ],
            &fixture::SEED,
        )?;
        digests[n] = spam::database::hex(&package::sha256(&engine));
        for (name, bytes) in [(alloc::format!("engine{}.slpkg", n + 1), engine), (alloc::format!("launch{}.slpkg", n + 1), launch)] {
            input.write_new(&name, &bytes)?;
            input.open(&name, 0)?.mode(0o644)?;
        }
    }
    Ok(digests)
}
/// Where an alias path's lib/engine link points, read as root without following it.
fn engine_link(alias: &str) -> Option<alloc::string::String> {
    fs::Fd(ffi::AT_FDCWD)
        .readlink(&alloc::format!("/home/guest/state/profiles/default/current/aliases/{}/lib/engine", alias))
        .ok()
}
/// PR #106 review regression as uid/gid 1000: a link from one package into its
/// dependency runs through every alias, default or not, and each launch version
/// reaches the engine version its dependency names.
fn alias_trees(c: &mut Checks, engines: &[alloc::string::String; 2]) -> Result<()> {
    let key = "/input/key.pub";
    command(c, &["install", "/input/launch1.slpkg", "--with", "/input/engine1.slpkg", "--key", key], 0, "install launch with its engine dependency");
    for path in ["tree/bin/launch", "aliases/launch/bin/launch", "aliases/launch@1.0.0/bin/launch"] {
        let path = alloc::format!("/home/guest/state/profiles/default/current/{}", path);
        c.check(spawn(&path, &[])? == 0, "a link into a dependency runs through the alias tree");
    }
    command(c, &["install", "/input/launch2.slpkg", "--with", "/input/engine2.slpkg", "--key", key], 0, "install second launch with a second engine");
    for alias in ["launch@1.0.0", "launch@1", "launch@2.0.0", "launch"] {
        let path = alloc::format!("/home/guest/state/profiles/default/current/aliases/{}/bin/launch", alias);
        c.check(spawn(&path, &[])? == 0, "each launch version runs through its alias");
    }
    c.check(
        engine_link("launch@1.0.0").is_some_and(|l| l.contains(engines[0].as_str()))
            && engine_link("launch@2.0.0").is_some_and(|l| l.contains(engines[1].as_str())),
        "each launch version reaches the engine version its dependency names",
    );
    command(c, &["check"], 0, "check passes with alias trees");
    Ok(())
}
fn selftest(_args: sloplibc::args::Args) -> i32 {
    // SAFETY: getpid has no arguments.
    if unsafe { ffi::getpid() } != 1 {
        let _ = errln!("spam-core-selftest: QEMU PID 1 only");
        return 2;
    }
    let mut c = Checks { run: 0, failed: 0 };
    if let Err(e) = test(&mut c) {
        let _ = errln!("spam-core-selftest: error {:?}", e);
        c.check(false, "integration setup or execution");
    }
    let _ = outln!(
        "spam-core-selftest: {} ({} checks)",
        if c.failed == 0 { "PASS" } else { "FAIL" },
        c.run
    );
    // SAFETY: only PID 1 in the disposable test VM reaches this fixed poweroff.
    if unsafe { ffi::slop_reboot(ffi::SLOP_REBOOT_POWER_OFF) } != 0 {
        let _ = errln!("spam-core-selftest: poweroff error");
    }
    loop {
        core::hint::spin_loop();
    }
}
