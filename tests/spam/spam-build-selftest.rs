//! QEMU-only PID 1 suite for `spam build` (Stage 8 #11 part 3, D-133): the real
//! `/bin/spam` runs as the ordinary user 1000 with its default state directory and
//! builds the recipes of /fixtures (see scripts/make-spam-build-initramfs.py)
//! through the real build sandbox, with the real slopsh and slopbox of the image's
//! /bin as the base /bin. Checked: the package's content (patch, option, fixed
//! environment), what the script could not reach (recipe, /bin, /, the signing
//! key, the network: a loopback connection that outside gets ECONNREFUSED is
//! ENETUNREACH inside, root), byte-identical rebuilds, the build cache, --install,
//! the refusals of a set-user-ID output, a time limit, root and a system without
//! user namespaces, and that every build directory is removed. Build dependencies
//! (Stage 8 #11 part 4, D-139): the user packages a dependency, signs a
//! repository with it using the real publisher commands and adds it; the recipe
//! `deps`, which declares it, reads and runs it at /deps/greeter, cannot change it or reach
//! SPAM's state, and the dependency is in the store but in no profile. In the image of
//! run-test-slopcc-package it runs the suite of slopcc-package.rs instead (D-219).
#![no_std]
#![no_main]
extern crate alloc;
use alloc::{ffi::CString, format, string::String, vec::Vec};
use sloplibc::{errln, ffi, outln};

#[path = "slopcc-package.rs"]
mod slopcc_package;

sloplibc::entry!(selftest);

const USER: u32 = 1000;
/// The final banner of this suite, which run-test-spam-build requires.
const SUITE: &str = "spam-build-selftest";
const O_RDONLY: i32 = 0;
const O_TRUNC: i32 = 0o1000;
const HOME: &str = "/home/guest";
const STATE: &str = "/home/guest/.local/share/spam";
const KEY: &str = "/home/guest/key";
const REPOSITORY: &str = "/home/guest/repo";
const KEY_HEX: &str = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
const USERNS: &str = "/proc/sys/user/max_user_namespaces";
const ENETUNREACH: i32 = 101;
const ECONNREFUSED: i32 = 111;
const ROLES: [&str; 4] = ["root", "timestamp", "snapshot", "targets"];
const GREETER: &str = "/home/guest/greeter";
const GREETER_TOML: &str = "[package]\nname = \"greeter\"\nversion = \"1.0\"\ndescription = \"a build dependency\"\nlicense = \"MIT\"\nmaintainer = \"tests\"\narchitecture = [\"x86_64\"]\n\n[dependencies]\nruntime = [\"greetlib\"]\nbuild = []\noptional = []\n";
/// The runtime dependency of `greeter`: shown to the build without being declared.
const GREETLIB: &str = "/home/guest/greetlib";
const GREETLIB_TOML: &str = "[package]\nname = \"greetlib\"\nversion = \"1.0\"\ndescription = \"a runtime dependency of a build dependency\"\nlicense = \"MIT\"\nmaintainer = \"tests\"\narchitecture = [\"x86_64\"]\n\n[dependencies]\nruntime = []\nbuild = []\noptional = []\n";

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
        let _ = outln!("spam-build-selftest: {}: {}", if ok { "PASS" } else { "FAIL" }, label);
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
    stat_with(path, 0x100)
}

/// stat(2) that follows a final symbolic link (an active tree's files are links
/// into the store).
fn stat(path: &str) -> Option<ffi::Stat> {
    stat_with(path, 0)
}

fn stat_with(path: &str, flags: i32) -> Option<ffi::Stat> {
    let p = cs(path);
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: p is terminated, st is writable for the C struct.
    if unsafe { ffi::fstatat(ffi::AT_FDCWD, p.as_ptr(), st.as_mut_ptr(), flags) } != 0 {
        return None;
    }
    // SAFETY: fstatat succeeded.
    Some(unsafe { st.assume_init() })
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
    // SAFETY: p is terminated.
    let fd = cvt(unsafe { ffi::openat(ffi::AT_FDCWD, p.as_ptr(), O_RDONLY | ffi::O_CLOEXEC | ffi::O_NOFOLLOW) }, path)?;
    // SAFETY: fd was opened above.
    let r = unsafe { ffi::fchown(fd, owner, owner) };
    // SAFETY: as above.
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
    read_with(path, ffi::O_NOFOLLOW)
}

fn read_with(path: &str, flags: i32) -> Option<Vec<u8>> {
    let p = cs(path);
    // SAFETY: p is terminated.
    let fd = unsafe { ffi::openat(ffi::AT_FDCWD, p.as_ptr(), O_RDONLY | ffi::O_CLOEXEC | flags) };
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

fn text(path: &str) -> String {
    String::from_utf8(read_file(path).unwrap_or_default()).unwrap_or_default()
}

/// A file of the active tree, through its link into the store.
fn installed(path: &str) -> String {
    String::from_utf8(read_with(path, 0).unwrap_or_default()).unwrap_or_default()
}

fn mount(source: &str, target: &str, fstype: &str, flags: u64) -> Result<(), String> {
    let (s, t, f) = (cs(source), cs(target), cs(fstype));
    // SAFETY: all strings terminated; no data argument.
    let r = unsafe { ffi::mount(s.as_ptr(), t.as_ptr(), f.as_ptr(), flags, core::ptr::null()) };
    cvt(r, target).map(|_| ())
}

fn children(path: &str) -> Vec<String> {
    spam::fs::Fd(ffi::AT_FDCWD).dir(path).and_then(|d| d.children(".")).unwrap_or_default()
}

/// Moves the root from the initramfs onto a tmpfs (pivot_root(2) refuses the
/// initramfs root on older kernels), taking /bin and the fixtures along.
fn switch_root() -> Result<(), String> {
    let mut files = Vec::new();
    for name in children("/bin") {
        let from = format!("/bin/{}", name);
        let st = lstat(&from).ok_or_else(|| format!("lstat {}", from))?;
        if st.st_mode & ffi::S_IFMT == ffi::S_IFLNK {
            let target = spam::fs::Fd(ffi::AT_FDCWD).readlink(&from).map_err(|e| format!("{:?}", e))?;
            files.push((from, None, target.into_bytes()));
        } else {
            files.push((from.clone(), Some(0o755), read_file(&from).ok_or_else(|| format!("read {}", from))?));
        }
    }
    let mut todo = Vec::from([String::from("/fixtures")]);
    while let Some(dir) = todo.pop() {
        for name in children(&dir) {
            let from = format!("{}/{}", dir, name);
            let mode = lstat(&from).ok_or_else(|| format!("lstat {}", from))?.st_mode;
            if mode & ffi::S_IFMT == ffi::S_IFDIR {
                todo.push(from);
            } else {
                files.push((from.clone(), Some(mode & 0o777), read_file(&from).ok_or_else(|| format!("read {}", from))?));
            }
        }
    }
    mkdir("/newroot", 0o755, 0)?;
    mount("tmpfs", "/newroot", "tmpfs", 0)?;
    chown("/newroot", 0, 0o755)?;
    let dot = cs("/newroot");
    // SAFETY: path terminated.
    cvt(unsafe { ffi::chdir(dot.as_ptr()) }, "chdir /newroot")?;
    mount(".", "/", "", ffi::MS_MOVE)?;
    // SAFETY: "." is the moved tmpfs.
    cvt(unsafe { ffi::chroot(c".".as_ptr()) }, "chroot")?;
    // SAFETY: path terminated.
    cvt(unsafe { ffi::chdir(c"/".as_ptr()) }, "chdir /")?;
    for d in ["/bin", "/proc", "/dev", "/tmp", "/home", "/fixtures"] {
        mkdir(d, 0o755, 0)?;
    }
    for (path, mode, bytes) in files {
        let parent = path.rsplit_once('/').map_or("", |(p, _)| p);
        let mut dir = String::new();
        for part in parent.split('/').filter(|p| !p.is_empty()) {
            dir.push('/');
            dir.push_str(part);
            mkdir(&dir, 0o755, 0)?;
        }
        match mode {
            Some(m) => write_file(&path, &bytes, m, 0)?,
            None => {
                let (t, p) = (cs(core::str::from_utf8(&bytes).unwrap_or("")), cs(&path));
                // SAFETY: both terminated.
                cvt(unsafe { ffi::symlinkat(t.as_ptr(), ffi::AT_FDCWD, p.as_ptr()) }, &path)?;
            }
        }
    }
    mount("proc", "/proc", "proc", ffi::MS_NOSUID | ffi::MS_NODEV | ffi::MS_NOEXEC)?;
    mount("devtmpfs", "/dev", "devtmpfs", ffi::MS_NOSUID | ffi::MS_NOEXEC)?;
    mount("tmpfs", "/tmp", "tmpfs", ffi::MS_NOSUID | ffi::MS_NODEV)?;
    Ok(())
}

fn now_ms() -> i64 {
    let mut t = ffi::Timespec { tv_sec: 0, tv_nsec: 0 };
    // SAFETY: t writable.
    unsafe { ffi::clock_gettime(1, &mut t) };
    t.tv_sec * 1000 + t.tv_nsec / 1_000_000
}

/// What one run of a program returned: exit status (or 128 + signal), stdout, stderr.
struct Run {
    status: i32,
    out: String,
    err: String,
}

fn spam(uid: Option<u32>, args: &[&str]) -> Run {
    run(uid, "/bin/spam", args)
}

/// Runs `program` with `args` as USER (or as root with `uid` None), HOME and PATH
/// set; stdout and stderr go to files of the user's that are read back.
fn run(uid: Option<u32>, program: &str, args: &[&str]) -> Run {
    let mut strings = vec_of(&[program]);
    strings.extend(vec_of(args));
    let env = vec_of(&["HOME=/home/guest", "PATH=/bin"]);
    let mut argv: Vec<*const ffi::c_char> = strings.iter().map(|s| s.as_ptr()).collect();
    argv.push(core::ptr::null());
    let mut envp: Vec<*const ffi::c_char> = env.iter().map(|s| s.as_ptr()).collect();
    envp.push(core::ptr::null());
    let (out, err) = (format!("{}/run.out", HOME), format!("{}/run.err", HOME));
    let (out_c, err_c) = (cs(&out), cs(&err));
    // SAFETY: single-threaded PID 1; every pointer stays alive in both processes.
    let pid = unsafe { ffi::fork() };
    if pid == 0 {
        if let Some(uid) = uid {
            // SAFETY: a disposable QEMU child drops to the test user before exec.
            let ok = unsafe { ffi::setgroups(0, core::ptr::null()) } == 0
                // SAFETY: as above.
                && unsafe { ffi::setgid(uid) } == 0
                // SAFETY: as above.
                && unsafe { ffi::setuid(uid) } == 0;
            if !ok {
                // SAFETY: ends this child.
                unsafe { ffi::_exit(125) };
            }
        }
        for (fd, path) in [(1, &out_c), (2, &err_c)] {
            // SAFETY: path terminated; the file is created by the (dropped) child.
            let f = unsafe { ffi::openat(ffi::AT_FDCWD, path.as_ptr(), ffi::O_WRONLY | ffi::O_CREAT | O_TRUNC, 0o600) };
            // SAFETY: duplicates onto stdout/stderr.
            if f < 0 || unsafe { ffi::dup2(f, fd) } < 0 {
                // SAFETY: ends this child.
                unsafe { ffi::_exit(124) };
            }
            // SAFETY: f was opened above.
            unsafe { ffi::close(f) };
        }
        // SAFETY: argv and envp are NULL-terminated arrays of terminated strings.
        unsafe { ffi::execve(argv[0], argv.as_ptr(), envp.as_ptr()) };
        // SAFETY: exec failed; ends this child.
        unsafe { ffi::_exit(127) };
    }
    let mut status = 0;
    // SAFETY: waits for our own child.
    while unsafe { ffi::waitpid(pid, &mut status, 0) } < 0 && ffi::errno() == ffi::EINTR {}
    let status = if status & 0x7f == 0 { (status >> 8) & 0xff } else { 128 + (status & 0x7f) };
    Run { status, out: text(&out), err: text(&err) }
}

/// Runs `args` as root (PID 1's child) with an empty environment; its exit status.
fn root_status(args: &[&str]) -> i32 {
    let strings = vec_of(args);
    let mut argv: Vec<*const ffi::c_char> = strings.iter().map(|s| s.as_ptr()).collect();
    argv.push(core::ptr::null());
    let envp: [*const ffi::c_char; 1] = [core::ptr::null()];
    // SAFETY: single-threaded PID 1; every pointer stays alive in both processes.
    let pid = unsafe { ffi::fork() };
    if pid == 0 {
        // SAFETY: argv and envp are NULL-terminated arrays of terminated strings.
        unsafe { ffi::execve(argv[0], argv.as_ptr(), envp.as_ptr()) };
        // SAFETY: exec failed; ends this child.
        unsafe { ffi::_exit(127) };
    }
    let mut status = 0;
    // SAFETY: waits for our own child.
    while unsafe { ffi::waitpid(pid, &mut status, 0) } < 0 && ffi::errno() == ffi::EINTR {}
    if status & 0x7f == 0 { (status >> 8) & 0xff } else { 128 + (status & 0x7f) }
}

fn vec_of(items: &[&str]) -> Vec<CString> {
    items.iter().map(|s| cs(s)).collect()
}

fn report(r: &Run) {
    let _ = errln!("spam-build-selftest: status {}\nstdout: {}\nstderr: {}", r.status, r.out, r.err);
}

fn expect(c: &mut Checks, r: &Run, status: i32, needle: &str, label: &str) {
    let ok = r.status == status && (r.out.contains(needle) || r.err.contains(needle));
    c.check(ok, label);
    if !ok {
        report(r);
    }
}

fn no_build_left(c: &mut Checks, label: &str) {
    let left = children(&format!("{}/build", STATE));
    c.check(left.is_empty(), &format!("{}: no build directory is left", label));
    if !left.is_empty() {
        let _ = errln!("spam-build-selftest: left {:?}", left);
    }
}

fn package(dir: &str, name: &str) -> Option<Vec<u8>> {
    read_file(&format!("{}/{}/{}-1.0-x86_64.slpkg", HOME, dir, name))
}

/// The string value of `"name":"..."` in one line of JSON output.
fn json_field(json: &str, name: &str) -> Option<String> {
    let start = json.find(&format!("\"{}\":\"", name))? + name.len() + 4;
    let end = json[start..].find('"')? + start;
    Some(json[start..end].into())
}

fn role_key(role: &str) -> String {
    format!("/home/guest/keys/{}", role)
}

/// The expiry every role gets: a year from now.
fn expiry() -> Result<String, String> {
    Ok(spam::date::format(spam::fs::now().map_err(|e| format!("{:?}", e))? + 365 * 86_400))
}

/// An empty repository `main` of the user's at REPOSITORY, with a new key for each role;
/// returns the SHA-256 of its root metadata.
fn create_repository(c: &mut Checks, label: &str) -> Result<String, String> {
    mkdir("/home/guest/keys", 0o700, USER)?;
    let far = expiry()?;
    let mut create: Vec<String> = ["repo", "create", REPOSITORY, "--name", "main", "--json"].iter().map(|s| String::from(*s)).collect();
    for role in ROLES {
        let r = spam(Some(USER), &["key", "generate", &role_key(role)]);
        c.check(r.status == 0, &format!("{}: key generate {}", label, role));
        for arg in [String::from("--role-key"), format!("{}={}.pub", role, role_key(role)), String::from("--expires"),
                    format!("{}={}", role, far), String::from("--signing-key"), role_key(role)] {
            create.push(arg);
        }
    }
    let args: Vec<&str> = create.iter().map(String::as_str).collect();
    let r = spam(Some(USER), &args);
    expect(c, &r, 0, "root_sha256", &format!("{}: the repository is created", label));
    json_field(&r.out, "root_sha256").ok_or_else(|| "root digest".into())
}

/// Publishes archives signed by the key of /home/guest/packages.pub in REPOSITORY.
fn publish(c: &mut Checks, digest: &str, archives: &[&str], label: &str) {
    let far = expiry().unwrap_or_default();
    let mut args: Vec<String> = ["repo", "publish", REPOSITORY].iter().chain(archives)
        .chain(&["--root-sha256", digest, "--publisher-key", "/home/guest/packages.pub"]).map(|s| String::from(*s)).collect();
    for role in ["targets", "snapshot", "timestamp"] {
        for arg in [String::from("--expires"), format!("{}={}", role, far), String::from("--signing-key"), role_key(role)] {
            args.push(arg);
        }
    }
    let args: Vec<&str> = args.iter().map(String::as_str).collect();
    expect(c, &spam(Some(USER), &args), 0, "", label);
}

/// D-139: a build dependency from a repository the user made and signed.
fn dependencies(c: &mut Checks, key: &str) -> Result<(), String> {
    for (d, mode) in [(GREETER, 0o700), ("/home/guest/greeter/payload", 0o755), ("/home/guest/greeter/payload/bin", 0o755),
                      ("/home/guest/greeter/payload/share", 0o755), ("/home/guest/greeter/payload/share/greeter", 0o755),
                      ("/home/guest/dep", 0o700), ("/home/guest/out6", 0o700),
                      (GREETLIB, 0o700), ("/home/guest/greetlib/payload", 0o755), ("/home/guest/greetlib/payload/share", 0o755),
                      ("/home/guest/greetlib/payload/share/greetlib", 0o755)] {
        mkdir(d, mode, USER)?;
    }
    write_file("/home/guest/greetlib/payload/share/greetlib/data", b"data of a runtime dependency\n", 0o644, USER)?;
    write_file("/home/guest/greetlib/package.toml", GREETLIB_TOML.as_bytes(), 0o644, USER)?;
    let r = spam(Some(USER), &["package", GREETLIB, "--sign-key", key, "--output", "/home/guest/dep"]);
    expect(c, &r, 0, "greetlib-1.0-x86_64.slpkg", "deps: the runtime dependency is packaged");
    write_file("/home/guest/greeter/payload/bin/greet", b"# slopsh-version: 1\necho greeting from a dependency\n", 0o755, USER)?;
    write_file("/home/guest/greeter/payload/share/greeter/data", b"data of the dependency\n", 0o644, USER)?;
    write_file("/home/guest/greeter/package.toml", GREETER_TOML.as_bytes(), 0o644, USER)?;
    let r = spam(Some(USER), &["package", GREETER, "--sign-key", key, "--output", "/home/guest/dep", "--json"]);
    expect(c, &r, 0, "greeter-1.0-x86_64.slpkg", "deps: the dependency is packaged");
    let public = json_field(&r.out, "public_key").ok_or("public key")?;
    write_file("/home/guest/packages.pub", format!("{}\n", public).as_bytes(), 0o644, USER)?;
    let digest = create_repository(c, "deps")?;
    publish(c, &digest, &["/home/guest/dep/greeter-1.0-x86_64.slpkg", "/home/guest/dep/greetlib-1.0-x86_64.slpkg"],
            "deps: the dependency is published and signed");
    expect(c, &spam(Some(USER), &["repo", "add", "main", REPOSITORY, "--root-sha256", &digest]), 0, "", "deps: the repository is added");
    let r = spam(Some(USER), &["build", "/fixtures/deps", "--sign-key", key, "--output", "/home/guest/out6", "--install"]);
    expect(c, &r, 0, "build dependency: greeter@1.0 from repository main at /deps/greeter", "deps: a recipe with a build dependency builds");
    c.check(r.out.contains("build dependency: greetlib@1.0 from repository main at /deps/greetlib"),
            "deps: the dependency's runtime dependency is shown too");
    let tree = format!("{}/profiles/default/current/tree/share/app", STATE);
    c.check(installed(&format!("{}/data", tree)) == "data of the dependency\n", "deps: the script read the dependency's file");
    c.check(installed(&format!("{}/greeting", tree)) == "greeting from a dependency\n", "deps: the script ran the dependency's script");
    c.check(installed(&format!("{}/libdata", tree)) == "data of a runtime dependency\n",
            "deps: the script read the runtime dependency's file");
    c.check(installed(&format!("{}/shown", tree)) == "greeter\ngreetlib\n",
            "deps: /deps holds exactly the declared dependency and its runtime dependency");
    let probes = installed(&format!("{}/probes", tree));
    for name in ["deps-create", "deps-overwrite", "deps-chmod", "deps-unlink", "deps-mkdir", "deps-lib-create", "deps-lib-overwrite", "state"] {
        c.check(probes.contains(&format!("{} refused\n", name)), &format!("deps: inside the sandbox: {} refused", name));
    }
    if probes.contains("allowed") || probes.lines().count() != 8 {
        let _ = errln!("spam-build-selftest: dependency probes {:?}", probes);
    }
    let archive = read_file("/home/guest/dep/greeter-1.0-x86_64.slpkg").unwrap_or_default();
    let object = format!("{}/store/{}", STATE, spam::database::hex(&spam::package::sha256(&archive)));
    c.check(read_file(&format!("{}/root/share/greeter/data", object)).as_deref() == Some(&b"data of the dependency\n"[..]),
            "deps: the dependency is unpacked into the store, unchanged");
    let list = spam(Some(USER), &["list"]);
    let lib = read_file("/home/guest/dep/greetlib-1.0-x86_64.slpkg").unwrap_or_default();
    let lib_object = format!("{}/store/{}", STATE, spam::database::hex(&spam::package::sha256(&lib)));
    c.check(read_file(&format!("{}/root/share/greetlib/data", lib_object)).as_deref() == Some(&b"data of a runtime dependency\n"[..]),
            "deps: the runtime dependency is unpacked into the store, unchanged");
    let alone = list.status == 0 && list.out.contains("deps 1.0") && !list.out.contains("greeter") && !list.out.contains("greetlib");
    c.check(alone, "deps: the dependency is in no profile");
    if !alone {
        report(&list);
    }
    for args in [&["check"][..], &["verify", "deps"][..]] {
        let r = spam(Some(USER), args);
        expect(c, &r, 0, "", &format!("deps: {} passes", args.join(" ")));
    }
    c.check(!r.err.contains(KEY_HEX) && !r.out.contains(KEY_HEX), "deps: no signing key in the output");
    no_build_left(c, "deps");
    let signed = spam(Some(USER), &["package", "/fixtures/hello", "--recipe", "--sign-key", key,
                                     "--output", "/home/guest/dep", "--json"]);
    expect(c, &signed, 0, ".slrecipe", "named: sign the recipe with its source and patch");
    let recipe = json_field(&signed.out, "recipe").ok_or("recipe path")?;
    publish(c, &digest, &["/home/guest/out1/hello-1.0-x86_64.slpkg", &recipe], "named: publish binary and recipe");
    expect(c, &spam(Some(USER), &["update"]), 0, "", "named: refresh signed metadata");
    let named = spam(Some(USER), &["build", "hello@1.0", "--sign-key", key, "--no-cache",
                                   "--output", "/home/guest/dep", "--option", "GREETING=hi"]);
    expect(c, &named, 0, "recipe repository: main", "named: real sandbox builds the signed recipe");
    c.check(package("dep", "hello") == package("out1", "hello"), "named: byte-identical to local build");
    let source = spam(Some(USER), &["install", "--build", "hello", "--sign-key", key, "--no-cache", "--option", "GREETING=source"]);
    expect(c, &source, 0, "recipe repository: main", "named: install from source");
    let info = format!("{}/profiles/default/current/tree/share/hello/info", STATE);
    c.check(installed(&info).starts_with("source "), "named: source option reached the active tree");
    let binary = spam(Some(USER), &["install", "hello", "--binary"]);
    expect(c, &binary, 0, "", "named: force repository binary");
    c.check(installed(&info).starts_with("hi "), "named: binary replaced the same locally built version");
    no_build_left(c, "named");
    Ok(())
}

fn checks(c: &mut Checks) -> Result<(), String> {
    for d in ["out1", "out2", "out3", "out4", "out5", "fail"] {
        mkdir(&format!("{}/{}", HOME, d), 0o700, USER)?;
    }
    let key = KEY;

    // The network check must be able to fail: the host's loopback is brought up,
    // and outside the sandbox a connection to its closed port 9 is refused by the
    // port (ECONNREFUSED), not unreachable.
    c.check(root_status(&["/bin/sandbox-probe", "lo-up"]) == 0, "the host's loopback is brought up");
    c.check(root_status(&["/bin/sandbox-probe", "connect", "127.0.0.1", "9"]) == ECONNREFUSED,
            "outside the sandbox a loopback connection gets ECONNREFUSED");

    // A real build through the sandbox, installed into the user's profile.
    let r = spam(Some(USER), &["build", "/fixtures/hello", "--sign-key", key, "--output", "/home/guest/out1",
                               "--option", "GREETING=hi", "--no-cache", "--install"]);
    expect(c, &r, 0, "built /home/guest/out1/hello-1.0-x86_64.slpkg", "a recipe builds in the sandbox and installs");
    let tree = format!("{}/profiles/default/current/tree", STATE);
    c.check(installed(&format!("{}/bin/hello", tree)) == "echo hello, patched\n", "the patch was applied to the source");
    c.check(stat(&format!("{}/bin/hello", tree)).is_some_and(|s| s.st_mode & 0o7777 == 0o755),
            "the script's file mode is kept");
    let info = installed(&format!("{}/share/hello/info", tree));
    c.check(info == "hi x86_64 0 UTC /build/home\n", "the script saw the option, target and fixed environment");
    if info != "hi x86_64 0 UTC /build/home\n" {
        let _ = errln!("spam-build-selftest: info {:?}", info);
    }
    let probes = installed(&format!("{}/share/hello/probes", tree));
    for name in ["recipe", "bin", "root", "key", "setuid"] {
        c.check(probes.contains(&format!("{} refused\n", name)), &format!("inside the sandbox: {} refused", name));
    }
    // The host's loopback is up (brought up before the build, where the same probe
    // got ECONNREFUSED), so only the sandbox's own network namespace explains this.
    c.check(probes.contains(&format!("network {}\n", ENETUNREACH)),
            "inside the sandbox: a loopback connection fails with ENETUNREACH (own network namespace)");
    if probes.contains("allowed") || probes.lines().count() != 6 {
        let _ = errln!("spam-build-selftest: probes {:?}", probes);
    }
    c.check(r.err.contains("SPAM_TARGET=x86_64") && !r.err.contains(KEY_HEX) && !r.out.contains(KEY_HEX)
            && !r.err.contains(key), "the log is shown and holds no signing key");
    c.check(spam(Some(USER), &["check"]).status == 0, "spam check passes after the install");
    no_build_left(c, "build");
    let first = package("out1", "hello").unwrap_or_default();
    c.check(lstat("/home/guest/out1/hello-1.0-x86_64.slpkg").is_some_and(|s| s.st_mode & 0o777 == 0o600 && s.st_uid == USER),
            "the package file is the user's, mode 0600");

    // Reproducible, then cached.
    let r = spam(Some(USER), &["build", "/fixtures/hello", "--sign-key", key, "--output", "/home/guest/out2",
                               "--option", "GREETING=hi", "--no-cache"]);
    expect(c, &r, 0, "built", "a second build with --no-cache");
    c.check(!first.is_empty() && package("out2", "hello").as_deref() == Some(&first[..]), "two builds are byte-identical");
    let r = spam(Some(USER), &["build", "/fixtures/hello", "--sign-key", key, "--output", "/home/guest/out3",
                               "--option", "GREETING=hi"]);
    c.check(r.status == 0 && !r.out.contains("reused"), "a build fills the cache");
    let r = spam(Some(USER), &["build", "/fixtures/hello", "--sign-key", key, "--output", "/home/guest/out4",
                               "--option", "GREETING=hi"]);
    expect(c, &r, 0, "(reused from the build cache)", "the next build reuses the cache");
    c.check(!r.err.contains("SPAM_TARGET"), "a cached build runs no script");
    c.check(package("out3", "hello").as_deref() == Some(&first[..]) && package("out4", "hello").as_deref() == Some(&first[..]),
            "cached packages are the same bytes");
    no_build_left(c, "cache");

    // Refusals.
    let r = spam(Some(USER), &["build", "/fixtures/suid", "--sign-key", key, "--output", "/home/guest/fail"]);
    expect(c, &r, 1, "set-user-ID", "a set-user-ID file in $DESTDIR is refused");
    let start = now_ms();
    let r = spam(Some(USER), &["build", "/fixtures/slow", "--sign-key", key, "--output", "/home/guest/fail",
                               "--time-limit", "2"]);
    let elapsed = now_ms() - start;
    expect(c, &r, 1, "time limit of 2 seconds", "a script past --time-limit is stopped");
    c.check(elapsed < 25_000, "the time limit ended the script before its 30-second sleep");
    let r = spam(None, &["build", "/fixtures/hello", "--sign-key", key, "--output", "/home/guest/fail"]);
    expect(c, &r, 1, "refuses to run as root", "root is refused");
    let saved = read_file(USERNS).unwrap_or_else(|| b"1000\n".to_vec());
    write_file(USERNS, b"0", 0o644, 0).ok();
    let r = spam(Some(USER), &["build", "/fixtures/hello", "--sign-key", key, "--output", "/home/guest/fail",
                               "--no-cache"]);
    write_file(USERNS, &saved, 0o644, 0).ok();
    expect(c, &r, 1, "needs unprivileged user namespaces", "without user namespaces the build is refused, not run unconfined");
    c.check(children("/home/guest/fail").is_empty(), "no refused build wrote a package");
    no_build_left(c, "refusals");
    let r = spam(Some(USER), &["build", "/fixtures/hello", "--sign-key", key, "--output", "/home/guest/out5", "--no-cache"]);
    expect(c, &r, 0, "built", "builds work again afterwards (default option)");
    c.check(package("out5", "hello").is_some_and(|p| p != first), "a different option value gives a different package");
    dependencies(c, key)
}

fn selftest(_args: sloplibc::args::Args) -> i32 {
    // SAFETY: getpid has no arguments.
    if unsafe { ffi::getpid() } != 1 {
        let _ = errln!("spam-build-selftest: QEMU PID 1 only");
        return 2;
    }
    let mut c = Checks { run: 0, failed: 0 };
    let setup = || -> Result<(), String> {
        switch_root()?;
        mkdir(HOME, 0o700, USER)?;
        write_file(KEY, format!("{}\n", KEY_HEX).as_bytes(), 0o600, USER)
    };
    let slopcc = slopcc_package::wanted();
    let suite = if slopcc { slopcc_package::SUITE } else { SUITE };
    if let Err(e) = setup().and_then(|_| if slopcc { slopcc_package::checks(&mut c) } else { checks(&mut c) }) {
        let _ = errln!("spam-build-selftest: error {}", e);
        c.check(false, "suite setup");
    }
    let _ = outln!("{}: {} ({} checks)", suite, if c.failed == 0 { "PASS" } else { "FAIL" }, c.run);
    // SAFETY: only PID 1 in the disposable test VM reaches this fixed poweroff.
    unsafe { ffi::slop_reboot(ffi::SLOP_REBOOT_POWER_OFF) };
    loop {
        core::hint::spin_loop();
    }
}
