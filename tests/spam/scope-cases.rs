//! Stage 8 #8 (D-093): scope selection, profile names, path construction, link
//! planning, the link record and the refused pre-profile layout.
use super::Checks;
use alloc::{
    collections::{BTreeMap, BTreeSet},
    ffi::CString,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use sloplibc::ffi;
use spam::{
    database::{Database, File, Reason, Record, Selection},
    fs::{Error, Policy},
    links::{self, Entry, Plan, Record as Record2, Refusal, Release},
    scope::{self, Kind, Target},
    store,
};

fn set(names: &[&str]) -> BTreeSet<String> {
    names.iter().map(|s| s.to_string()).collect()
}
fn list(names: &[&str]) -> Vec<String> {
    names.iter().map(|s| s.to_string()).collect()
}
fn observed(entries: &[(&str, Entry)]) -> BTreeMap<String, Entry> {
    entries.iter().map(|(n, e)| (n.to_string(), *e)).collect()
}
fn link(path: &str, target: &str) -> File {
    File { target: target.to_string(), ..file(path, "symlink") }
}
fn file(path: &str, kind: &str) -> File {
    File {
        path: path.to_string(),
        kind: kind.to_string(),
        mode: if kind == "directory" { 0o755 } else if kind == "symlink" { 0o777 } else { 0o755 },
        size: 0,
        hash: "0".repeat(64),
        target: if kind == "symlink" { "x".to_string() } else { String::new() },
    }
}

pub(super) fn run(c: &mut Checks) {
    // Scope selection (decision 7, answers I and J): uid 0 / ordinary × no flag /
    // --user / --system / both × a change or a read-only query.
    use scope::Refusal as R;
    for read_only in [false, true] {
        for (uid, user, system, expected) in [
            (0, false, false, Ok(Kind::System)),
            (1000, false, false, Ok(Kind::User)),
            (1000, true, false, Ok(Kind::User)),
            (0, false, true, Ok(Kind::System)),
            (1000, false, true, if read_only { Ok(Kind::System) } else { Err("refused") }),
            (0, true, false, Ok(Kind::User)),
            (0, true, true, Err("usage")),
            (1000, true, true, Err("usage")),
            (1, false, false, Ok(Kind::User)),
            (u32::MAX, false, true, if read_only { Ok(Kind::System) } else { Err("refused") }),
        ] {
            let got = match scope::select(uid, user, system, read_only) {
                Ok(k) => Ok(k),
                Err(R::Usage(_)) => Err("usage"),
                Err(R::Refused(_)) => Err("refused"),
            };
            c.check(got == expected, "scope: selection by uid, flags and read-only");
        }
    }
    c.check(
        matches!(scope::select(1000, false, true, false), Err(R::Refused(m)) if m.contains("--system requires root")),
        "scope: --system as a user names the requirement",
    );

    // Profile names.
    for ok in ["default", "work", "a", "A.b_c-d", "0", "x".repeat(64).as_str(), "py3.12"] {
        c.check(scope::valid_profile(ok), "scope: valid profile name");
    }
    for bad in [
        "", ".", "..", ".hidden", "-x", "_x", "a/b", "a b", "é", "x\n", "a:b",
        "x".repeat(65).as_str(), "../x", "a\0b",
    ] {
        c.check(!scope::valid_profile(bad), "scope: invalid profile name refused");
    }

    // Path construction.
    let t = Target::new(Kind::User, None, "default", Some("/home/u")).unwrap();
    c.check(
        t.state == "/home/u/.local/share/spam" && t.bin.as_deref() == Some("/home/u/.local/bin"),
        "scope: user default state and ~/.local/bin",
    );
    c.check(
        t.shown_profile() == "/home/u/.local/share/spam/profiles/default"
            && t.policy() == Policy::Private,
        "scope: user profile path and private policy",
    );
    let t = Target::new(Kind::User, None, "default", Some("//home//u/")).unwrap();
    c.check(
        t.state == "/home/u/.local/share/spam" && t.bin.as_deref() == Some("/home/u/.local/bin"),
        "scope: HOME is normalised",
    );
    let t = Target::new(Kind::User, None, "work", Some("/home/u")).unwrap();
    c.check(
        t.bin.is_none() && t.shown_profile() == "/home/u/.local/share/spam/profiles/work",
        "scope: a named profile has no ~/.local/bin links",
    );
    let t = Target::new(Kind::User, Some("/s//x/"), "default", Some("/home/u")).unwrap();
    c.check(
        t.bin.is_none()
            && t.state == "/s//x/"
            && t.shown_profile() == "/s/x/profiles/default"
            && t.given_profile() == "/s//x/profiles/default",
        "scope: --root is independent and never links",
    );
    let t = Target::new(Kind::System, None, "default", None).unwrap();
    c.check(
        t.state == "/var/lib/spam" && t.bin.is_none() && t.policy() == Policy::Shared && t.public,
        "scope: system state is /var/lib/spam without links",
    );
    c.check(
        Target::new(Kind::System, Some("/x"), "default", None).is_ok_and(|t| t.state == "/x" && !t.public),
        "scope: system with --root is not the public system path",
    );
    for home in [None, Some("/"), Some("relative"), Some(""), Some("//")] {
        c.check(
            matches!(Target::new(Kind::User, None, "default", home), Err(Error::Invalid(m)) if m == "set HOME or pass --root DIR"),
            "scope: user scope needs an absolute HOME",
        );
    }
    c.check(
        matches!(Target::new(Kind::User, Some("/x"), "../p", None), Err(Error::Invalid(_))),
        "scope: invalid profile refused by Target",
    );
    c.check(
        scope::link_text("/h//s/", "prog") == "/h/s/profiles/default/current/tree/bin/prog",
        "scope: link text goes through the default profile's current pointer",
    );

    // Link planning (D-093 answers a and b, items 2 and 3): one rule for
    // created (links) and intended (pending) names.
    let rec = |l: &[&str], p: &[&str]| Record2 { links: set(l), pending: set(p) };
    let plan = |r: &Record2, cur: &[&str], d: &[&str], o: &[(&str, Entry)]| {
        links::decide(r, &set(cur), &set(d), &observed(o))
    };
    let none = rec(&[], &[]);
    let released = |n: &str, why: Release| vec![(n.to_string(), why)];
    for (r, cur, d, o, expected, label) in [
        (none.clone(), &[][..], &["a"][..], &[][..], Ok(Plan { add: list(&["a"]), ..Plan::default() }), "links: add a new name"),
        (rec(&["a"], &[]), &["a"], &[], &[("a", Entry::Ours)][..], Ok(Plan { remove: list(&["a"]), ..Plan::default() }), "links: remove a name no longer desired"),
        (rec(&["a"], &[]), &["a"], &["a"], &[("a", Entry::Ours)], Ok(Plan { keep: list(&["a"]), ..Plan::default() }), "links: unchanged link kept"),
        (none.clone(), &[], &["a"], &[("a", Entry::Other)], Err(Refusal::Foreign("a".to_string())), "links: a foreign entry refuses an operation that newly wants the name"),
        (none.clone(), &[], &["a"], &[("a", Entry::Ours)], Ok(Plan { adopt: list(&["a"]), ..Plan::default() }), "links: SPAM's exact unrecorded link is adopted for a wanted name"),
        (none.clone(), &["a"], &["a"], &[("a", Entry::Ours)], Ok(Plan { adopt: list(&["a"]), ..Plan::default() }), "links: check adopts SPAM's exact link for a provided name"),
        (none.clone(), &["a"], &[], &[("a", Entry::Ours)], Ok(Plan::default()), "links: SPAM's text for an unwanted unrecorded name is not adopted"),
        (rec(&["a"], &[]), &["a"], &["a"], &[("a", Entry::Other)], Ok(Plan { release: released("a", Release::Replaced), occupied: list(&["a"]), ..Plan::default() }), "links: a replaced link is released, never refused"),
        (rec(&["a"], &[]), &["a"], &[], &[("a", Entry::Other)], Ok(Plan { release: released("a", Release::Replaced), ..Plan::default() }), "links: a replaced unwanted link is released, never deleted"),
        (rec(&["a"], &[]), &[], &["a"], &[("a", Entry::Other)], Err(Refusal::Foreign("a".to_string())), "links: a replaced name newly wanted again refuses that operation"),
        (rec(&["a"], &[]), &["a"], &["a"], &[], Ok(Plan { add: list(&["a"]), ..Plan::default() }), "links: a recorded but missing link is repaired"),
        (rec(&["a"], &[]), &["a"], &[], &[], Ok(Plan { forget: list(&["a"]), ..Plan::default() }), "links: a recorded, missing, unwanted name is forgotten"),
        (rec(&[], &["a"]), &["a"], &["a"], &[], Ok(Plan { add: list(&["a"]), ..Plan::default() }), "links: a pending name of a committed generation is linked"),
        (rec(&[], &["a"]), &[], &[], &[], Ok(Plan { forget: list(&["a"]), ..Plan::default() }), "links: a pending name of an uncommitted operation is dropped"),
        (rec(&[], &["a"]), &["a"], &["a"], &[("a", Entry::Ours)], Ok(Plan { keep: list(&["a"]), ..Plan::default() }), "links: a pending link created after the commit is SPAM's"),
        (rec(&[], &["a"]), &["a"], &[], &[("a", Entry::Ours)], Ok(Plan { remove: list(&["a"]), ..Plan::default() }), "links: a pending link created after the commit is removed when unwanted"),
        (rec(&[], &["a"]), &[], &[], &[("a", Entry::Ours)], Ok(Plan { forget: list(&["a"]), ..Plan::default() }), "links: a pending name of an uncommitted operation is never removed"),
        (rec(&[], &["a"]), &[], &[], &[("a", Entry::Other)], Ok(Plan { release: released("a", Release::Occupied), ..Plan::default() }), "links: a never-created pending name taken by the user is released as occupied (item 2)"),
        (rec(&[], &["a"]), &["a"], &["a"], &[("a", Entry::Other)], Ok(Plan { release: released("a", Release::Occupied), occupied: list(&["a"]), ..Plan::default() }), "links: a pending name of a committed generation taken by the user is released"),
        (rec(&[], &["a"]), &[], &["a"], &[("a", Entry::Other)], Err(Refusal::Foreign("a".to_string())), "links: a pending name newly wanted and taken refuses that operation"),
        (none.clone(), &["a"], &["a"], &[("a", Entry::Other)], Ok(Plan { occupied: list(&["a"]), ..Plan::default() }), "links: an occupied provided name is reported, nothing released"),
        (rec(&["b", "z"], &[]), &["z"], &["a", "c", "z"], &[("a", Entry::Other), ("b", Entry::Other), ("c", Entry::Other)], Err(Refusal::Foreign("a".to_string())), "links: the first refusal in name order"),
    ] {
        c.check(plan(&r, cur, d, o) == expected, label);
    }
    // Write-ahead records of a mixed plan.
    let r = rec(&["k", "r"], &[]);
    let p = plan(&r, &["k", "r", "x"], &["k", "n", "x", "y"], &[("k", Entry::Ours), ("r", Entry::Ours), ("x", Entry::Ours), ("y", Entry::Ours), ("q", Entry::Other)]).unwrap();
    c.check(
        p == Plan { add: list(&["n"]), remove: list(&["r"]), keep: list(&["k"]), adopt: list(&["x", "y"]), ..Plan::default() },
        "links: mixed plan; unrelated entries ignored",
    );
    c.check(
        p.intent(&set(&["k", "r", "x"])) == rec(&["k", "r", "x"], &["n", "y"]) && p.result() == rec(&["k", "n", "x", "y"], &[]),
        "links: intent keeps SPAM's links and makes new names pending; result holds the linked names",
    );
    c.check(!Plan::default().changes() && Plan { add: list(&["a"]), ..Plan::default() }.changes(), "links: changes()");

    // The record.
    let r = rec(&["a", "b.c"], &["x-y"]);
    let encoded = links::encode_record("/h/.local/bin", &r).unwrap();
    c.check(
        encoded == b"{\"directory\":\"/h/.local/bin\",\"format\":1,\"links\":[\"a\",\"b.c\"],\"pending\":[\"x-y\"]}\n",
        "links: deterministic record encoding",
    );
    c.check(links::parse_record(&encoded, "/h/.local/bin").ok() == Some(r), "links: record round trip");
    let head = "{\"directory\":\"/h/.local/bin\",\"format\":1,";
    let cases: Vec<(String, &str)> = vec![
        ("{".to_string(), "malformed link record"),
        ("[]".to_string(), "malformed link record"),
        ("{\"directory\":\"/h/.local/bin\",\"format\":2,\"links\":[],\"pending\":[]}".to_string(), "unsupported link record format"),
        ("{\"directory\":\"/other\",\"format\":1,\"links\":[],\"pending\":[]}".to_string(), "link record belongs to another directory"),
        (alloc::format!("{}\"links\":[]}}", head), "malformed link record"),
        (alloc::format!("{}\"links\":[\"b\",\"a\"],\"pending\":[]}}", head), "recorded links must be sorted and unique"),
        (alloc::format!("{}\"links\":[\"a\",\"a\"],\"pending\":[]}}", head), "recorded links must be sorted and unique"),
        (alloc::format!("{}\"links\":[],\"pending\":[\"b\",\"a\"]}}", head), "recorded links must be sorted and unique"),
        (alloc::format!("{}\"links\":[\"a/b\"],\"pending\":[]}}", head), "invalid recorded link name"),
        (alloc::format!("{}\"links\":[\"..\"],\"pending\":[]}}", head), "invalid recorded link name"),
        (alloc::format!("{}\"links\":[\"\"],\"pending\":[]}}", head), "invalid recorded link name"),
        (alloc::format!("{}\"links\":[1],\"pending\":[]}}", head), "invalid recorded link name"),
        (alloc::format!("{}\"links\":{{}},\"pending\":[]}}", head), "malformed link record"),
        (alloc::format!("{}\"links\":[],\"pending\":{{}}}}", head), "malformed link record"),
        (alloc::format!("{}\"links\":[],\"pending\":[],\"x\":1}}", head), "malformed link record"),
        (alloc::format!("{}\"links\":[\"a\"],\"pending\":[\"a\"]}}", head), "a recorded link cannot also be pending"),
    ];
    for (bad, why) in &cases {
        c.check(
            matches!(links::parse_record(bad.as_bytes(), "/h/.local/bin"), Err(Error::Invalid(m)) if m == *why),
            "links: malformed record gives its defined error",
        );
    }
    c.check(
        matches!(links::parse_record(&vec![b' '; links::MAX_RECORD + 1], "/h"), Err(Error::Invalid("link record too large"))),
        "links: oversized record refused",
    );
    // Item 3: the writer refuses what the reader would refuse, at both limits.
    // Names of `width` bytes: a fixed prefix and a number (cheap to build).
    let many = |n: usize, width: usize| -> BTreeSet<String> {
        let base = "x".repeat(width - 4);
        (0..n)
            .map(|k| {
                let mut name = base.clone();
                name.push_str(&(1000 + k).to_string()); // 4 digits for k < 9000
                name
            })
            .collect()
    };
    let at_limit = Record2 { links: many(links::MAX_LINKS - 1, 4), pending: set(&["p"]) };
    let bytes = links::encode_record("/h/.local/bin", &at_limit);
    c.check(
        bytes.as_ref().is_ok_and(|b| links::parse_record(b, "/h/.local/bin").ok() == Some(at_limit.clone())),
        "links: 4096 names are written and read back",
    );
    let over = Record2 { links: many(links::MAX_LINKS, 4), pending: set(&["p"]) };
    c.check(
        matches!(links::encode_record("/h/.local/bin", &over), Err(Error::Links(m)) if m == links::TOO_MANY),
        "links: 4097 names are refused before writing",
    );
    let wide = Record2 { links: many(4095, 255), pending: BTreeSet::new() };
    c.check(
        matches!(links::encode_record("/h/.local/bin", &wide), Err(Error::Links(m)) if m == links::TOO_MANY),
        "links: a record over 1 MiB is refused before writing",
    );
    let fits = Record2 { links: many(1000, 255), pending: BTreeSet::new() };
    c.check(
        links::encode_record("/h/.local/bin", &fits)
            .is_ok_and(|b| b.len() <= links::MAX_RECORD && links::parse_record(&b, "/h/.local/bin").ok() == Some(fits.clone())),
        "links: a large record within 1 MiB round-trips",
    );

    // Desired names: non-directory entries directly in bin/ of default versions.
    let record = |name: &str, version: &str, files: Vec<File>| Record {
        name: name.to_string(),
        version: version.to_string(),
        archive: "0".repeat(64),
        key: "0".repeat(64),
        reason: Reason::Explicit,
        protected: false,
        with_optional: false,
        files,
        repository: None,
    };
    let db = Database {
        strict: Default::default(),
        id: String::new(),
        packages: vec![
            record("a", "1.0.0", vec![file("bin", "directory"), file("bin/a", "file"), file("bin/sub", "directory"), file("bin/sub/deep", "file"), file("lib", "directory"), file("lib/x", "file")]),
            record("a", "2.0.0", vec![file("bin", "directory"), file("bin/a2", "file")]),
            record("b", "1.0.0", vec![file("bin", "directory"), link("bin/b", "a")]),
        ],
        selections: vec![
            Selection { name: "a".to_string(), default: "1.0.0".to_string(), pinned: false },
            Selection { name: "b".to_string(), default: "1.0.0".to_string(), pinned: false },
        ],
    };
    c.check(
        links::desired(&db).ok() == Some(set(&["a", "b"])),
        "links: desired names from the merged default tree",
    );
    c.check(links::desired(&Database::empty()).ok() == Some(BTreeSet::new()), "links: empty database");

    // PR #110 re-review: names are what a lookup of tree/bin/NAME resolves to in
    // the merged tree (a regular file), through links at every component.
    let one = |files: Vec<File>| Database {
        strict: Default::default(),
        id: String::new(),
        packages: vec![record("p", "1.0.0", files)],
        selections: vec![Selection { name: "p".to_string(), default: "1.0.0".to_string(), pinned: false }],
    };
    let d = |files: Vec<File>| links::desired(&one(files)).ok();
    let dir = |p: &str| file(p, "directory");
    let f = |p: &str| file(p, "file");
    for (files, expected, label) in [
        (vec![link("bin", "sbin"), dir("sbin"), f("sbin/mytool")], Some(set(&["mytool"])), "links: bin -> sbin"),
        (vec![link("bin", "usr/bin"), dir("usr"), dir("usr/bin"), f("usr/bin/t")], Some(set(&["t"])), "links: bin -> usr/bin"),
        (vec![link("a", "sbin"), link("bin", "a"), dir("sbin"), f("sbin/t")], Some(set(&["t"])), "links: a chain bin -> a -> sbin"),
        (vec![link("bin", "."), f("top"), dir("lib"), f("lib/x")], Some(set(&["top"])), "links: bin -> . names the root's files only"),
        (vec![dir("bin"), link("bin/sub", "../sbin"), dir("sbin"), f("sbin/t")], Some(set(&[])), "links: a link to a directory inside bin is excluded, so are its entries"),
        (vec![dir("bin"), dir("bin/real"), f("bin/real/t")], Some(set(&[])), "links: a real subdirectory and its entries are excluded"),
        (vec![dir("bin"), link("bin/x", "../lib/x"), dir("lib"), f("lib/x")], Some(set(&["x"])), "links: a bin entry linking to a file elsewhere"),
        (vec![dir("bin"), link("bin/y", "z"), link("bin/z", "../lib/x"), dir("lib"), f("lib/x")], Some(set(&["y", "z"])), "links: links to links to a file"),
        (vec![dir("bin"), link("bin/ghost", "../lib/none"), dir("lib")], Some(set(&[])), "links: a dangling link is not an executable name"),
        (vec![dir("bin"), link("bin/through", "../lib/x/y"), dir("lib"), f("lib/x")], None, "links: a link through a file is refused with the tree"),
        (vec![link("bin", "sbin")], Some(set(&[])), "links: bin -> a missing directory gives no names"),
        (vec![f("bin")], Some(set(&[])), "links: bin as a file gives no names"),
        (vec![link("bin", "lib/x"), dir("lib"), f("lib/x")], Some(set(&[])), "links: bin -> a file gives no names"),
        (vec![link("bin", "../outside")], None, "links: an escaping bin is refused with the tree"),
        (vec![link("a", "bin"), link("bin", "a")], None, "links: a loop is refused with the tree"),
    ] {
        c.check(d(files) == expected, label);
    }
    // PR #110 re-review (P3): one budget for the whole lookup of
    // ~/.local/bin/NAME. With bin -> c01 -> ... -> sbin (20 links) and
    // sbin/tool -> u01 -> ... -> real (k links) the kernel follows 20 + k links in
    // the tree plus 3 outside it (the generated link, `current`, the file's link
    // into the store): k = 17 is 40 and runs, k = 18 is 41 and fails with ELOOP.
    let budget = |leaf_links: usize| {
        let mut files = Vec::new();
        let bins: Vec<String> = core::iter::once("bin".to_string())
            .chain((1..20).map(|i| alloc::format!("c{:02}", i)))
            .chain(core::iter::once("sbin".to_string()))
            .collect();
        for w in bins.windows(2) {
            files.push(link(&w[0], &w[1]));
        }
        files.push(dir("sbin"));
        let leaf: Vec<String> = core::iter::once("tool".to_string())
            .chain((1..leaf_links).map(|i| alloc::format!("u{:02}", i)))
            .chain(core::iter::once("real".to_string()))
            .collect();
        for w in leaf.windows(2) {
            files.push(link(&alloc::format!("sbin/{}", w[0]), &w[1]));
        }
        files.push(f("sbin/real"));
        files.sort_by(|a, b| a.path.cmp(&b.path));
        d(files)
    };
    c.check(budget(17) == Some(set(&["real", "tool", "u01", "u02", "u03", "u04", "u05", "u06", "u07", "u08", "u09", "u10", "u11", "u12", "u13", "u14", "u15", "u16"])),
        "links: 37 links in the tree (40 in all) are linked");
    c.check(budget(18).is_some_and(|names| !names.contains("tool") && names.contains("u01") && names.contains("real")),
        "links: 38 links in the tree (41 in all) are not linked; shorter names are");

    // The pre-profile layout is refused with the defined error (in this
    // runner's scratch directory, or the QEMU initramfs).
    let mut cwd = [0u8; 4096];
    // SAFETY: the buffer is writable for exactly its length.
    let ok = !unsafe { ffi::getcwd(cwd.as_mut_ptr().cast(), cwd.len()) }.is_null();
    c.check(ok, "layout: working directory");
    if !ok {
        return;
    }
    let base = core::ffi::CStr::from_bytes_until_nul(&cwd).unwrap().to_str().unwrap().to_string();
    let base = if base == "/" { String::new() } else { base };
    for (n, old) in ["current", "generations", "current.next"].iter().enumerate() {
        let dir = alloc::format!("{}/layout-{}", base, n);
        let cdir = CString::new(dir.clone()).unwrap();
        // SAFETY: fixed test path; private mode.
        let made = unsafe { ffi::mkdirat(ffi::AT_FDCWD, cdir.as_ptr(), 0o700) } == 0;
        let leaf = CString::new(alloc::format!("{}/{}", dir, old)).unwrap();
        let target = CString::new("generations/g-00000000000000000000000000000000").unwrap();
        // SAFETY: terminated strings; creates one symlink in the new directory.
        let linked = unsafe { ffi::symlinkat(target.as_ptr(), ffi::AT_FDCWD, leaf.as_ptr()) } == 0;
        c.check(made && linked, "layout: fixture");
        let expected = alloc::format!("{}/{}", dir, old);
        for create in [false, true] {
            c.check(
                matches!(store::open_root(&dir, Policy::Private, create, false), Err(Error::OldLayout(p)) if p == expected),
                "layout: the pre-profile layout is refused",
            );
        }
    }
    let fresh = alloc::format!("{}/layout-fresh", base);
    c.check(
        matches!(store::open_root(&fresh, Policy::Private, false, false), Ok(None)),
        "layout: a missing state is empty",
    );
}
