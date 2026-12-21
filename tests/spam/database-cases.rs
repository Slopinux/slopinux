//! Generation database and checked filesystem unit tests, confined by the runner.
use super::{package_fixture, Checks};
use alloc::{format, string::{String, ToString}};
use spam::{
    database::{self, Database, Reason, Record, Selection},
    fs,
    json::{self, Json},
    package,
};
/// Parse the encoded database after changing its JSON with `edit`.
fn edited(db: &Database, edit: impl FnOnce(&mut alloc::collections::BTreeMap<alloc::string::String, Json>)) -> Result<Database, fs::Error> {
    let mut value = json::parse(&db.encode().unwrap()).unwrap();
    if let Json::Object(ref mut root) = value {
        edit(root);
    }
    Database::parse(json::to_string(&value).as_bytes())
}
fn message(result: Result<Database, fs::Error>) -> &'static str {
    match result {
        Err(fs::Error::Invalid(m)) => m,
        _ => "",
    }
}
pub(super) fn run(c: &mut Checks) {
    let raw = package::build(
        package_fixture::METADATA,
        &package_fixture::entries(),
        &package_fixture::SEED,
    )
    .unwrap();
    let key = package::public_key(&package_fixture::SEED);
    let p = package::verify(&raw, &key).unwrap();
    let record = Record::from_package(
        &p,
        &database::hex(&package::sha256(&raw)),
        &database::hex(&key),
    )
    .unwrap();
    let mut db = Database {
        strict: Default::default(),
        id: "g-00000000000000000000000000000000".to_string(),
        packages: alloc::vec![record.clone()],
        selections: alloc::vec![Selection {
            name: "fixture".to_string(),
            default: "1.2.3".to_string(),
            pinned: false,
        }],
    };
    let encoded = db.encode().unwrap();
    c.check(
        Database::parse(&encoded).ok() == Some(db.clone()),
        "database: complete manifest round trip",
    );
    c.check(
        db.encode().unwrap() == encoded,
        "database: deterministic encoding",
    );
    // D-090: formats 1 and 2 were development formats; they and any unknown
    // format give one defined error, checked before the object shape. D-114:
    // format 4 (records with their source repository) is written, 3 still read.
    const OLD: &str =
        "unsupported database format: only formats 3, 4 and 5 are read; older development formats are not converted";
    c.check(
        json::parse(&encoded).ok().and_then(|v| v.get("format").and_then(Json::as_u64)) == Some(4),
        "database: format 4 is written",
    );
    let mut sourced = db.clone();
    sourced.packages[0].repository = Some("main".to_string());
    c.check(
        Database::parse(&sourced.encode().unwrap()).ok() == Some(sourced.clone()),
        "database: a record's source repository round trips (format 4)",
    );
    // A format 3 database (records without `repository`) is read; its records
    // have no source repository, and it is written back as format 4.
    let mut v3 = json::parse(&encoded).unwrap();
    if let Json::Object(ref mut root) = v3 {
        root.insert("format".to_string(), Json::from_u64(3));
        if let Some(Json::Array(list)) = root.get_mut("packages") {
            for p in list.iter_mut() {
                if let Json::Object(fields) = p {
                    fields.remove("repository");
                }
            }
        }
    }
    let v3 = json::to_string(&v3).into_bytes();
    c.check(
        Database::parse(&v3).ok() == Some(db.clone()),
        "database: format 3 is read, records without a source repository",
    );
    for (what, field) in [
        ("a format 4 record without repository", None),
        ("an invalid repository name", Some(Json::String("../x".to_string()))),
        ("a non-string repository", Some(Json::from_u64(1))),
        ("an empty repository name", Some(Json::String(String::new()))),
    ] {
        let mut value = json::parse(&encoded).unwrap();
        if let Json::Object(ref mut root) = value {
            if let Some(Json::Array(list)) = root.get_mut("packages") {
                if let Some(Json::Object(fields)) = list.first_mut() {
                    match field.clone() {
                        Some(f) => {
                            fields.insert("repository".to_string(), f);
                        }
                        None => {
                            fields.remove("repository");
                        }
                    }
                }
            }
        }
        c.check(
            Database::parse(json::to_string(&value).as_bytes()).is_err(),
            &format!("database: {} is refused", what),
        );
    }
    c.check(
        edited(&sourced, |root| {
            root.insert("format".to_string(), Json::from_u64(3));
        })
        .is_err(),
        "database: a format 3 record with a repository field is refused",
    );
    let mut strict = db.clone();
    strict.strict.insert("alpha@<3.0.0".to_string());
    c.check(
        Database::parse(&strict.encode().unwrap()).ok() == Some(strict.clone()),
        "database: generation-local strict requirements round trip",
    );
    for bad in ["[]", "[1]", "[\"alpha\"]", "[\"a@*\",\"a@*\"]", "[\"b@*\",\"a@*\"]"] {
        let mut v = strict.json();
        if let Json::Object(fields) = &mut v {
            fields.insert("strict".to_string(), json::parse(bad.as_bytes()).unwrap());
        }
        c.check(
            Database::parse(json::to_string(&v).as_bytes()).is_err(),
            "database: malformed or noncanonical strict requirements refused",
        );
    }
    for format in [0u64, 1, 2, 6, u64::MAX] {
        c.check(
            message(edited(&db, |root| {
                root.insert("format".to_string(), Json::from_u64(format));
            })) == OLD,
            "database: old or unknown format refused with the defined error",
        );
    }
    let mut legacy = json::parse(&encoded).unwrap();
    if let Json::Object(ref mut root) = legacy {
        root.insert("format".to_string(), Json::from_u64(2));
        root.remove("selections");
    }
    c.check(
        message(Database::parse(json::to_string(&legacy).as_bytes())) == OLD,
        "database: a complete version 2 database is refused, not reinterpreted",
    );
    c.check(
        message(edited(&db, |root| {
            root.insert("format".to_string(), Json::String("3".to_string()));
        })) == OLD,
        "database: a non-integer format is refused with the defined error",
    );
    db.packages[0].with_optional = true;
    c.check(
        Database::parse(&db.encode().unwrap()).ok() == Some(db.clone()),
        "database: optional selection persists in v3",
    );
    db.selections[0].pinned = true;
    c.check(
        Database::parse(&db.encode().unwrap()).ok() == Some(db.clone()),
        "database: pin round trip",
    );
    db.selections[0].pinned = false;
    db.packages[0].reason = Reason::Dependency;
    db.packages[0].protected = true;
    c.check(
        Database::parse(&db.encode().unwrap()).ok() == Some(db.clone()),
        "database: protection preserves underlying reason",
    );
    db.packages.push(record.clone());
    c.check(
        message(Database::parse(&db.encode().unwrap())) == "database versions not unique and sorted",
        "database: duplicate name@version rejected",
    );
    db.packages.pop();
    // Several versions of one name: unique, sorted by Version (1.10 after 1.9),
    // only the default merged into the tree, so identical paths do not conflict.
    let mut multi = db.clone();
    for v in ["1.9.0", "1.10.0", "2.0.0-rc.1"] {
        let mut r = record.clone();
        r.version = v.to_string();
        multi.packages.push(r);
    }
    multi.sort();
    c.check(
        multi.packages.iter().map(|p| p.version.as_str()).collect::<alloc::vec::Vec<_>>()
            == ["1.2.3", "1.9.0", "1.10.0", "2.0.0-rc.1"],
        "database: canonical order is Version order, not text order",
    );
    c.check(
        Database::parse(&multi.encode().unwrap()).ok() == Some(multi.clone()),
        "database: several versions with identical paths round trip",
    );
    c.check(
        multi.owners().map(|o| o.len()).ok() == Some(4),
        "database: the active tree holds only the default version's paths",
    );
    let mut swapped = multi.clone();
    swapped.packages.swap(1, 2);
    c.check(
        message(Database::parse(&swapped.encode().unwrap())) == "database versions not unique and sorted",
        "database: unsorted versions rejected",
    );
    multi.selections[0].default = "1.10.0".to_string();
    c.check(
        Database::parse(&multi.encode().unwrap()).ok() == Some(multi.clone()),
        "database: any installed version can be the default",
    );
    multi.selections[0].default = "3.0.0".to_string();
    c.check(
        message(Database::parse(&multi.encode().unwrap())) == "database default is not an installed version",
        "database: default must be installed",
    );
    multi.selections.clear();
    c.check(
        message(Database::parse(&multi.encode().unwrap())) == "installed name without a selection",
        "database: every installed name needs a selection",
    );
    multi.selections = alloc::vec![
        Selection { name: "fixture".to_string(), default: "1.2.3".to_string(), pinned: false },
        Selection { name: "fixture".to_string(), default: "1.2.3".to_string(), pinned: false },
    ];
    c.check(
        message(Database::parse(&multi.encode().unwrap())) == "database selections not unique and sorted",
        "database: duplicate selections rejected",
    );
    for (key, field) in [
        ("name", Json::Null),
        ("default", Json::from_u64(1)),
        ("pinned", Json::String("yes".to_string())),
        ("extra", Json::Bool(true)),
    ] {
        c.check(
            edited(&db, |root| {
                if let Some(Json::Array(list)) = root.get_mut("selections") {
                    if let Json::Object(s) = &mut list[0] {
                        s.insert(key.to_string(), field);
                    }
                }
            })
            .is_err(),
            "database: malformed selection refused",
        );
    }
    c.check(
        message(edited(&db, |root| {
            root.remove("selections");
        })) == "database object shape",
        "database: v3 without selections refused",
    );
    let mut long = record.clone();
    long.name = "n".repeat(128);
    long.version = alloc::format!("1.0.0-{}", "a".repeat(121)); // 128 + 1 + 127 = 256 bytes
    let mut too_long = db.clone();
    too_long.packages = alloc::vec![long];
    too_long.selections[0].name = "n".repeat(128);
    too_long.selections[0].default = too_long.packages[0].version.clone();
    c.check(
        message(Database::parse(&too_long.encode().unwrap()))
            == "name@version exceeds the 255-byte alias entry limit",
        "database: name@version beyond NAME_MAX refused",
    );
    too_long.packages[0].version.pop();
    too_long.selections[0].default.pop();
    c.check(
        Database::parse(&too_long.encode().unwrap()).is_ok(),
        "database: name@version of exactly 255 bytes accepted",
    );
    db.packages[0].files[1].path = "../escape".to_string();
    c.check(
        Database::parse(&db.encode().unwrap()).is_err(),
        "database: unsafe paths rejected",
    );
    db.packages[0] = record;
    db.packages[0].files[1].mode = 0o4755;
    c.check(
        Database::parse(&db.encode().unwrap()).is_err(),
        "database: set-ID bits rejected",
    );
    for input in [
        &b""[..],
        b"{}",
        b"null",
        b"[]",
        b"{\"format\":3,\"id\":\"bad\",\"packages\":[],\"selections\":[]}",
        b"{\"format\":3,\"id\":\"g-00000000000000000000000000000000\",\"packages\":[]}",
    ] {
        c.check(
            Database::parse(input).is_err(),
            "database: malformed state refused",
        );
    }
    let oversized = alloc::vec![b' ';database::MAX_DATABASE+1];
    c.check(
        Database::parse(&oversized).is_err(),
        "database: input limit before parsing",
    );
    for s in [
        "g-",
        "../g-00000000000000000000000000000000",
        "g-0000000000000000000000000000000G",
    ] {
        c.check(
            !database::generation(s),
            "database: generation is one canonical name",
        );
    }
    let first = fs::random_name("g-").unwrap();
    let second = fs::random_name("g-").unwrap();
    c.check(
        database::generation(&first) && database::generation(&second),
        "fs: random generation names are exactly 16 bytes encoded as hex",
    );
    c.check(first != second, "fs: random generation names differ");
    let dot = fs::cstr(".").unwrap();
    // SAFETY: dot is terminated; directory fd is read-only and owned by this scope.
    let fd = unsafe {
        sloplibc::ffi::openat(
            sloplibc::ffi::AT_FDCWD,
            dot.as_ptr(),
            sloplibc::ffi::O_DIRECTORY,
        )
    };
    c.check(fd >= 0, "fs: open scratch directory");
    if fd < 0 {
        return;
    }
    let parent = fs::Fd(fd);
    let dir = parent.mkdir("checked-io").unwrap();
    c.check(
        dir.write_new("file", b"bounded").is_ok(),
        "fs: exclusive durable write",
    );
    c.check(
        dir.write_new("file", b"overwrite").is_err(),
        "fs: never overwrite existing file",
    );
    c.check(
        dir.read("file", 7, true).ok().as_deref() == Some(&b"bounded"[..]),
        "fs: bounded trusted read",
    );
    c.check(dir.read("file", 6, true).is_err(), "fs: size limit");
    c.check(dir.link("link", "file").is_ok(), "fs: create link");
    c.check(
        dir.read("link", 100, false).is_err(),
        "fs: final file symlink refused",
    );
    c.check(
        dir.readlink("link").ok().as_deref() == Some("file"),
        "fs: read link without following",
    );
    let mut expected = alloc::vec!["file".to_string(), "link".to_string()];
    // Enough variable-size entries to cross getdents buffer boundaries.
    for i in 0..180 {
        let name = alloc::format!("{:03}-{}", i, "x".repeat(i % 200));
        dir.write_new(&name, b"").unwrap();
        expected.push(name);
    }
    expected.sort();
    c.check(
        dir.children(".").ok() == Some(expected),
        "fs: bounded directory records across buffer boundaries",
    );
    let bad = fs::cstr("bad\0path");
    c.check(bad.is_err(), "fs: NUL path rejected");
}
