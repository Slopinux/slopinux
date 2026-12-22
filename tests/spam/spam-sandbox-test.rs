//! Host suite of SPAM's build sandbox (D-112), run by `make spam-sandbox-run`:
//! named specification cases, 12,000 generated specifications checked against an
//! independent oracle, the uid-0 refusal (when run as root), and, where this host
//! lets an ordinary user create user namespaces, real sandbox runs. Where it does
//! not, those cases print SKIP with the reason; they never count as passed.
//!
//! Usage: spam-sandbox-test DIR, where DIR (made by scripts/tests/spam-sandbox-test.sh)
//! holds bin/ (slopsh, slopbox links, sandbox-probe), src/input.txt, build/ and secret.
#![no_std]
#![no_main]
extern crate alloc;
use alloc::{ffi::CString, format, string::String, vec::Vec};
use sloplibc::{errln, ffi, outln};
use spam::sandbox::{self, Bind, Error, Limits, Outcome, Spec, Step};
use spam::sandbox_mounts::{self as mounts, Mount};
use spam::sandbox_spec::{self, MAX_COMPONENT, MAX_PATH};

sloplibc::entry!(main_test);

struct Checks {
    run: usize,
    failed: usize,
    skipped: usize,
}
impl Checks {
    fn check(&mut self, ok: bool, label: &str) {
        self.run += 1;
        if !ok {
            self.failed += 1;
            let _ = outln!("spam-sandbox-test: FAIL: {}", label);
        }
    }
    fn skip(&mut self, label: &str, reason: &str) {
        self.skipped += 1;
        let _ = outln!("spam-sandbox-test: SKIP: {} ({})", label, reason);
    }
}

const LIMITS: Limits = Limits {
    seconds: 60,
    cpu_seconds: None,
    file_size: None,
    processes: None,
    open_files: None,
    address_space: None,
};

fn spec<'a>(inputs: &'a [Bind<'a>], build: Bind<'a>, program: &'a str, args: &'a [&'a str], env: &'a [&'a str]) -> Spec<'a> {
    Spec { program, args, env, inputs, build, output: 1, limits: LIMITS, base_bin: None }
}

// ---------------------------------------------------------------------------
// Named specification cases.

fn named(c: &mut Checks) {
    let inputs = [Bind { host: "/usr/bin", inside: "/bin" }, Bind { host: "/srv/src", inside: "/src" }];
    let build = Bind { host: "/home/u/b", inside: "/build" };
    let ok = spec(&inputs, build, "/bin/slopsh", &["-c", "true"], &["PATH=/bin"]);
    c.check(sandbox_spec::check(&ok).is_ok(), "a valid specification is accepted");
    let mut base = ok;
    base.base_bin = Some(1);
    c.check(sandbox_spec::check(&base).is_ok(), "an input can be named as the base /bin");
    let mut bad = |label: &str, want: &str, change: &dyn Fn(&mut Spec)| {
        let mut s = ok;
        change(&mut s);
        let got = sandbox_spec::check(&s);
        let pass = got == Err(want);
        c.check(pass, label);
        if !pass {
            let _ = errln!("spam-sandbox-test: {}: got {:?}, want {}", label, got, want);
        }
    };
    bad("relative program", "path is not absolute", &|s| s.program = "bin/slopsh");
    bad("program outside every bind", "the program is not inside a bind", &|s| s.program = "/usr/bin/sh");
    bad("program equal to a bind target", "the program is not inside a bind", &|s| s.program = "/bin");
    bad("program with ..", "dot component in path", &|s| s.program = "/bin/../etc/x");
    bad("program with .", "dot component in path", &|s| s.program = "/bin/./slopsh");
    bad("program with //", "empty path component", &|s| s.program = "/bin//slopsh");
    bad("program with trailing /", "empty path component", &|s| s.program = "/bin/slopsh/");
    bad("NUL in program", "NUL in path", &|s| s.program = "/bin/a\0b");
    bad("NUL in an argument", "NUL in an argument or environment entry", &|s| s.args = &["a\0"]);
    bad("environment without =", "environment entry without '='", &|s| s.env = &["PATH"]);
    bad("empty variable name", "invalid environment variable name", &|s| s.env = &["=x"]);
    bad("variable name starting with a digit", "invalid environment variable name", &|s| s.env = &["1A=x"]);
    bad("variable name with -", "invalid environment variable name", &|s| s.env = &["A-B=x"]);
    bad("duplicate variable", "duplicate environment variable", &|s| s.env = &["A=1", "B=2", "A=3"]);
    bad("time limit 0", "time limit out of range", &|s| s.limits.seconds = 0);
    bad("time limit over a week", "time limit out of range", &|s| s.limits.seconds = 7 * 86400 + 1);
    bad("file-size limit 0", "a resource limit of 0", &|s| s.limits.file_size = Some(0));
    bad("infinite limit", "an infinite resource limit (use None)", &|s| s.limits.address_space = Some(u64::MAX));
    bad("three open files", "fewer than 4 open files", &|s| s.limits.open_files = Some(3));
    bad("negative output descriptor", "invalid output descriptor", &|s| s.output = -1);
    bad("base /bin outside the inputs", "the base /bin is not one of the inputs", &|s| s.base_bin = Some(2));
    bad("host root as input", "the host root cannot be a bind source", &|s| {
        s.inputs = &[Bind { host: "/", inside: "/r" }]
    });
    bad("/proc as input", "/proc, /sys and /dev cannot be bind sources", &|s| {
        s.inputs = &[Bind { host: "/proc/1", inside: "/r" }]
    });
    bad("/sys as input", "/proc, /sys and /dev cannot be bind sources", &|s| {
        s.inputs = &[Bind { host: "/sys", inside: "/r" }]
    });
    bad("/dev as build", "/proc, /sys and /dev cannot be bind sources", &|s| {
        s.build = Bind { host: "/dev/shm", inside: "/build" }
    });
    bad("bind over the sandbox root", "a bind cannot cover the sandbox root", &|s| {
        s.build = Bind { host: "/home/u/b", inside: "/" }
    });
    bad("bind on /proc", "a bind cannot cover or lie in /proc or /dev", &|s| {
        s.build = Bind { host: "/home/u/b", inside: "/proc" }
    });
    bad("bind inside /dev", "a bind cannot cover or lie in /proc or /dev", &|s| {
        s.build = Bind { host: "/home/u/b", inside: "/dev/x" }
    });
    bad("nested bind targets", "bind targets overlap", &|s| {
        s.build = Bind { host: "/home/u/b", inside: "/src/build" }
    });
    bad("equal bind targets", "bind targets overlap", &|s| {
        s.build = Bind { host: "/home/u/b", inside: "/bin" }
    });
    bad("build directory inside an input", "the build directory overlaps an input", &|s| {
        s.build = Bind { host: "/srv/src/out", inside: "/build" }
    });
    bad("input inside the build directory", "the build directory overlaps an input", &|s| {
        s.build = Bind { host: "/srv", inside: "/build" }
    });
    bad("relative host path", "path is not absolute", &|s| {
        s.build = Bind { host: "home/u/b", inside: "/build" }
    });
    let long = String::from("/") + &"a".repeat(MAX_COMPONENT + 1);
    let long = alloc::boxed::Box::leak(long.into_boxed_str());
    bad("over-long component", "path component too long", &|s| {
        s.build = Bind { host: long, inside: "/build" }
    });
    let many: Vec<Bind> = (0..65).map(|_| Bind { host: "/a", inside: "/a" }).collect();
    let many = alloc::boxed::Box::leak(many.into_boxed_slice());
    bad("65 inputs", "too many inputs", &|s| s.inputs = many);
    let mut sibling = ok;
    let siblings = [Bind { host: "/srv/src", inside: "/srcx" }, Bind { host: "/usr/bin", inside: "/bin" }];
    sibling.inputs = &siblings;
    c.check(sandbox_spec::check(&sibling).is_ok(), "/srcx and /src are not nested");
    let mut procx = ok;
    let procs = [Bind { host: "/procx", inside: "/procx" }, Bind { host: "/usr/bin", inside: "/bin" }];
    procx.inputs = &procs;
    c.check(sandbox_spec::check(&procx).is_ok(), "/procx is neither /proc nor below it");
    c.check(Step::ALL.iter().all(|s| Step::from_code(*s as u8) == Some(*s)), "every step code round-trips");
    for (step, errno, want) in [
        (Step::Setgroups, 1, true),
        (Step::UidMap, 13, true),
        (Step::GidMap, 1, true),
        (Step::UidMap, 22, false),
        (Step::Setgroups, 2, false),
        (Step::NestedUserNamespaces, 1, false),
        (Step::Bind, 1, false),
        (Step::Proc, 13, false),
    ] {
        c.check(sandbox::user_namespace_refusal(step, errno) == want,
            "EPERM/EACCES while writing setgroups/uid_map/gid_map (and only then) means no user namespaces");
    }
    let mut names: Vec<&str> = Step::ALL.iter().map(|s| s.name()).collect();
    names.sort_unstable();
    names.dedup();
    c.check(names.len() == Step::ALL.len(), "step names are unique");
}

// ---------------------------------------------------------------------------
// mountinfo parsing (the overlap check's input) and how a run's reports conclude.

fn mountinfo(c: &mut Checks) {
    let line = "36 35 98:0 /mnt1 /mnt/parent\\040x rw,noatime master:1 - ext3 /dev/root rw,errors=continue";
    let m = mounts::parse_line(line);
    c.check(m.as_ref().map(|m| (m.id, m.dev, m.root.as_str(), m.point.as_str(), m.fstype.as_str()))
        == Some((36, (98, 0), "/mnt1", "/mnt/parent x", "ext3")),
        "the proc(5) example line parses, with \\040 decoded");
    c.check(mounts::parse_line("36 35 98:0 /mnt1 /mnt2 rw,noatime - ext3 /dev/root rw").is_some(),
        "a line without optional fields parses");
    c.check(mounts::parse_line("36 35 98:0 /mnt1 /mnt2 rw,noatime a:1 b:2 c - ext3 /dev/root rw").is_some(),
        "several optional fields parse");
    for (bad, label) in [
        ("36 35 98:0 /mnt1 /mnt2 rw,noatime ext3 /dev/root rw", "no separator"),
        ("36 35 98:0 /mnt1 /mnt2 rw a:1 - ext3 /dev/root", "too few fields after the separator"),
        ("x 35 98:0 /mnt1 /mnt2 rw - ext3 /dev/root rw", "a mount id that is not a number"),
        ("36 35 98-0 /mnt1 /mnt2 rw - ext3 /dev/root rw", "a device without ':'"),
        ("36 35 98:0 mnt1 /mnt2 rw - ext3 /dev/root rw", "a relative root"),
        ("36 35 98:0 /a\\08 /mnt2 rw - ext3 /dev/root rw", "a non-octal escape digit"),
        ("36 35 98:0 /a\\04 /mnt2 rw - ext3 /dev/root rw", "a short escape"),
        ("36 35 98:0 /a\\000 /mnt2 rw - ext3 /dev/root rw", "an escaped NUL"),
        ("36 35 98:0 /a\\777 /mnt2 rw - ext3 /dev/root rw", "an escape above 0377"),
        ("36 35 98:0 /a\\377 /mnt2 rw - ext3 /dev/root rw", "an escape that is not UTF-8"),
        ("36 35 98:0 /mnt1 /mnt2 rw -  /dev/root rw", "an empty filesystem type"),
        ("", "an empty line"),
    ] {
        c.check(mounts::parse_line(bad).is_none(), &format!("mountinfo refused: {}", label));
    }
    let long = format!("36 35 98:0 /{} /mnt2 rw - ext3 /dev/root rw", "a".repeat(5000));
    c.check(mounts::parse_line(&long).is_none(), "mountinfo refused: a path over 4,096 bytes");
    let many = format!("36 35 98:0 /a /b rw{} - ext3 /dev/root rw", " x:1".repeat(60));
    c.check(mounts::parse_line(&many).is_none(), "mountinfo refused: over 64 fields");
    let text = "1 0 0:1 / / rw - rootfs rootfs rw\n22 1 0:20 /home/u/b /alias rw - tmpfs t rw\n";
    c.check(mounts::find(text, 22).map(|m| m.root) == Some(String::from("/home/u/b")), "find a mount by id");
    c.check(mounts::find(text, 23).is_none(), "an absent id is not found");
    let ns = "391 31 0:7 net:[4026532861] /run/docker/netns/57813cf6f8e2 rw shared:349 - nsfs nsfs rw";
    let table = format!("{ns}\n{text}");
    c.check(mounts::find(&table, 22).and_then(|m| mounts::filesystem_path(&m, "/alias/src"))
        .as_deref() == Some("/home/u/b/src"), "an unrelated network namespace preserves bind resolution");
    c.check(mounts::find(&format!("{text}{ns}\n"), 22) == mounts::find(text, 22),
        "a trailing namespace mount preserves the requested mount");
    c.check(mounts::find(&table, 391).is_none(), "a namespace handle is not a directory root");
    c.check(mounts::parse_line(ns).is_none(), "a namespace handle cannot yield a path-backed Mount");
    c.check(mounts::find(&format!("{text}392 31 0:7 mnt:[42] /x rw - nsfs nsfs rw"), 22).is_some(),
        "an unrelated mount namespace is also accepted");
    c.check(mounts::find(&table, 23).is_none(), "a namespace cannot supply a missing mount");
    c.check(mounts::find(&format!("{table}391 1 0:21 / /x rw - tmpfs t rw\n"), 391).is_none(),
        "a namespace sharing the requested id still refuses lookup");
    c.check(mounts::find(&format!("{ns}\n22 1 0:20 relative /alias rw - tmpfs t rw"), 22).is_none(),
        "a malformed requested root is refused alongside nsfs");
    for bad in [
        "net:[4026532861] /x rw - tmpfs t rw",
        "net:[bad] /x rw - nsfs nsfs rw",
        "net:[0] /x rw - nsfs nsfs rw",
        "net:[+42] /x rw - nsfs nsfs rw",
        "net:[4294967296] /x rw - nsfs nsfs rw",
        "unknown:[42] /x rw - nsfs nsfs rw",
        "net:[42] /x rw - nsfs  rw",
        "net:[42] relative rw - nsfs nsfs rw",
        "net:[42] /x rw - nsfs nsfs",
    ] {
        c.check(mounts::find(&format!("{text}391 31 0:7 {bad}\n"), 22).is_none(),
            &format!("malformed unrelated mount refused: {bad}"));
    }
    c.check(mounts::find(&format!("{}garbage\n", text), 22).is_none(), "one malformed line refuses the whole text");
    c.check(mounts::find(&format!("{}22 1 0:21 / /x rw - tmpfs t rw\n", text), 22).is_none(),
        "a duplicate mount id is refused");
    let lines: Vec<String> = (0..40_000).map(|i| format!("{} 0 0:1 / /m{} rw - tmpfs t rw\n", i, i)).collect();
    let small = lines[..1000].concat();
    let huge = lines.concat();
    c.check(huge.len() > mounts::MAX_MOUNTINFO && mounts::find(&small, 5).is_some() && mounts::find(&huge, 5).is_none(),
        "mountinfo over 1 MiB is refused (the same lines under it are not)");
    c.check(mounts::fdinfo_mount_id("pos:\t0\nflags:\t02100000\nmnt_id:\t31\nino:\t5\n") == Some(31),
        "the mount id is read from fdinfo");
    c.check(mounts::fdinfo_mount_id("pos:\t0\nflags:\t0\n").is_none(), "fdinfo without mnt_id gives none");
    let bind = Mount { id: 22, dev: (0, 20), root: String::from("/home/u/b/sub"), point: String::from("/alias"), fstype: String::from("tmpfs") };
    let root = Mount { id: 1, dev: (0, 20), root: String::from("/"), point: String::from("/"), fstype: String::from("tmpfs") };
    for (m, path, want, label) in [
        (&bind, "/alias", Some("/home/u/b/sub"), "the mount point itself is the mount's root"),
        (&bind, "/alias/x/y", Some("/home/u/b/sub/x/y"), "a path below a bind of a subdirectory"),
        (&root, "/home/u/b", Some("/home/u/b"), "a path below the filesystem's root"),
        (&root, "/", Some("/"), "the root itself"),
        (&bind, "/aliasx", None, "a sibling with the mount point as a string prefix is not below it"),
        (&bind, "/other", None, "a path not below the mount point"),
        (&bind, "/alias/../x", None, "'..' is refused"),
        (&bind, "alias", None, "a relative path is refused"),
    ] {
        c.check(mounts::filesystem_path(m, path).as_deref() == want, label);
    }
    for (a, b, want) in [
        ("/home/u/b", "/home/u/b", true),
        ("/home/u/b", "/home/u/b/sub", true),
        ("/home/u/b/sub", "/home/u/b", true),
        ("/", "/x", true),
        ("/home/u/b", "/home/u/bb", false),
        ("/home/u/a", "/home/u/b", false),
    ] {
        c.check(mounts::nested(a, b) == want, &format!("nested({}, {}) is {}", a, b, want));
    }
}

fn message(kind: u8, step: u8, value: i32) -> [u8; sandbox::MESSAGE] {
    let v = value.to_le_bytes();
    [kind, step, v[0], v[1], v[2], v[3]]
}

fn conclusions(c: &mut Checks) {
    let status = |s: i32| message(sandbox::REPORT_STATUS, 0, s);
    let setup = message(sandbox::REPORT_SETUP, Step::Overlap as u8, 17);
    let output = message(sandbox::REPORT_OUTPUT, 0, 28);
    let lost = message(sandbox::REPORT_LOST, 0, 10);
    let show = |r: Result<Outcome, Error>| format!("{:?}", r);
    for (reports, waited, timed_out, want, label) in [
        (Vec::from(status(3 << 8)), Ok(0), false, show(Ok(Outcome::Exited(3))), "the script's exit status"),
        (Vec::from(status(9)), Ok(0), false, show(Ok(Outcome::Signaled(9))), "the script's signal"),
        (Vec::from(status(0)), Err(10), false, show(Ok(Outcome::Exited(0))),
            "the reported status counts when the init was reaped by someone else (ECHILD)"),
        (Vec::new(), Err(10), false, show(Err(Error::Lost(-10))), "no report and a failed wait"),
        (Vec::new(), Ok(9), false, show(Err(Error::Lost(9))), "no report and a killed init"),
        ([output, status(0)].concat(), Ok(0), false, show(Err(Error::Output(28))), "an output failure beats a status"),
        ([output].concat(), Ok(0), true, show(Err(Error::Output(28))), "an output failure beats the time limit"),
        ([setup, output].concat(), Ok(0), false, show(Err(Error::Setup { step: Step::Overlap, errno: 17 })),
            "a setup failure wins"),
        (Vec::from(message(sandbox::REPORT_SETUP, 250, 1)), Ok(5), false, show(Err(Error::Lost(5))),
            "an unknown step code is a lost sandbox"),
        (Vec::from(status(0)), Ok(0), true, show(Ok(Outcome::TimedOut)), "the time limit beats a status"),
        ([lost, status(0)].concat(), Ok(0), false, show(Err(Error::Lost(-10))), "a lost report beats a status"),
    ] {
        c.check(show(sandbox::conclude(&reports, waited, timed_out)) == want, &format!("conclude: {}", label));
    }
}

// ---------------------------------------------------------------------------
// Generated specifications against an independent oracle.

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    fn below(&mut self, n: usize) -> usize {
        (self.next() % n as u64) as usize
    }
    fn pick<'a>(&mut self, items: &[&'a str]) -> &'a str {
        items[self.below(items.len())]
    }
}

fn gen_path(r: &mut Rng) -> String {
    const POOL: [&str; 16] = ["/", "/a", "/a/b", "/ab", "/b", "/proc", "/procx", "/proc/1", "/dev",
        "/dev/null", "/sys", "/sys/x", "/a/b/c", "/bin", "/bin/sh", "/build"];
    const PIECES: [&str; 12] = ["a", "b", "ab", ".", "..", "", "proc", "dev", "sys", "bin", "x\0y", "build"];
    match r.below(4) {
        0 => String::from(r.pick(&POOL)),
        1 => {
            let mut s = String::new();
            if r.below(8) != 0 {
                s.push('/');
            }
            let n = r.below(4);
            for i in 0..n {
                if i > 0 {
                    s.push('/');
                }
                s.push_str(r.pick(&PIECES));
            }
            if r.below(6) == 0 {
                s.push('/');
            }
            s
        }
        2 => {
            let mut s = String::from(r.pick(&POOL));
            if s != "/" {
                s.push('/');
            }
            s.push_str(r.pick(&PIECES));
            s
        }
        _ => {
            let n = MAX_COMPONENT - 1 + r.below(3);
            let mut s = String::from("/a/");
            for _ in 0..n {
                s.push('c');
            }
            if r.below(3) == 0 {
                while s.len() < MAX_PATH + 1 - r.below(3) {
                    s.push_str("/ddddddd");
                }
                s.truncate(MAX_PATH + 1 - r.below(3));
                while s.ends_with('/') {
                    s.pop();
                }
            }
            s
        }
    }
}

/// The oracle: written independently from component vectors instead of string
/// prefixes, checking the same documented rules.
mod oracle {
    use super::*;
    pub fn comps(p: &str) -> Option<Vec<&str>> {
        if p.len() > MAX_PATH || p.contains('\0') || !p.starts_with('/') {
            return None;
        }
        if p == "/" {
            return Some(Vec::new());
        }
        let parts: Vec<&str> = p[1..].split('/').collect();
        for part in &parts {
            if part.is_empty() || *part == "." || *part == ".." || part.len() > MAX_COMPONENT {
                return None;
            }
        }
        Some(parts)
    }
    fn within(outer: &[&str], inner: &[&str]) -> bool {
        inner.len() >= outer.len() && inner[..outer.len()] == *outer
    }
    pub fn accepts(s: &Spec) -> bool {
        let mut binds: Vec<Bind> = s.inputs.to_vec();
        binds.push(s.build);
        if s.inputs.len() > 64 {
            return false;
        }
        let mut hosts = Vec::new();
        let mut insides = Vec::new();
        for b in &binds {
            let (Some(h), Some(i)) = (comps(b.host), comps(b.inside)) else { return false };
            if h.is_empty() || i.is_empty() {
                return false;
            }
            if ["proc", "sys", "dev"].contains(&h[0]) {
                return false;
            }
            if ["proc", "dev"].contains(&i[0]) {
                return false;
            }
            hosts.push(h);
            insides.push(i);
        }
        for a in 0..insides.len() {
            for b in 0..insides.len() {
                if a != b && within(&insides[a], &insides[b]) {
                    return false;
                }
            }
        }
        let build_host = &hosts[hosts.len() - 1];
        for h in &hosts[..hosts.len() - 1] {
            if within(h, build_host) || within(build_host, h) {
                return false;
            }
        }
        let Some(program) = comps(s.program) else { return false };
        if !insides.iter().any(|i| program.len() > i.len() && within(i, &program)) {
            return false;
        }
        if s.args.len() > 1024 || s.env.len() > 1024 {
            return false;
        }
        let bytes: usize = s.program.len() + 1 + s.args.iter().chain(s.env.iter()).map(|x| x.len() + 1).sum::<usize>();
        if bytes > 128 * 1024 || s.args.iter().chain(s.env.iter()).any(|x| x.contains('\0')) {
            return false;
        }
        let mut names: Vec<&str> = Vec::new();
        for e in s.env {
            let Some(eq) = e.find('=') else { return false };
            let name = &e[..eq];
            let ok = !name.is_empty()
                && !name.as_bytes()[0].is_ascii_digit()
                && name.bytes().all(|b| b == b'_' || b.is_ascii_alphanumeric());
            if !ok || names.contains(&name) {
                return false;
            }
            names.push(name);
        }
        let l = s.limits;
        if l.seconds == 0 || l.seconds > 604_800 {
            return false;
        }
        for v in [l.cpu_seconds, l.file_size, l.processes, l.open_files, l.address_space].into_iter().flatten() {
            if v == 0 || v == u64::MAX {
                return false;
            }
        }
        if matches!(l.open_files, Some(1..=3)) {
            return false;
        }
        if s.base_bin.is_some_and(|i| i >= s.inputs.len()) {
            return false;
        }
        s.output >= 0
    }
}

fn generated(c: &mut Checks) {
    const ENV: [&str; 9] = ["A=1", "PATH=/bin", "=x", "1A=2", "A_B=", "noequals", "a\0=b", "B=2", "_x=y"];
    const ARGS: [&str; 4] = ["-c", "true", "a\0b", ""];
    let mut r = Rng(0x5eed_5a4d_b0c5_0001);
    let mut accepted = 0;
    let mut mismatches = 0;
    let total = 12_000;
    // Each case starts from a valid specification; every field is replaced by a
    // generated (often invalid) value with probability 1/12, so both outcomes and
    // every single rule are exercised.
    const VALID_HOSTS: [&str; 3] = ["/srv/in0", "/srv/in1", "/srv/in2"];
    const VALID_INSIDE: [&str; 3] = ["/in0", "/in1", "/deps/in2"];
    for case in 0..total {
        let n_inputs = r.below(4);
        let mut paths: Vec<String> = Vec::new();
        for i in 0..n_inputs {
            let swap = r.below(12) == 0;
            paths.push(if swap { gen_path(&mut r) } else { String::from(VALID_HOSTS[i % 3]) });
            let swap = r.below(12) == 0;
            paths.push(if swap { gen_path(&mut r) } else { String::from(VALID_INSIDE[i % 3]) });
        }
        let swap = r.below(12) == 0;
        paths.push(if swap { gen_path(&mut r) } else { String::from("/home/u/build") });
        let swap = r.below(12) == 0;
        paths.push(if swap { gen_path(&mut r) } else { String::from("/build") });
        let mut inputs = Vec::new();
        for i in 0..n_inputs {
            inputs.push(Bind { host: &paths[2 * i], inside: &paths[2 * i + 1] });
        }
        let build = Bind { host: &paths[2 * n_inputs], inside: &paths[2 * n_inputs + 1] };
        let program_owned = match r.below(12) {
            0 => gen_path(&mut r),
            1..=5 => format!("{}/prog", build.inside),
            _ => match inputs.first() {
                Some(b) => format!("{}/sh", b.inside),
                None => String::from("/build/sh"),
            },
        };
        let env: Vec<&str> = (0..r.below(4))
            .map(|i| if r.below(12) == 0 { r.pick(&ENV) } else { ["A=1", "PATH=/bin", "B=2", "_x=y"][i] })
            .collect();
        let args: Vec<&str> = (0..r.below(3))
            .map(|_| if r.below(12) == 0 { r.pick(&ARGS) } else { "-c" })
            .collect();
        let limit = |r: &mut Rng| match r.below(24) {
            0 => Some(0),
            1 => Some(u64::MAX),
            2 => Some(3),
            3..=8 => Some(1 << 20),
            _ => None,
        };
        let limits = Limits {
            seconds: if r.below(12) == 0 { [0u32, 1, 60, 604_800, 604_801][r.below(5)] } else { 60 },
            cpu_seconds: limit(&mut r),
            file_size: limit(&mut r),
            processes: limit(&mut r),
            open_files: limit(&mut r),
            address_space: limit(&mut r),
        };
        let s = Spec {
            program: &program_owned,
            args: &args,
            env: &env,
            inputs: &inputs,
            build,
            output: if r.below(24) == 0 { -1 } else { 1 },
            limits,
            base_bin: match r.below(12) {
                0 => Some(r.below(5)),
                1..=4 => Some(0),
                _ => None,
            },
        };
        let got = sandbox_spec::check(&s).is_ok();
        if got {
            accepted += 1;
        }
        if got != oracle::accepts(&s) {
            mismatches += 1;
            if mismatches <= 5 {
                let _ = errln!("spam-sandbox-test: case {}: check {} oracle {}: {:?}", case, got, !got, s);
            }
        }
    }
    let _ = outln!("spam-sandbox-test: {} generated specifications, {} accepted, {} mismatches",
        total, accepted, mismatches);
    c.check(mismatches == 0, "12,000 generated specifications agree with the oracle");
    c.check(accepted >= total / 5 && accepted <= total * 4 / 5, "the generator reaches both outcomes often (20-80 % accepted)");
    // Generated paths: check_path agrees with the component oracle.
    let mut path_mismatch = 0;
    for _ in 0..12_000 {
        let p = gen_path(&mut r);
        if sandbox_spec::check_path(&p).is_ok() != oracle::comps(&p).is_some() {
            path_mismatch += 1;
        }
    }
    c.check(path_mismatch == 0, "12,000 generated paths agree with the oracle");
}

// ---------------------------------------------------------------------------
// Real runs.

fn cs(s: &str) -> CString {
    CString::new(s).unwrap_or_default()
}

fn read_file(path: &str) -> Option<Vec<u8>> {
    spam::fs::read_external(path, 1 << 20, false).ok()
}

fn exists(path: &str) -> bool {
    let p = cs(path);
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: p terminated, st writable.
    unsafe { ffi::fstatat(ffi::AT_FDCWD, p.as_ptr(), st.as_mut_ptr(), 0x100) == 0 }
}

struct Env {
    dir: String,
    bin: String,
    src: String,
    build: String,
    log: String,
}

fn run(e: &Env, program: &str, args: &[&str], seconds: u32, leak: bool) -> Result<Outcome, Error> {
    let log = cs(&e.log);
    // SAFETY: path terminated; mode for O_CREAT.
    let out = unsafe { ffi::openat(ffi::AT_FDCWD, log.as_ptr(), ffi::O_WRONLY | ffi::O_CREAT | 0o1000 | ffi::O_CLOEXEC, 0o600) };
    let mut leaked = -1;
    if leak {
        let secret = cs(&format!("{}/secret", e.dir));
        // SAFETY: deliberately inheritable: the sandbox must not pass it on.
        leaked = unsafe { ffi::openat(ffi::AT_FDCWD, secret.as_ptr(), 0) };
    }
    let inputs = [Bind { host: &e.bin, inside: "/bin" }, Bind { host: &e.src, inside: "/src" }];
    let env = ["PATH=/bin", "HOME=/build"];
    let mut limits = LIMITS;
    limits.seconds = seconds;
    // The suite's bin/ is the test user's copy, not a base system's /bin.
    let spec = Spec { program, args, env: &env, inputs: &inputs, build: Bind { host: &e.build, inside: "/build" }, output: out, limits, base_bin: None };
    let r = sandbox::run(&spec);
    // SAFETY: descriptors opened above.
    unsafe {
        ffi::close(out);
        if leaked >= 0 {
            ffi::close(leaked);
        }
    }
    r
}

fn sandbox_processes() -> usize {
    let mut n = 0;
    for pid in 2..65536 {
        if let Some(cmd) = read_file(&format!("/proc/{}/cmdline", pid)) {
            if cmd.starts_with(b"/bin/sandbox-probe") {
                n += 1;
            }
        }
    }
    n
}

/// A positively detected restriction of this host that keeps an ordinary user from
/// running the sandbox, found independently of the sandbox itself: a system-call filter
/// refusing unshare (unshare(0), which the kernel always allows, fails with EPERM),
/// user namespaces switched off by a sysctl, or a /proc partly covered by other mounts
/// (as a container's runtime does), which forbids mounting a new proc.
fn restricted_host() -> Option<String> {
    // SAFETY: unshare(0) changes nothing.
    if unsafe { ffi::unshare(0) } != 0 && ffi::errno() == ffi::EPERM {
        return Some(String::from("a system-call filter refuses unshare (unshare(0) failed with EPERM)"));
    }
    let sysctl = |path: &str| read_file(path).map(|v| String::from(String::from_utf8_lossy(&v).trim()));
    if sysctl("/proc/sys/user/max_user_namespaces").as_deref() == Some("0") {
        return Some(String::from("user namespaces are switched off (user.max_user_namespaces = 0)"));
    }
    if sysctl("/proc/sys/kernel/unprivileged_userns_clone").as_deref() == Some("0") {
        return Some(String::from("unprivileged user namespaces are switched off (kernel.unprivileged_userns_clone = 0)"));
    }
    let mountinfo = String::from_utf8_lossy(&read_file("/proc/self/mountinfo").unwrap_or_default()).into_owned();
    for line in mountinfo.lines() {
        if let Some(point) = line.split(' ').nth(4) {
            if point.starts_with("/proc/") && point != "/proc/sys/fs/binfmt_misc" {
                return Some(format!("/proc is partly covered by other mounts ({}), as in a container", point));
            }
        }
    }
    None
}

/// Refusals decided before any namespace exists: they run everywhere.
fn refusals_without_namespaces(c: &mut Checks, e: &Env) {
    let refused = |out: i32, build: &str| -> Result<Outcome, Error> {
        let inputs = [Bind { host: &e.bin, inside: "/bin" }, Bind { host: &e.src, inside: "/src" }];
        let spec = Spec {
            program: "/bin/slopsh",
            args: &["-c", "echo ran > /build/refused-ran"],
            env: &["PATH=/bin"],
            inputs: &inputs,
            build: Bind { host: build, inside: "/build" },
            output: out,
            limits: LIMITS,
            base_bin: None,
        };
        sandbox::run(&spec)
    };
    // The base /bin rule runs before any namespace exists. The suite's bin/ belongs to
    // whoever runs it: refused for an ordinary user, accepted when root made it.
    let base = sandbox::check_base_bin(&e.bin);
    // SAFETY: geteuid has no arguments.
    if unsafe { ffi::geteuid() } == 0 {
        c.check(base.is_ok(), "a root-owned bin/ of regular files and local links passes the base /bin rule");
        if let Err(err) = base {
            let _ = errln!("spam-sandbox-test: got {:?}", err);
        }
    } else {
        c.check(base == Err(Error::BaseBin { entry: String::from("."), problem: "the directory is not owned by root" }),
            "a bin/ the user owns fails the base /bin rule at the directory");
    }
    let dir = cs(&e.dir);
    // SAFETY: path terminated; directory read-only.
    let dir_fd = unsafe { ffi::openat(ffi::AT_FDCWD, dir.as_ptr(), ffi::O_DIRECTORY | ffi::O_CLOEXEC) };
    c.check(refused(dir_fd, &e.build) == Err(Error::Unsafe("the output must be a regular file or a pipe")),
        "a directory as output is refused");
    let log = cs(&e.log);
    // SAFETY: path terminated; mode for O_CREAT. Created first: O_PATH cannot create.
    let ok_fd = unsafe { ffi::openat(ffi::AT_FDCWD, log.as_ptr(), ffi::O_WRONLY | ffi::O_CREAT | ffi::O_CLOEXEC, 0o600) };
    // SAFETY: path terminated.
    let path_fd = unsafe { ffi::openat(ffi::AT_FDCWD, log.as_ptr(), ffi::O_PATH | ffi::O_CLOEXEC) };
    c.check(refused(path_fd, &e.build) == Err(Error::Unsafe("the output is an O_PATH descriptor")),
        "an O_PATH output is refused");
    // SAFETY: path terminated.
    let read_fd = unsafe { ffi::openat(ffi::AT_FDCWD, log.as_ptr(), ffi::O_CLOEXEC) };
    c.check(refused(read_fd, &e.build) == Err(Error::Unsafe("the output is not open for writing")),
        "a read-only output is refused");
    c.check(refused(ok_fd, &format!("{}/open-build", e.dir))
        == Err(Error::Unsafe("the build directory must be the caller's own, mode 0700")),
        "a build directory with mode 0755 is refused");
    c.check(refused(ok_fd, &format!("{}/link-build", e.dir)) == Err(Error::Unsafe("a host path contains a symbolic link")),
        "a symbolic link in a host path is refused");
    c.check(!exists(&format!("{}/refused-ran", e.build)), "no refused run executed the script");
    for fd in [dir_fd, path_fd, read_fd, ok_fd] {
        // SAFETY: descriptors opened above.
        unsafe { ffi::close(fd) };
    }
}

fn real(c: &mut Checks, e: &Env) {
    // SAFETY: geteuid has no arguments.
    if unsafe { ffi::geteuid() } == 0 {
        let marker = format!("{}/root-ran", e.build);
        let r = run(e, "/bin/slopsh", &["-c", "echo ran > /build/root-ran"], 10, false);
        c.check(r == Err(Error::Root), "the sandbox refuses to run as uid 0");
        c.check(!exists(&marker), "a refused run executes nothing");
        c.skip("sandbox runs as an ordinary user", "running as root: builds are refused for uid 0");
        return;
    }
    refusals_without_namespaces(c, e);
    // Decided before any sandbox runs, by looking at the host itself; a sandbox
    // failure is a SKIP only when it is the failure this restriction causes.
    let restriction = restricted_host();
    let first = run(e, "/bin/slopsh", &["-c", "echo built > /build/out.txt && cat /src/input.txt >> /build/out.txt"], 60, false);
    let expected_failure = match (&restriction, &first) {
        (Some(_), Err(Error::UserNamespaces(_))) => true,
        (Some(why), Err(Error::Setup { step: Step::Proc, errno: ffi::EPERM })) => why.contains("/proc"),
        _ => false,
    };
    if let (true, Some(why)) = (expected_failure, &restriction) {
        let reason = format!("{}; the first run ended with {:?}", why, first);
        for label in ["normal script", "writes outside", "reads outside", "network", "privileges",
                      "descriptors", "time limit", "leftover processes"] {
            c.skip(label, &reason);
        }
        return;
    }
    if let Some(why) = &restriction {
        let _ = outln!("spam-sandbox-test: note: {} (but the sandbox ran, so nothing is skipped)", why);
    }
    c.check(first == Ok(Outcome::Exited(0)), "a normal script runs and exits 0");
    if first != Ok(Outcome::Exited(0)) {
        let _ = errln!("spam-sandbox-test: first run: {:?}: {}", first,
            String::from_utf8_lossy(&read_file(&e.log).unwrap_or_default()));
    }
    c.check(read_file(&format!("{}/out.txt", e.build)).as_deref() == Some(b"built\ninput data\n"),
        "the caller sees the script's output");
    c.check(run(e, "/bin/slopsh", &["-c", "exit 7"], 60, false) == Ok(Outcome::Exited(7)), "exit status 7 is returned");
    c.check(run(e, "/bin/env", &[], 60, false) == Ok(Outcome::Exited(0))
        && read_file(&e.log).as_deref() == Some(b"PATH=/bin\nHOME=/build\n"), "the environment is exactly the specification's");
    let secret = format!("{}/secret", e.dir);
    for path in ["/x", "/bin/x", "/src/x", "/tmp/x", "/proc/self/root/x", "/build/../x", secret.as_str()] {
        let r = run(e, "/bin/sandbox-probe", &["write", path], 60, false);
        c.check(matches!(r, Ok(Outcome::Exited(n)) if n != 0), "a write outside the build directory fails");
    }
    c.check(!exists(&format!("{}/x", e.src)) && !exists(&format!("{}/x", e.bin)), "no file appeared in an input");
    let r = run(e, "/bin/sandbox-probe", &["read", &secret], 60, false);
    c.check(r == Ok(Outcome::Exited(2)), "a host file outside the inputs cannot be read (ENOENT)");
    c.check(run(e, "/bin/sandbox-probe", &["ifaces"], 60, false) == Ok(Outcome::Exited(0)), "only a down loopback exists");
    c.check(run(e, "/bin/sandbox-probe", &["connect", "127.0.0.1", "9"], 60, false) == Ok(Outcome::Exited(101)),
        "a connection fails with ENETUNREACH");
    c.check(run(e, "/bin/sandbox-probe", &["caps"], 60, false) == Ok(Outcome::Exited(0)), "no capabilities, no_new_privs");
    c.check(run(e, "/bin/sandbox-probe", &["mount"], 60, false) == Ok(Outcome::Exited(1)), "mount fails with EPERM");
    c.check(run(e, "/bin/sandbox-probe", &["seccomp"], 60, false) == Ok(Outcome::Exited(0)), "seccomp restrictions and fork/exec inheritance");
    c.check(run(e, "/bin/sandbox-probe", &["namespace-limit"], 60, false) == Ok(Outcome::Exited(0)), "max_user_namespaces is zero inside");
    c.check(run(e, "/bin/sandbox-probe", &["userns"], 60, false) == Ok(Outcome::Exited(1)), "no nested user namespace (EPERM)");
    c.check(run(e, "/bin/sandbox-probe", &["fds"], 60, true) == Ok(Outcome::Exited(0)), "no descriptor leaks in");
    c.check(run(e, "/bin/sandbox-probe", &["spin"], 2, false) == Ok(Outcome::TimedOut), "the time limit ends a spinning script");
    c.check(run(e, "/bin/slopsh", &["-c", "/bin/sandbox-probe daemon; exit 0"], 60, false) == Ok(Outcome::Exited(0)),
        "a daemonising script ends");
    c.check(sandbox_processes() == 0, "no sandbox process is left running");
}

fn main_test(args: sloplibc::args::Args) -> i32 {
    let mut c = Checks { run: 0, failed: 0, skipped: 0 };
    named(&mut c);
    mountinfo(&mut c);
    conclusions(&mut c);
    generated(&mut c);
    let dir = args.into_iter().nth(1).map(|a| String::from_utf8_lossy(a).into_owned());
    match dir {
        Some(dir) => {
            let e = Env {
                bin: format!("{}/bin", dir),
                src: format!("{}/src", dir),
                build: format!("{}/build", dir),
                log: format!("{}/output.log", dir),
                dir,
            };
            real(&mut c, &e);
        }
        None => c.skip("real sandbox runs", "no directory argument"),
    }
    let _ = outln!("spam-sandbox-test: {} ({} checks, {} skipped)",
        if c.failed == 0 { "PASS" } else { "FAIL" }, c.run, c.skipped);
    i32::from(c.failed != 0)
}
