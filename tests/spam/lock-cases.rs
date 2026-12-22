//! Stage 8 #12 part 3 (D-135): the lockfile format and the lock rule
//! (lockfile.rs) and the export file format (export.rs). Pure; the CLI cases
//! are in scripts/tests/spam-lock-test.py.
use super::Checks;
use alloc::{
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    database::{Database, Reason, Record},
    export::{self, Line},
    lockfile::{self, Entry, Lock},
    upgrade::Status,
};

fn record(name: &str, version: &str, archive: char, reason: Reason) -> Record {
    Record {
        name: name.to_string(),
        version: version.to_string(),
        archive: archive.to_string().repeat(64),
        key: "0".repeat(64),
        reason,
        protected: false,
        with_optional: false,
        files: Vec::new(),
        repository: None,
    }
}

fn db(packages: Vec<Record>) -> Database {
    Database {
        strict: Default::default(),
        id: String::new(),
        packages,
        selections: Vec::new(),
    }
}

fn lock_text(entries: &[(&str, &str, char)]) -> String {
    let mut s = String::from("{\"format\":1,\"packages\":[");
    for (i, (n, v, a)) in entries.iter().enumerate() {
        if i > 0 {
            s.push(',');
        }
        s.push_str(&alloc::format!(
            "{{\"archive\":\"{}\",\"name\":\"{}\",\"version\":\"{}\"}}",
            a.to_string().repeat(64),
            n,
            v
        ));
    }
    s.push_str("]}\n");
    s
}

fn lock_cases(c: &mut Checks) {
    // Lock::of: every record, explicit and dependency, sorted by name then version.
    let installed = db(vec![
        record("zed", "1.0.0", 'a', Reason::Explicit),
        record("app", "10.0.0", 'b', Reason::Dependency),
        record("app", "9.0.0", 'c', Reason::Explicit),
    ]);
    let lock = Lock::of(&installed);
    let names: Vec<(&str, &str)> = lock.entries.iter().map(|e| (e.name.as_str(), e.version.as_str())).collect();
    c.check(
        names == [("app", "9.0.0"), ("app", "10.0.0"), ("zed", "1.0.0")],
        "lock: every record, sorted by name and version order (not text order)",
    );
    let bytes = lock.encode();
    c.check(
        bytes == lock_text(&[("app", "9.0.0", 'c'), ("app", "10.0.0", 'b'), ("zed", "1.0.0", 'a')]).as_bytes(),
        "lock: the canonical bytes",
    );
    c.check(Lock::parse(&bytes).as_ref() == Ok(&lock), "lock: the canonical bytes read back");
    c.check(Lock::of(&db(Vec::new())).encode() == b"{\"format\":1,\"packages\":[]}\n", "lock: an empty lock");
    c.check(
        Lock::parse(&Lock::of(&installed).encode()) == Lock::parse(&bytes),
        "lock: the same profile gives the same bytes",
    );

    // Strict parsing.
    let refused = |text: &str| Lock::parse(text.as_bytes()).is_err();
    let ok = lock_text(&[("app", "1.0.0", 'a')]);
    c.check(!refused(&ok), "lock: a valid one-entry lock");
    c.check(refused(&ok.replace("\"format\":1", "\"format\":2")), "lock: another format refused");
    c.check(refused(&ok.replace(",\"packages\"", ",\"extra\":0,\"packages\"")), "lock: an unknown field refused");
    c.check(refused(&ok.replace("\"name\":\"app\"", "\"name\":\"app\",\"x\":\"y\"")), "lock: an unknown entry field refused");
    c.check(refused(&ok.replace("\"name\":\"app\",", "")), "lock: a missing entry field refused");
    c.check(refused(&ok.replace("\"app\"", "\"../app\"")), "lock: a name that is not a package name refused");
    c.check(refused(&ok.replace("\"app\"", "\"\"")), "lock: an empty name refused");
    c.check(refused(&ok.replace("\"1.0.0\"", "\"1.0.0-\"")), "lock: an invalid version refused");
    c.check(refused(&ok.replace("\"1.0.0\"", "\"\"")), "lock: an empty version refused");
    c.check(refused(&ok.replace(&"a".repeat(64), &"A".repeat(64))), "lock: an uppercase digest refused");
    c.check(refused(&ok.replace(&"a".repeat(64), &"a".repeat(63))), "lock: a short digest refused");
    c.check(refused(&ok.replace(&"a".repeat(64), &"g".repeat(64))), "lock: a non-hex digest refused");
    c.check(refused(ok.trim_end()), "lock: a missing final line feed refused");
    c.check(refused(&ok.replace(":", ": ")), "lock: a non-canonical spacing refused");
    c.check(refused(&lock_text(&[("app", "1.0.0", 'a'), ("app", "1.0.0", 'b')])), "lock: a duplicate name@version refused");
    c.check(refused(&lock_text(&[("b", "1.0.0", 'a'), ("a", "1.0.0", 'a')])), "lock: unsorted names refused");
    c.check(refused(&lock_text(&[("a", "10.0.0", 'a'), ("a", "9.0.0", 'a')])), "lock: unsorted versions refused");
    c.check(refused("{\"format\":1,\"packages\":{}}\n"), "lock: packages not an array refused");
    c.check(refused("[]\n"), "lock: not an object refused");
    c.check(refused(""), "lock: an empty file refused");
    c.check(
        refused("{\"format\":1,\"packages\":[],\"packages\":[]}\n"),
        "lock: a duplicate key refused",
    );
    let many: Vec<(String, char)> = (0..257).map(|i| (alloc::format!("p{:03}", i), 'a')).collect();
    let many: Vec<(&str, &str, char)> = many.iter().map(|(n, a)| (n.as_str(), "1.0.0", *a)).collect();
    c.check(refused(&lock_text(&many)), "lock: more than 256 entries refused");
    c.check(!refused(&lock_text(&many[..256])), "lock: 256 entries accepted");
    let mut huge = ok.clone().into_bytes();
    huge.resize(lockfile::MAX_LOCK + 1, b' ');
    c.check(Lock::parse(&huge).is_err(), "lock: larger than its bound refused");

    // allows: name, version and archive together.
    let lock = Lock {
        entries: vec![Entry {
            name: "app".to_string(),
            version: "1.0.0".to_string(),
            archive: "a".repeat(64),
        }],
    };
    c.check(lock.allows("app", "1.0.0", &"a".repeat(64)), "lock: the locked record is allowed");
    c.check(!lock.allows("app", "1.0.0", &"b".repeat(64)), "lock: another archive of the locked version is not");
    c.check(!lock.allows("app", "1.0.1", &"a".repeat(64)), "lock: another version is not");
    c.check(!lock.allows("other", "1.0.0", &"a".repeat(64)), "lock: another name is not");

    // check: only added records count; removals and unchanged records pass.
    let old = db(vec![record("app", "1.0.0", 'a', Reason::Explicit), record("lib", "1.0.0", 'c', Reason::Dependency)]);
    let path = "/s/profiles/default/lock.json";
    let code = |r: Result<(), spam::fs::Error>| match r {
        Err(spam::fs::Error::Repo(code, _)) => code,
        Err(_) => "other",
        Ok(()) => "ok",
    };
    c.check(code(lockfile::check(Some(&lock), &old, &old, path)) == "ok", "lock: no change passes");
    c.check(
        code(lockfile::check(Some(&lock), &old, &db(Vec::new()), path)) == "ok",
        "lock: removing records passes, also of unlocked records",
    );
    let newer = db(vec![record("app", "1.0.1", 'a', Reason::Explicit)]);
    c.check(code(lockfile::check(Some(&lock), &old, &newer, path)) == "locked", "lock: an unlocked version refused");
    c.check(code(lockfile::check(None, &old, &newer, path)) == "ok", "lock: no lock, no rule");
    let other_archive = db(vec![record("app", "1.0.0", 'b', Reason::Explicit)]);
    c.check(
        code(lockfile::check(Some(&lock), &old, &other_archive, path)) == "locked",
        "lock: a replacement archive of a locked version refused",
    );
    let reinstall = db(vec![record("app", "1.0.0", 'a', Reason::Explicit)]);
    c.check(
        code(lockfile::check(Some(&lock), &db(Vec::new()), &reinstall, path)) == "ok",
        "lock: installing the locked record again passes",
    );
    let added = lockfile::added(&old, &newer);
    c.check(added.len() == 1 && added[0].version == "1.0.1", "lock: added lists only new records");
    let message = match lockfile::check(Some(&lock), &old, &newer, path) {
        Err(spam::fs::Error::Repo(_, m)) => m,
        _ => String::new(),
    };
    c.check(
        message.contains("app@1.0.1 is not in the lockfile (locked: 1.0.0)") && message.contains(path),
        "lock: the refusal names the record, the locked versions and the lockfile",
    );
    c.check(Status::Locked.text() == "locked", "lock: the upgrade status code");
}

fn export_cases(c: &mut Checks) {
    let installed = db(vec![
        record("zed", "1.0.0", 'a', Reason::Explicit),
        record("lib", "1.0.0", 'b', Reason::Dependency),
        record("app", "10.0.0", 'c', Reason::Explicit),
        record("app", "9.0.0", 'd', Reason::Explicit),
    ]);
    let lines = export::lines(&installed);
    let shown: Vec<String> = lines.iter().map(|l| alloc::format!("{}@{}", l.name, l.version)).collect();
    c.check(shown == ["app@9.0.0", "app@10.0.0", "zed@1.0.0"], "export: explicit records only, in version order");
    let bytes = export::encode(&lines);
    c.check(bytes == b"# spam export 1\napp@9.0.0\napp@10.0.0\nzed@1.0.0\n", "export: the canonical bytes");
    c.check(export::parse(&bytes).as_ref() == Ok(&lines), "export: the canonical bytes read back");
    c.check(export::encode(&[]) == b"# spam export 1\n", "export: an empty export is the header");
    c.check(export::parse(b"# spam export 1\n") == Ok(Vec::new()), "export: an empty export reads back");
    let refused = |text: &str| export::parse(text.as_bytes()).is_err();
    c.check(refused(""), "export: an empty file refused");
    c.check(refused("# spam export 2\napp@1.0.0\n"), "export: another format refused");
    c.check(refused("app@1.0.0\n"), "export: a missing header refused");
    c.check(refused("# spam export 1\napp@1.0.0"), "export: a missing final line feed refused");
    c.check(refused("# spam export 1\napp@1.0.0\n\n"), "export: a blank line refused");
    c.check(refused("# spam export 1\napp\n"), "export: a line without a version refused");
    c.check(refused("# spam export 1\napp@1.0.0-\n"), "export: an invalid version refused");
    c.check(refused("# spam export 1\napp@\n"), "export: an empty version refused");
    c.check(refused("# spam export 1\napp@1.0.0 \n"), "export: a trailing space refused");
    c.check(refused("# spam export 1\r\napp@1.0.0\r\n"), "export: CR refused");
    c.check(refused("# spam export 1\n../x@1.0.0\n"), "export: a name that is not a package name refused");
    c.check(refused("# spam export 1\n# note\napp@1.0.0\n"), "export: a comment refused");
    c.check(refused("# spam export 1\napp@1.0.0\napp@1.0.0\n"), "export: a duplicate refused");
    c.check(refused("# spam export 1\nb@1.0.0\na@1.0.0\n"), "export: unsorted names refused");
    c.check(refused("# spam export 1\na@10.0.0\na@9.0.0\n"), "export: unsorted versions refused");
    c.check(refused("# spam export 1\na@1.0.0@2\n"), "export: two @ refused");
    let mut many = String::from(export::HEADER);
    for i in 0..257 {
        many.push_str(&alloc::format!("p{:03}@1.0.0\n", i));
    }
    c.check(refused(&many), "export: more than 256 lines refused");
    let mut huge = String::from(export::HEADER);
    while huge.len() <= export::MAX_EXPORT {
        huge.push_str("a@1.0.0\n");
    }
    c.check(refused(&huge), "export: larger than its bound refused");
    c.check(
        export::parse(&export::encode(&[Line { name: "a".to_string(), version: "1.0.0-rc.1".to_string() }])).is_ok(),
        "export: a pre-release version reads back",
    );
    // Review of D-135, P3-1: the largest file export writes (256 lines, each
    // NAME@VERSION of 255 bytes) reads back; one byte more is refused.
    let largest: Vec<Line> = (0..256)
        .map(|i| Line {
            name: alloc::format!("p{:03}{}", i, "x".repeat(124)),
            version: alloc::format!("1.0.0+{}", "b".repeat(120)),
        })
        .collect();
    let bytes = export::encode(&largest);
    c.check(bytes.len() == 16 + 256 * 256, "export: the largest export is 65,552 bytes");
    c.check(export::parse(&bytes).as_ref() == Ok(&largest), "export: the largest export reads back");
    let mut over = bytes.clone();
    over.push(b'\n');
    c.check(export::parse(&over).is_err(), "export: one byte more than the largest export refused");
    // The largest lockfile (256 entries of the longest name@version) reads back.
    let mut records = Vec::new();
    for (i, l) in largest.iter().enumerate() {
        let mut r = record(&l.name, &l.version, 'a', Reason::Explicit);
        r.archive = alloc::format!("{:064x}", i);
        records.push(r);
    }
    let lock = Lock::of(&db(records));
    let bytes = lock.encode();
    c.check(bytes.len() == 91_162, "lock: the largest lockfile is 91,162 bytes");
    c.check(Lock::parse(&bytes).as_ref() == Ok(&lock), "lock: the largest lockfile reads back");
}

pub(super) fn run(c: &mut Checks) {
    lock_cases(c);
    export_cases(c);
}
