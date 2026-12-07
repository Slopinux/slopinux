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
    let mut strings: Vec<CString> = Vec::new();
    strings.push(fs::cstr(program)?);
    for arg in arguments {
        strings.push(fs::cstr(arg)?);
    }
    let mut pointers: Vec<*const ffi::c_char> = strings.iter().map(|s| s.as_ptr()).collect();
    pointers.push(core::ptr::null());
    let environment = [fs::cstr("HOME=/home/guest")?, fs::cstr("PATH=/bin")?];
    let env = [
        environment[0].as_ptr(),
        environment[1].as_ptr(),
        core::ptr::null(),
    ];
    // SAFETY: single-threaded test process; argv/env allocations stay alive in both processes.
    let pid = unsafe { ffi::fork() };
    if pid < 0 {
        return Err(Error::Io(ffi::errno()));
    }
    if pid == 0 {
        // SAFETY: this is a disposable QEMU child; drop group then user before exec.
        if unsafe { ffi::setgid(1000) } != 0 || unsafe { ffi::setuid(1000) } != 0 {
            // SAFETY: terminate only this failed test child, without parent cleanup.
            unsafe { ffi::_exit(126) };
        }
        // SAFETY: program/argv/env strings are terminated, pointer arrays end in NULL.
        let rc = unsafe { ffi::execve(strings[0].as_ptr(), pointers.as_ptr(), env.as_ptr()) };
        // SAFETY: exec failed; end only this test child.
        unsafe { ffi::_exit(if rc < 0 { 127 } else { 126 }) };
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
        private.children()? == ["key.pub"],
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
    let status = spawn("/home/guest/state/current/tree/bin/hello", &[])?;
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
        spawn("/home/guest/state/current/tree/bin/hello", &[])? == 0,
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
        2,
        "ordinary user cannot request system installation",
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
        spawn("/home/guest/state/current/tree/bin/hello", &[])? == 127 << 8,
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
    let path = fs::cstr("/var/lib/spam")?;
    let mut stat = core::mem::MaybeUninit::uninit();
    // SAFETY: fixed read-only lookup in the disposable guest.
    let rc = unsafe { ffi::fstatat(ffi::AT_FDCWD, path.as_ptr(), stat.as_mut_ptr(), 0x100) };
    c.check(
        rc == -1 && ffi::errno() == ffi::ENOENT,
        "user operations did not create system package state",
    );
    Ok(())
}
/// The active tree's link for bin/hello, read as root without following it.
fn active_hello() -> Option<alloc::string::String> {
    fs::Fd(ffi::AT_FDCWD)
        .readlink("/home/guest/state/current/tree/bin/hello")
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
        let path = alloc::format!("/home/guest/state/current/aliases/{}/bin/hello", alias);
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
        spawn("/home/guest/state/current/aliases/fixture@2/bin/hello", &[])? == 127 << 8,
        "removed versions are no longer reachable through aliases",
    );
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
        .readlink(&alloc::format!("/home/guest/state/current/aliases/{}/lib/engine", alias))
        .ok()
}
/// PR #106 review regression as uid/gid 1000: a link from one package into its
/// dependency runs through every alias, default or not, and each launch version
/// reaches the engine version its dependency names.
fn alias_trees(c: &mut Checks, engines: &[alloc::string::String; 2]) -> Result<()> {
    let key = "/input/key.pub";
    command(c, &["install", "/input/launch1.slpkg", "--with", "/input/engine1.slpkg", "--key", key], 0, "install launch with its engine dependency");
    for path in ["tree/bin/launch", "aliases/launch/bin/launch", "aliases/launch@1.0.0/bin/launch"] {
        let path = alloc::format!("/home/guest/state/current/{}", path);
        c.check(spawn(&path, &[])? == 0, "a link into a dependency runs through the alias tree");
    }
    command(c, &["install", "/input/launch2.slpkg", "--with", "/input/engine2.slpkg", "--key", key], 0, "install second launch with a second engine");
    for alias in ["launch@1.0.0", "launch@1", "launch@2.0.0", "launch"] {
        let path = alloc::format!("/home/guest/state/current/aliases/{}/bin/launch", alias);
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
