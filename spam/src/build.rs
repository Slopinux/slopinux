//! `spam build` and `spam package` (Stage 8 #11 part 3, D-133; specification §7,
//! §8). A build checks the recipe, reads the signing key's public half, verifies
//! every source's SHA-256 (downloading HTTP and HTTPS ones) and unpacks and patches
//! them into a fresh private build area, all before the build script starts; the
//! script then runs in the isolated sandbox (D-112) with a fixed environment, and
//! only what it installed into `$DESTDIR` becomes the signed package. Declared build
//! dependencies are resolved from the scope's repositories and shown read-only at
//! `/deps/NAME` (`build_deps`, D-139). Before the package is signed SPAM writes
//! nothing but its state directory, the empty `build/` and `build-cache/`
//! directories in it, the private build directory and, for a recipe with build
//! dependencies, what an install writes before its commit: the scope lock file,
//! fetched archives in the package cache and store objects (no profile); the
//! build area is removed afterwards, whatever happened.
use crate::build_deps::{self, Chosen, Shown};
use crate::build_text;
use crate::build_tree::{self, Refusal};
use crate::database::hex;
use crate::download::{self, Content, Job as Download};
use crate::fs::{self, Error, Fd, Result};
use crate::keyfile;
use crate::package;
use crate::patch;
use crate::recipe::{self, CacheInput, Origin, Recipe};
use crate::recipe_archive;
use crate::sandbox::{self, Bind, Limits, Outcome, Spec};
use crate::store::{self, Hook};
use crate::tar;
use alloc::collections::BTreeMap;
use alloc::format;
use alloc::string::{String, ToString};
use alloc::vec::Vec;
use sloplibc::ffi;

/// The build's fixed time: `SOURCE_DATE_EPOCH` and the time of every unpacked
/// and patched file (agent's choice, D-133).
pub const SOURCE_DATE_EPOCH: u64 = 0;
/// The default time limit, one hour (owners' answer, D-112).
pub const DEFAULT_SECONDS: u32 = 3600;
/// Where the build area is inside the sandbox, and what it holds.
pub const INSIDE: &str = "/build";
/// The recipe's script is the only file of this read-only input.
pub const RECIPE_INSIDE: &str = "/recipe";
/// The base system's shell runs the script (owners' answer, 2026-12-06).
pub const SHELL: &str = "/bin/slopsh";
/// Where build dependencies are shown: `/deps/NAME` (D-139).
pub const DEPS_INSIDE: &str = build_deps::INSIDE;
/// The base system's `/bin`, the only program directory a build sees.
pub const BASE_BIN: &str = "/bin";
/// The umask the script starts with, so modes do not depend on the caller's.
pub const UMASK: u32 = 0o022;
/// Most remote sources downloaded at the same time.
const CONCURRENCY: usize = 4;
const SIGNING_KEY_MAX: usize = 128;

/// One run of a build script, as SPAM hands it to the sandbox.
pub struct Job<'a> {
    /// The host path of the writable build area (mode 0700).
    pub area: &'a str,
    /// The host path of the read-only directory holding only the script.
    pub recipe: &'a str,
    /// The script's file name in it.
    pub script: &'a str,
    /// The complete environment.
    pub env: &'a [&'a str],
    /// Where the script's output goes (the build log, a regular file).
    pub log: i32,
    pub seconds: u32,
    /// The build dependencies, each shown read-only at `/deps/NAME` (D-139).
    pub dependencies: &'a [Shown],
}

/// What runs a job: `sandbox_runner` in the `spam` command; test programs pass a
/// stand-in that never executes the script (the host suite, D-133).
pub type Runner = fn(&Job) -> core::result::Result<Outcome, sandbox::Error>;

/// Run the script with `/bin/slopsh` in the sandbox: the base system's `/bin`
/// (held to the owners' rule), the script's directory and each build dependency's
/// store tree read-only, the build area writable and the working directory, the
/// time limit and nothing else.
pub fn sandbox_runner(job: &Job) -> core::result::Result<Outcome, sandbox::Error> {
    let script = format!("{}/{}", RECIPE_INSIDE, job.script);
    let args = [script.as_str()];
    let insides: Vec<String> = job.dependencies.iter().map(|d| format!("{}/{}", build_deps::INSIDE, d.name)).collect();
    let mut inputs = alloc::vec![
        Bind { host: BASE_BIN, inside: BASE_BIN },
        Bind { host: job.recipe, inside: RECIPE_INSIDE },
    ];
    for (d, inside) in job.dependencies.iter().zip(&insides) {
        inputs.push(Bind { host: &d.host, inside });
    }
    let spec = Spec {
        program: SHELL,
        args: &args,
        env: job.env,
        inputs: &inputs,
        build: Bind { host: job.area, inside: INSIDE },
        output: job.log,
        limits: Limits {
            seconds: job.seconds,
            cpu_seconds: None,
            file_size: None,
            processes: None,
            open_files: None,
            address_space: None,
        },
        base_bin: Some(0),
    };
    sandbox::run(&spec)
}

/// What `spam build` was asked for.
pub struct Request<'a> {
    /// Explicit `build --ca FILE` trust, only for recipe sources.
    pub source_anchors: Option<alloc::rc::Rc<sloptls::TrustAnchors>>,
    pub recipe: &'a str,
    /// The scope's state directory (cache and private build directories).
    pub state: &'a str,
    pub output: &'a str,
    pub options: &'a [(String, String)],
    pub sign_key: &'a str,
    pub no_cache: bool,
    pub seconds: u32,
    /// The terminal width when download progress is drawn on standard error.
    pub progress: Option<usize>,
    /// Write refused-certificate warnings of dependency downloads to standard
    /// error (D-120; not with `--json`).
    pub warnings: bool,
}

/// A finished `spam build` or `spam package`.
pub struct Built {
    /// The package file as the user named its directory.
    pub path: String,
    pub name: String,
    pub version: String,
    pub architecture: String,
    /// SHA-256 of the package file.
    pub sha256: String,
    /// The package came from the build cache.
    pub cached: bool,
    /// The public key that verifies it.
    pub public_key: [u8; 32],
    /// The build dependencies it was built with (D-139), by name.
    pub dependencies: Vec<Chosen>,
}

fn fail(message: String) -> Error {
    Error::Build(message)
}

fn refuse_root(command: &str) -> Result<()> {
    if fs::uid() == 0 {
        return Err(Error::Permission(format!(
            "spam {} refuses to run as root (owners' decision, D-112): run it as an ordinary user",
            command
        )));
    }
    Ok(())
}

/// A directory named on the command line, relative to the working directory.
fn open_dir(path: &str, what: &str) -> Result<Fd> {
    if path.is_empty() || path.len() > 4095 {
        return Err(fail(format!("invalid {} path", what)));
    }
    // AT_FDCWD is negative, so this wrapper never closes it.
    Fd(ffi::AT_FDCWD).dir(path).map_err(|e| match e {
        Error::Io(2) => fail(format!("{} {} does not exist", what, path)),
        Error::Io(40 | 20) => fail(format!("{} {} is not a directory (a final symbolic link is not followed)", what, path)),
        Error::Io(13) => fail(format!("{} {} cannot be opened: permission denied", what, path)),
        Error::Io(n) => fail(format!("{} {} cannot be opened (errno {})", what, path, n)),
        e => e,
    })
}

fn read_in(dir: &Fd, path: &str, max: usize, what: &str) -> Result<Vec<u8>> {
    dir.read(path, max, false).map_err(|e| match e {
        Error::Io(2) => fail(format!("{} is missing", what)),
        Error::Io(40) => fail(format!("{} is a symbolic link (not followed)", what)),
        Error::Invalid(_) => fail(format!("{} is not a single-link regular file within its size limit", what)),
        Error::Io(13) => fail(format!("{} cannot be read: permission denied", what)),
        Error::Io(n) => fail(format!("{} cannot be read (errno {})", what, n)),
        e => e,
    })
}

fn signing_key_error(path: &str, e: Error) -> Error {
    match e {
        Error::Io(2) => fail(format!("the signing key file {} does not exist", path)),
        Error::Io(40) => fail(format!("the signing key file {} is a symbolic link, which spam does not follow", path)),
        Error::Io(n) => fail(format!("the signing key file {} could not be read (errno {})", path, n)),
        e => e,
    }
}

/// The 32-byte Ed25519 seed in a signing key file: 32 raw bytes, 64 lowercase
/// hex digits with an optional final newline (the format of `--key`), or the
/// 97-byte private key file `spam key generate` writes (D-116, D-146). The
/// key-file header distinguishes the 97-byte file from a raw or hex seed, but
/// it does not stop a bare 32-byte or 64-hex public key renamed away from
/// `.pub` and mode 0600 from being accepted as a seed; that legacy rule is the
/// owners' open question in D-146.
fn read_seed(path: &str) -> Result<[u8; 32]> {
    read_seed_checked(path, None)
}

fn read_seed_checked(path: &str, inputs: Option<&[[u8; 32]]>) -> Result<[u8; 32]> {
    if path.ends_with(".pub") {
        return Err(Error::Invalid(
            "the signing key file is named like a public key (.pub); a public key cannot sign a package (use the 97-byte private key file from spam key generate)",
        ));
    }
    // The same key-hygiene rule as the publisher commands: no key inside a
    // repository or a SPAM state directory (D-091, D-146).
    let (parts, _) = keyfile::split(path).map_err(|e| signing_key_error(path, e))?;
    drop(keyfile::key_directory(&parts, None).map_err(|e| match e {
        Error::Invalid(message) => fail(format!("the signing key file {}: {}", path, message)),
        other => signing_key_error(path, other),
    })?);
    let mut raw = fs::read_secret(path, SIGNING_KEY_MAX).map_err(|e| signing_key_error(path, e))?;
    if inputs.is_some_and(|files| files.contains(&package::sha256(&raw))) {
        fs::wipe(&mut raw);
        return Err(Error::Invalid("the recipe includes the signing key"));
    }
    if raw == keyfile::PRIVATE_HEADER {
        fs::wipe(&mut raw);
        return Err(Error::Invalid(
            "the signing key is the 32-byte key-file header, not a seed; the key file is truncated or incomplete (use the 97-byte file from spam key generate)",
        ));
    }
    let mut seed = [0u8; 32];
    let ok = if raw.len() == 32 {
        seed.copy_from_slice(&raw);
        true
    } else if raw.len() == keyfile::PRIVATE_LENGTH {
        match keyfile::parse_private(&raw) {
            Some(private) => {
                seed.copy_from_slice(private.bytes());
                true
            }
            None => false,
        }
    } else {
        let text = raw.strip_suffix(b"\n").unwrap_or(&raw);
        let digit = |c: u8| match c {
            b'0'..=b'9' => Some(c - b'0'),
            b'a'..=b'f' => Some(c - b'a' + 10),
            _ => None,
        };
        text.len() == 64
            && text.chunks(2).enumerate().all(|(i, p)| match (digit(p[0]), digit(p[1])) {
                (Some(h), Some(l)) => {
                    seed[i] = h << 4 | l;
                    true
                }
                _ => false,
            })
    };
    fs::wipe(&mut raw);
    if !ok {
        wipe_seed(&mut seed);
        return Err(Error::Invalid(
            "the signing key must be a 32-byte Ed25519 seed (32 raw bytes or 64 lowercase hex digits) or a private key file made by spam key generate",
        ));
    }
    Ok(seed)
}

fn wipe_seed(seed: &mut [u8; 32]) {
    for b in seed.iter_mut() {
        // SAFETY: b is a valid byte of the array; volatile keeps the store.
        unsafe { core::ptr::write_volatile(b, 0) };
    }
}

/// The public key of the signing key file; the seed is wiped before returning.
fn public_key(path: &str) -> Result<[u8; 32]> {
    let mut seed = read_seed(path)?;
    let key = package::public_key(&seed);
    wipe_seed(&mut seed);
    Ok(key)
}

/// Sign: the key file is read again only now, after the build, and must still
/// hold the key whose public half the build started with.
fn sign(path: &str, expected: &[u8; 32], metadata: &str, entries: &[package::Entry]) -> Result<Vec<u8>> {
    let mut seed = read_seed(path)?;
    if package::public_key(&seed) != *expected {
        wipe_seed(&mut seed);
        return Err(fail("the signing key file changed during the build".to_string()));
    }
    let built = package::build(metadata, entries, &seed);
    wipe_seed(&mut seed);
    built.map_err(|e| match e {
        package::Error::Symlink => fail("$DESTDIR holds a symbolic link that is absolute or leads outside it (a package's links stay inside it)".to_string()),
        package::Error::Limit => fail("the package would exceed 128 MiB".to_string()),
        e => Error::Package(e),
    })
}

/// Write `bytes` as `dir/file`, which must not exist: a temporary file is written
/// and synced first, then renamed over a name checked to be free just before.
fn publish(dir: &Fd, file: &str, bytes: &[u8], hook: Hook, step: &str) -> Result<()> {
    let temporary = fs::random_name(".spam-build-")?;
    hook(&format!("{}-write", step))?;
    dir.write_new_mode(&temporary, bytes, 0o600)?;
    let placed = (|| {
        hook(&format!("{}-rename", step))?;
        match fs::lstat(dir, file) {
            Err(Error::Io(2)) => {}
            Ok(_) => return Err(Error::Exists(file.to_string())),
            Err(e) => return Err(e),
        }
        dir.rename(&temporary, dir, file)?;
        dir.sync()
    })();
    if placed.is_err() {
        let _ = dir.unlink(&temporary);
    }
    placed
}

/// The tree's path is the build script's (or the payload's) choice: shown escaped.
fn refusal(where_: &str, r: Refusal) -> Error {
    if r.path == "." {
        fail(format!("{} {}", where_, r.problem))
    } else {
        fail(format!("{}/{} {}", where_, build_text::shown(&r.path), r.problem))
    }
}

/// Unpack source `n` (1-based) into `src/`: the archive must hold exactly one
/// top-level directory, which becomes `src/NAME`; then its patches, in order.
fn unpack_source(src: &Fd, n: usize, bytes: &[u8], compression: tar::Compression, patches: &[(String, Vec<u8>)]) -> Result<String> {
    let plain;
    let stream = match compression {
        tar::Compression::None => bytes,
        tar::Compression::Gzip => {
            plain = tar::decompress(bytes).map_err(|e| fail(format!("source {}: not a valid .tar.gz archive: {}", n, build_text::archive(e))))?;
            &plain
        }
    };
    let archive = tar::Archive::parse(stream).map_err(|e| fail(format!("source {}: refused archive: {}", n, build_text::archive(e))))?;
    let top = archive.entries().first().map(|e| e.path.split('/').next().unwrap_or("").to_string()).unwrap_or_default();
    let single = !top.is_empty()
        && archive.entries().iter().all(|e| e.path == top || e.path.starts_with(&format!("{}/", top)))
        && archive.entries().iter().any(|e| e.path == top && matches!(e.content, tar::Content::Directory));
    if !single {
        return Err(fail(format!("source {}: the archive must hold exactly one top-level directory (its tree goes to src/NAME)", n)));
    }
    match fs::lstat(src, &top) {
        Err(Error::Io(2)) => {}
        Ok(_) => return Err(fail(format!("source {}: an earlier source already unpacked src/{}", n, build_text::shown(&top)))),
        Err(e) => return Err(e),
    }
    let leaf = format!(".unpack-{}", n);
    archive.unpack_at(src.0, &leaf, SOURCE_DATE_EPOCH).map_err(|e| fail(format!("source {}: unpacking failed: {}", n, build_text::archive(e))))?;
    let holder = src.dir(&leaf)?;
    holder.rename(&top, src, &top)?;
    drop(holder);
    let name = fs::cstr(&leaf)?;
    // SAFETY: name is terminated; removes the now empty holder directory.
    fs::cvt(unsafe { ffi::unlinkat(src.0, name.as_ptr(), 0x200) })?;
    let tree = src.dir(&top)?;
    for (patch, text) in patches {
        crate::patch_apply::apply(tree.0, text, SOURCE_DATE_EPOCH)
            .map_err(|e| fail(format!("source {}: {}", n, build_text::patch(patch, e))))?;
    }
    Ok(top)
}

/// The script's environment (owners' answers, D-112 and 60.a, 66.a), sorted.
pub fn environment(target: &str, options: &BTreeMap<String, String>) -> Vec<String> {
    let mut env = Vec::new();
    env.push(format!("DESTDIR={}/destdir", INSIDE));
    env.push(format!("HOME={}/home", INSIDE));
    env.push("LANG=C".to_string());
    env.push(format!("PATH={}", BASE_BIN));
    env.push(format!("SOURCE_DATE_EPOCH={}", SOURCE_DATE_EPOCH));
    for (k, v) in options {
        env.push(format!("SPAM_OPT_{}={}", k, v));
    }
    env.push(format!("SPAM_TARGET={}", target));
    env.push(format!("TMPDIR={}/tmp", INSIDE));
    env.push("TZ=UTC".to_string());
    env.sort();
    env
}

/// Copy the build log to standard error. Every byte that is not printable ASCII,
/// a tab or a line feed is shown as `\xNN`, so the script cannot send control
/// sequences to the user's terminal.
fn show_log(log: &Fd) -> Result<()> {
    // SAFETY: rewinds an open regular file.
    if unsafe { sloplibc::net::lseek(log.0, 0, 0) } < 0 {
        return Err(Error::Io(ffi::errno()));
    }
    let mut buffer = [0u8; 8192];
    loop {
        // SAFETY: buffer is writable for its length.
        let n = unsafe { ffi::read(log.0, buffer.as_mut_ptr().cast(), buffer.len()) };
        if n < 0 {
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            return Err(Error::Io(ffi::errno()));
        }
        if n == 0 {
            return Ok(());
        }
        let text = build_text::log_text(&buffer[..n as usize]);
        sloplibc::io::write_all(2, text.as_bytes()).map_err(|e| Error::Io(e.0))?;
    }
}

fn outcome_text(o: Outcome, seconds: u32) -> String {
    match o {
        Outcome::Exited(n) => format!("the build script failed with exit status {}", n),
        Outcome::Signaled(s) => format!("the build script was ended by signal {}", s),
        Outcome::TimedOut => format!("the build ran into its time limit of {} seconds and was stopped", seconds),
    }
}

fn sandbox_text(e: sandbox::Error) -> Error {
    match e {
        sandbox::Error::UserNamespaces(n) => fail(format!(
            "the build sandbox needs unprivileged user namespaces, which this system refuses (errno {}); spam build has no way to run a script without the sandbox (owners' decision, D-112)",
            n
        )),
        sandbox::Error::Root => Error::Permission("spam build refuses to run with user or group ID 0, also as a supplementary group (D-112)".to_string()),
        sandbox::Error::BaseBin { entry, problem } => fail(format!(
            "the base system's /bin is refused for builds: {}: {} (every entry must be root's and not writable by group or others, D-112)",
            entry, problem
        )),
        sandbox::Error::Unsafe(why) => fail(format!(
            "the build sandbox refused a host path or descriptor: {} (the base system's /bin and SPAM's state directory must be real directories owned by root or you, not writable by others)",
            why
        )),
        sandbox::Error::Output(n) => fail(format!("the build log could not be written (errno {}); the build was stopped", n)),
        e => fail(format!("the build sandbox could not run the script: {}", e)),
    }
}

/// Everything read from the recipe directory before anything is created.
struct Inputs {
    text: String,
    recipe: Recipe,
    options: BTreeMap<String, String>,
    script: Vec<u8>,
    /// Per source, its patches' names and bytes.
    patches: Vec<Vec<(String, Vec<u8>)>>,
    file: String,
    /// The parsed build dependencies.
    wants: Vec<crate::resolver::Requirement>,
}

/// `n` with a comma between groups of three digits (65,537).
fn thousands(n: usize) -> String {
    let digits = n.to_string();
    let mut out = String::new();
    for (i, c) in digits.chars().enumerate() {
        if i > 0 && (digits.len() - i).is_multiple_of(3) {
            out.push(',');
        }
        out.push(c);
    }
    out
}

fn read_inputs(dir: &Fd, given: &[(String, String)]) -> Result<Inputs> {
    let bytes = read_in(dir, "package.toml", recipe::MAX_RECIPE, "package.toml")?;
    let recipe = Recipe::parse(&bytes).map_err(|e| fail(e.message()))?;
    let wants = build_deps::requirements(&recipe)?;
    let options = recipe.resolve_options(given).map_err(|e| fail(e.message()))?;
    let script = read_in(dir, &recipe.script, recipe::MAX_SCRIPT, &format!("the build script {}", recipe.script))?;
    let mut patches = Vec::new();
    let patch_dir = if recipe.sources.iter().any(|s| !s.patches.is_empty()) {
        Some(dir.dir("patches").map_err(|_| fail("the recipe lists patches but has no patches/ directory (a symbolic link is not followed)".to_string()))?)
    } else {
        None
    };
    for s in &recipe.sources {
        let mut list = Vec::new();
        for p in &s.patches {
            let d = patch_dir.as_ref().ok_or(Error::Invalid("patches directory"))?;
            list.push((p.clone(), read_in(d, p, patch::MAX_PATCH, &format!("patches/{}", p))?));
        }
        patches.push(list);
    }
    let file = recipe::package_file_name(&recipe.name, &recipe.version, &recipe.target)
        .ok_or_else(|| fail("NAME-VERSION-ARCH.slpkg would be longer than 255 bytes".to_string()))?;
    let text = String::from_utf8(bytes).map_err(|_| Error::Invalid("package.toml is not UTF-8"))?;
    let metadata = recipe::built_metadata(&text, &recipe.target, &options).len();
    if metadata > recipe::MAX_RECIPE {
        return Err(fail(format!(
            "package.toml and the [local-build] table spam build adds come to {} bytes; package metadata is at most 65,536 bytes (D-096)",
            thousands(metadata)
        )));
    }
    Ok(Inputs { text, recipe, options, script, patches, file, wants })
}

/// Read and check source `n`'s file in `sources/`.
fn local_source(dir: &Fd, n: usize, name: &str, sha256: &[u8; 32]) -> Result<Vec<u8>> {
    let sources = dir.dir("sources").map_err(|_| fail(format!("source {}: the recipe has no sources/ directory (a symbolic link is not followed)", n)))?;
    let bytes = read_in(&sources, name, tar::MAX_ARCHIVE, &format!("source {} (sources/{})", n, name))?;
    if package::sha256(&bytes) != *sha256 {
        return Err(fail(format!("source {}: sources/{} does not have the SHA-256 that package.toml states", n, name)));
    }
    Ok(bytes)
}

/// Fetch every remote source into `downloads/N` (before the sandbox starts)
/// and check its SHA-256.
fn fetch(inputs: &Inputs, work: &Fd, request: &Request, named: bool) -> Result<BTreeMap<usize, Vec<u8>>> {
    let mut wanted = Vec::new();
    for (i, s) in inputs.recipe.sources.iter().enumerate() {
        if let Origin::Url(url) = &s.origin {
            wanted.push((i, url.clone(), s.sha256));
        }
    }
    let mut out = BTreeMap::new();
    if wanted.is_empty() {
        return Ok(out);
    }
    let downloads = work.mkdir_mode("downloads", 0o700)?;
    let mut sinks = Vec::new();
    for (i, _, _) in &wanted {
        let name = fs::cstr(&format!("{}", i + 1))?;
        // SAFETY: a new private file below SPAM's own directory.
        let fd = Fd(fs::cvt(unsafe {
            ffi::openat(downloads.0, name.as_ptr(), ffi::O_RDWR | ffi::O_CREAT | ffi::O_EXCL | ffi::O_NOFOLLOW | ffi::O_CLOEXEC, 0o600u32)
        })?);
        sinks.push(fd);
    }
    let jobs: Vec<Download> = wanted
        .iter()
        .zip(&sinks)
        .map(|((_, url, _), sink)| Download {
            // A recipe declares one origin per source, not a set of mirrors.
            // In mixed builds never let an HTTP redirect borrow HTTPS trust.
            redirect_origins: (named || request.source_anchors.is_some())
                .then(|| alloc::rc::Rc::from(core::slice::from_ref(url))),
            urls: alloc::vec![url.clone()],
            sink: sink.0,
            content: Content::Bounded { max_size: tar::MAX_ARCHIVE as u64 },
            resume: false,
            limit_ms: None,
        })
        .collect();
    let options = download::Options {
        concurrency: CONCURRENCY,
        // The per-attempt limits in effect: the defaults, or the configured
        // ones (D-132). `--time-limit` is the script's alone (B18).
        limits: crate::repo_http::limits(),
        hosts: None,
        resolv: None,
        dns_port: 0,
        anchors: request.source_anchors.clone(),
        stop_after_failure: false,
    };
    let results = download::run(&jobs, &options, &mut |_| {}).map_err(|e| fail(format!("downloading sources failed: {}", e)))?;
    for ((i, url, sha), result) in wanted.iter().zip(results) {
        if let Err(f) = result {
            let why = f.error().map(|e| format!("{}", e)).unwrap_or_else(|| "no attempt".to_string());
            return Err(fail(format!("source {}: downloading {} failed: {}", i + 1, url, why)));
        }
        let bytes = read_in(&downloads, &format!("{}", i + 1), tar::MAX_ARCHIVE, &format!("downloaded source {}", i + 1))?;
        if package::sha256(&bytes) != *sha {
            return Err(fail(format!("source {}: {} does not have the SHA-256 that package.toml states", i + 1, url)));
        }
        out.insert(*i, bytes);
    }
    Ok(out)
}

/// The private build directory `STATE/build/build-RANDOM`: removed with all its
/// content when this guard is dropped, whatever the build did to it.
struct Work {
    parent: Fd,
    name: String,
}
impl Drop for Work {
    fn drop(&mut self) {
        if let Err(e) = build_tree::remove(&self.parent, &self.name) {
            let why = match e {
                Error::Io(n) => format!("errno {}", n),
                Error::Invalid(why) => why.to_string(),
                _ => "an unexpected error".to_string(),
            };
            let line = format!("could not remove the build directory {}: {}", self.name, why);
            let _ = sloplibc::errln!("spam: {}", crate::display::line(&line));
        }
    }
}

pub(crate) fn check_identity() -> Result<()> {
    refuse_root("build")?;
    // The sandbox's own refusal of ID 0, also as a group or a supplementary group
    // (D-112), checked here too so that nothing is read, fetched or unpacked first.
    sandbox::identity().map(|_| ()).map_err(sandbox_text)
}

/// `spam build DIR`: see the module documentation.
pub fn build(request: &Request, runner: Runner, hook: Hook) -> Result<Built> {
    check_identity()?;
    let dir = open_dir(request.recipe, "recipe directory")?;
    from_dir(request, dir, runner, hook, false)
}

pub(crate) struct Staged {
    pub built: Built,
    _work: Work,
}

/// Only manifest-derived names enter this fresh private directory. The
/// sandbox sees the same inputs as a local build, never the archive itself.
pub(crate) fn from_repository(
    request: &Request, verified: recipe_archive::Verified<'_>, runner: Runner, hook: Hook,
    temporary_output: bool,
) -> Result<Staged> {
    let root = store::open_root(request.state, fs::Policy::Private, true, false)?.ok_or(Error::Invalid("state root"))?;
    let parent = root.private_dir("build", true)?;
    let name = fs::random_name("recipe-")?;
    let dir = parent.mkdir_mode(&name, 0o700)?;
    let work = Work { parent, name };
    let patches = dir.mkdir_mode("patches", 0o700)?;
    let sources = dir.mkdir_mode("sources", 0o700)?;
    for (path, data) in verified.files {
        let (parent, leaf) = match path.split_once('/') {
            None => (&dir, path.as_str()),
            Some(("patches", leaf)) => (&patches, leaf),
            Some(("sources", leaf)) => (&sources, leaf),
            _ => return Err(Error::Invalid("unexpected recipe path")),
        };
        if !recipe::valid_file_name(leaf) {
            return Err(Error::Invalid("invalid recipe file name"));
        }
        parent.write_new(leaf, data)?;
    }
    let output = format!("{}/build/{}", store::normal(request.state), work.name);
    let request = Request {
        output: if temporary_output { &output } else { request.output },
        source_anchors: request.source_anchors.clone(),
        ..*request
    };
    let built = from_dir(&request, dir, runner, hook, true)?;
    Ok(Staged { built, _work: work })
}

fn from_dir(request: &Request, dir: Fd, runner: Runner, hook: Hook, named: bool) -> Result<Built> {
    let inputs = read_inputs(&dir, request.options)?;
    let https = inputs.recipe.sources.iter().any(|s| matches!(&s.origin, Origin::Url(url) if url.is_https()));
    match (https, request.source_anchors.is_some()) {
        (true, false) => return Err(fail("https:// sources require --ca FILE (trusted PEM certificates)".to_string())),
        (false, true) => return Err(fail("--ca FILE requires an https:// source in package.toml".to_string())),
        _ => {}
    }
    let public = public_key(request.sign_key)?;
    let mut local = BTreeMap::new();
    for (i, s) in inputs.recipe.sources.iter().enumerate() {
        if let Origin::File(name) = &s.origin {
            local.insert(i, local_source(&dir, i + 1, name, &s.sha256)?);
        }
    }
    let out = open_dir(request.output, "output directory")?;
    match fs::lstat(&out, &inputs.file) {
        Err(Error::Io(2)) => {}
        Ok(_) => return Err(fail(format!("{}/{} already exists; remove it or choose another --output", request.output, inputs.file))),
        Err(e) => return Err(e),
    }
    let root = store::open_root(request.state, fs::Policy::Private, true, false)?.ok_or(Error::Invalid("state root"))?;
    let state = store::normal(request.state);
    // Resolved from signed metadata alone, under the scope lock (D-139); nothing
    // is fetched before the cache was consulted.
    let plan = if inputs.wants.is_empty() {
        None
    } else {
        Some(build_deps::resolve(&root, &state, &inputs.recipe, &inputs.wants)?)
    };
    let chosen: Vec<Chosen> = plan.as_ref().map(|p| p.chosen.clone()).unwrap_or_default();
    let digests: Vec<[u8; 32]> = plan.as_ref().map(build_deps::Plan::digests).unwrap_or_default();
    let patch_bytes: Vec<&[u8]> = inputs.patches.iter().flatten().map(|(_, b)| b.as_slice()).collect();
    let key = recipe::cache_key(&CacheInput {
        package_toml: inputs.text.as_bytes(),
        script: &inputs.script,
        patches: &patch_bytes,
        options: &inputs.options,
        target: &inputs.recipe.target,
        public_key: &public,
        build_dependencies: &digests,
    });
    let cache_name = format!("{}.slpkg", key);
    let cache_shown = format!("{}/build-cache/{}", store::normal(request.state), cache_name);
    let unusable = |why: String| {
        fail(format!(
            "the build cache entry {} {}; remove it, or build with --no-cache (which neither reads nor replaces it)",
            cache_shown, why
        ))
    };
    let shown = format!("{}/{}", request.output.trim_end_matches('/'), inputs.file);
    let finish = |bytes: &[u8], cached: bool| -> Result<Built> {
        publish(&out, &inputs.file, bytes, hook, "build-output")?;
        Ok(Built {
            path: shown.clone(),
            name: inputs.recipe.name.clone(),
            version: inputs.recipe.version.clone(),
            architecture: inputs.recipe.target.clone(),
            sha256: hex(&package::sha256(bytes)),
            cached,
            public_key: public,
            dependencies: chosen.clone(),
        })
    };
    if !request.no_cache {
        let cache = root.private_dir("build-cache", true)?;
        crate::cache_clean::lock_build(&cache)?;
        let hit = cache.read(&cache_name, package::MAX_PACKAGE, false);
        drop(cache);
        match hit {
            Ok(bytes) => {
                let verified = package::verify(&bytes, &public).map_err(|_| {
                    unusable("does not verify with this signing key (it is damaged or was signed with another key)".to_string())
                })?;
                let expected = recipe::built_metadata(&inputs.text, &inputs.recipe.target, &inputs.options);
                if verified.metadata() != expected {
                    return Err(unusable("is not this recipe's package (its package.toml or [local-build] differs from this build's)".to_string()));
                }
                drop(plan);
                return finish(&bytes, true);
            }
            Err(Error::Io(2)) => {}
            Err(Error::Io(40)) => return Err(unusable("is a symbolic link, which spam does not follow".to_string())),
            Err(Error::Invalid(_)) => return Err(unusable("is not a single-link regular file of at most 128 MiB".to_string())),
            Err(Error::Io(n)) => return Err(unusable(format!("could not be read (errno {})", n))),
            Err(e) => return Err(e),
        }
    }
    // Fetched, checked and unpacked into the store under the lock, which is
    // released before anything of the build itself is prepared.
    let shown: Vec<Shown> = match plan {
        Some(p) => p.stage(&root, &state, crate::repo_install::Downloads { progress: request.progress, warnings: request.warnings, hook })?,
        None => Vec::new(),
    };
    let builds = root.private_dir("build", true)?;
    let name = fs::random_name("build-")?;
    let work_fd = builds.mkdir_mode(&name, 0o700)?;
    let work = Work { parent: builds.dir(".")?, name: name.clone() };
    let base = format!("{}/build/{}", state, name);
    let remote = fetch(&inputs, &work_fd, request, named)?;
    // The script, alone in a read-only directory.
    let recipe_dir = work_fd.mkdir_mode("recipe", 0o700)?;
    recipe_dir.write_new_mode(&inputs.recipe.script, &inputs.script, 0o500)?;
    recipe_dir.mode(0o500)?;
    let area = work_fd.mkdir_mode("area", 0o700)?;
    let src = area.mkdir_mode("src", 0o700)?;
    for d in ["destdir", "home", "tmp"] {
        area.mkdir_mode(d, 0o700)?;
    }
    for (i, s) in inputs.recipe.sources.iter().enumerate() {
        let bytes = match local.remove(&i) {
            Some(b) => b,
            None => remote.get(&i).cloned().ok_or(Error::Invalid("source bytes"))?,
        };
        unpack_source(&src, i + 1, &bytes, s.compression, &inputs.patches[i])?;
    }
    drop(src);
    let log_name = fs::cstr("build.log")?;
    // SAFETY: a new private file in SPAM's own build directory.
    let log = Fd(fs::cvt(unsafe {
        ffi::openat(work_fd.0, log_name.as_ptr(), ffi::O_RDWR | ffi::O_CREAT | ffi::O_EXCL | ffi::O_NOFOLLOW | ffi::O_CLOEXEC, 0o600u32)
    })?);
    let env = environment(&inputs.recipe.target, &inputs.options);
    let env_refs: Vec<&str> = env.iter().map(String::as_str).collect();
    let area_path = format!("{}/area", base);
    let recipe_path = format!("{}/recipe", base);
    let job = Job {
        area: &area_path,
        recipe: &recipe_path,
        script: &inputs.recipe.script,
        env: &env_refs,
        log: log.0,
        seconds: request.seconds,
        dependencies: &shown,
    };
    hook("build-run")?;
    // SAFETY: umask only changes this process's file creation mask.
    let old = unsafe { ffi::umask(UMASK) };
    let result = runner(&job);
    // SAFETY: as above, restoring the caller's mask.
    unsafe { ffi::umask(old) };
    show_log(&log)?;
    match result.map_err(sandbox_text)? {
        Outcome::Exited(0) => {}
        o => return Err(fail(outcome_text(o, request.seconds))),
    }
    let entries = build_tree::collect(&area, "destdir").map_err(|r| refusal("$DESTDIR", r))?;
    let metadata = recipe::built_metadata(&inputs.text, &inputs.recipe.target, &inputs.options);
    let bytes = sign(request.sign_key, &public, &metadata, &entries)?;
    drop(entries);
    drop(area);
    drop(work_fd);
    drop(work);
    if !request.no_cache {
        let cache = root.private_dir("build-cache", true)?;
        crate::cache_clean::lock_build(&cache)?;
        match publish(&cache, &cache_name, &bytes, hook, "build-cache") {
            Ok(()) | Err(Error::Exists(_)) => {}
            Err(e) => return Err(e),
        }
    }
    finish(&bytes, false)
}

impl From<recipe_archive::Error> for Error {
    fn from(error: recipe_archive::Error) -> Self {
        use recipe_archive::Error::*;
        Self::Invalid(match error {
            Limit => "recipe archive exceeds its size limit",
            Format => "invalid recipe archive framing",
            Manifest => "invalid recipe manifest, reserved script name or repeated local source",
            Source => "local recipe source SHA-256 differs from package.toml",
            Signature => "recipe archive signature failed",
            Target => "recipe archive differs from its signed target",
        })
    }
}

pub fn package_recipe(path: &str, output: &str, sign_key: &str, hook: Hook) -> Result<Built> {
    refuse_root("package")?;
    let dir = open_dir(path, "recipe directory")?;
    let out = open_dir(output, "output directory")?;
    let manifest = read_in(&dir, "package.toml", recipe::MAX_RECIPE, "package.toml")?;
    let recipe = Recipe::parse(&manifest).map_err(|e| fail(e.message()))?;
    build_deps::requirements(&recipe)?;
    let mut inputs = alloc::vec![package::sha256(&manifest)];
    let prepared = recipe_archive::prepare(&manifest, |file, limit| -> Result<_> {
        let parent = file.directory.map(|d| dir.dir(d)).transpose()?;
        let data = read_in(parent.as_ref().unwrap_or(&dir), file.name, limit, file.name)?;
        if data.len() <= SIGNING_KEY_MAX {
            inputs.push(package::sha256(&data));
        }
        Ok(data)
    })?;
    let mut seed = read_seed_checked(sign_key, Some(&inputs))?;
    let public = package::public_key(&seed);
    let bytes = prepared.sign(&seed);
    wipe_seed(&mut seed);
    recipe_archive::verify(&bytes, &[public])?;
    let sha256 = hex(&package::sha256(&bytes));
    let file = format!("{}.slrecipe", sha256);
    publish(&out, &file, &bytes, hook, "package-output")?;
    Ok(Built {
        path: format!("{}/{}", output.trim_end_matches('/'), file),
        name: recipe.name,
        version: recipe.version,
        architecture: recipe.target,
        sha256,
        cached: false,
        public_key: public,
        dependencies: Vec::new(),
    })
}

/// `spam package DIR`: `DIR/package.toml` (package metadata; no `[local-build]`)
/// and the prepared tree `DIR/payload/`, signed without running anything.
pub fn package_tree(recipe: &str, output: &str, sign_key: &str, hook: Hook) -> Result<Built> {
    refuse_root("package")?;
    let dir = open_dir(recipe, "package directory")?;
    let bytes = read_in(&dir, "package.toml", recipe::MAX_RECIPE, "package.toml")?;
    let table = crate::toml::parse(&bytes).map_err(|e| fail(recipe::Error::Toml(e).message()))?;
    let text = String::from_utf8(bytes).map_err(|_| Error::Invalid("package.toml is not UTF-8"))?;
    let (name, version, arch) = recipe::package_identity(&text, &table).map_err(|e| fail(e.message()))?;
    let file = recipe::package_file_name(&name, &version, &arch)
        .ok_or_else(|| fail("NAME-VERSION-ARCH.slpkg would be longer than 255 bytes".to_string()))?;
    let public = public_key(sign_key)?;
    let out = open_dir(output, "output directory")?;
    match fs::lstat(&out, &file) {
        Err(Error::Io(2)) => {}
        Ok(_) => return Err(fail(format!("{}/{} already exists; remove it or choose another --output", output, file))),
        Err(e) => return Err(e),
    }
    let entries = build_tree::collect(&dir, "payload").map_err(|r| refusal("payload", r))?;
    let bytes = sign(sign_key, &public, &text, &entries)?;
    publish(&out, &file, &bytes, hook, "package-output")?;
    Ok(Built {
        path: format!("{}/{}", output.trim_end_matches('/'), file),
        name,
        version,
        architecture: arch,
        sha256: hex(&package::sha256(&bytes)),
        cached: false,
        public_key: public,
        dependencies: Vec::new(),
    })
}
