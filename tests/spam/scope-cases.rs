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
    links::{self, Entry, Plan, Refusal},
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

    // Link planning.
    let plan = |r: &[&str], d: &[&str], o: &[(&str, Entry)]| links::decide(&set(r), &set(d), &observed(o));
    c.check(
        plan(&[], &["a"], &[]) == Ok(Plan { add: list(&["a"]), ..Plan::default() }),
        "links: add a new name",
    );
    c.check(
        plan(&["a"], &[], &[("a", Entry::Ours)]) == Ok(Plan { remove: list(&["a"]), ..Plan::default() }),
        "links: remove a name no longer desired",
    );
    c.check(
        plan(&["a"], &["a"], &[("a", Entry::Ours)]) == Ok(Plan { keep: list(&["a"]), ..Plan::default() }),
        "links: unchanged link kept",
    );
    c.check(
        plan(&[], &["a"], &[("a", Entry::Other)]) == Err(Refusal::Foreign("a".to_string())),
        "links: foreign entry refuses",
    );
    c.check(
        plan(&[], &["a"], &[("a", Entry::Ours)]) == Err(Refusal::Foreign("a".to_string())),
        "links: an identical but unrecorded link is not SPAM's",
    );
    c.check(
        plan(&["a"], &["a"], &[("a", Entry::Other)]) == Err(Refusal::Tampered("a".to_string())),
        "links: tampered SPAM link refuses (desired)",
    );
    c.check(
        plan(&["a"], &[], &[("a", Entry::Other)]) == Err(Refusal::Tampered("a".to_string())),
        "links: tampered SPAM link refuses (removal), never deleted",
    );
    c.check(
        plan(&["a"], &["a"], &[]) == Ok(Plan { add: list(&["a"]), ..Plan::default() }),
        "links: a recorded but missing link is repaired",
    );
    c.check(
        plan(&["a"], &[], &[]) == Ok(Plan { forget: list(&["a"]), ..Plan::default() }),
        "links: a recorded, missing, unwanted name is forgotten",
    );
    c.check(
        plan(&["b", "z"], &["a", "z"], &[("a", Entry::Other), ("b", Entry::Other)])
            == Err(Refusal::Foreign("a".to_string())),
        "links: the first refusal in name order",
    );
    c.check(
        plan(&["x", "y"], &["y", "z"], &[("x", Entry::Ours), ("y", Entry::Ours), ("q", Entry::Other)])
            == Ok(Plan { add: list(&["z"]), remove: list(&["x"]), keep: list(&["y"]), forget: vec![] }),
        "links: unrelated entries are ignored; mixed plan",
    );
    c.check(!Plan::default().changes() && Plan { add: list(&["a"]), ..Plan::default() }.changes(), "links: changes()");

    // The record.
    let names = set(&["a", "b.c", "x-y"]);
    let encoded = links::encode_record("/h/.local/bin", &names);
    c.check(
        encoded == b"{\"directory\":\"/h/.local/bin\",\"format\":1,\"links\":[\"a\",\"b.c\",\"x-y\"]}\n",
        "links: deterministic record encoding",
    );
    c.check(
        links::parse_record(&encoded, "/h/.local/bin").ok() == Some(names),
        "links: record round trip",
    );
    for (bad, why) in [
        (&b"{"[..], "malformed link record"),
        (b"[]", "malformed link record"),
        (b"{\"directory\":\"/h/.local/bin\",\"format\":2,\"links\":[]}", "unsupported link record format"),
        (b"{\"directory\":\"/other\",\"format\":1,\"links\":[]}", "link record belongs to another directory"),
        (b"{\"directory\":\"/h/.local/bin\",\"format\":1,\"links\":[\"b\",\"a\"]}", "recorded links must be sorted and unique"),
        (b"{\"directory\":\"/h/.local/bin\",\"format\":1,\"links\":[\"a\",\"a\"]}", "recorded links must be sorted and unique"),
        (b"{\"directory\":\"/h/.local/bin\",\"format\":1,\"links\":[\"a/b\"]}", "invalid recorded link name"),
        (b"{\"directory\":\"/h/.local/bin\",\"format\":1,\"links\":[\"..\"]}", "invalid recorded link name"),
        (b"{\"directory\":\"/h/.local/bin\",\"format\":1,\"links\":[\"\"]}", "invalid recorded link name"),
        (b"{\"directory\":\"/h/.local/bin\",\"format\":1,\"links\":[1]}", "invalid recorded link name"),
        (b"{\"directory\":\"/h/.local/bin\",\"format\":1,\"links\":{}}", "malformed link record"),
        (b"{\"directory\":\"/h/.local/bin\",\"format\":1,\"links\":[],\"x\":1}", "malformed link record"),
    ] {
        c.check(
            matches!(links::parse_record(bad, "/h/.local/bin"), Err(Error::Invalid(m)) if m == why),
            "links: malformed record gives its defined error",
        );
    }
    c.check(
        matches!(links::parse_record(&vec![b' '; links::MAX_RECORD + 1], "/h"), Err(Error::Invalid("link record too large"))),
        "links: oversized record refused",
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
    };
    let db = Database {
        id: String::new(),
        packages: vec![
            record("a", "1.0.0", vec![file("bin", "directory"), file("bin/a", "file"), file("bin/sub", "directory"), file("bin/sub/deep", "file"), file("lib", "directory"), file("lib/x", "file")]),
            record("a", "2.0.0", vec![file("bin", "directory"), file("bin/a2", "file")]),
            record("b", "1.0.0", vec![file("bin", "directory"), file("bin/b", "symlink")]),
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
