//! Generation database and checked filesystem unit tests, confined by the runner.
use super::{package_fixture, Checks};
use alloc::string::ToString;
use spam::{
    database::{self, Database, Reason, Record},
    fs, package,
};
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
        id: "g-00000000000000000000000000000000".to_string(),
        packages: alloc::vec![record.clone()],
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
    let mut legacy = spam::json::parse(&encoded).unwrap();
    if let spam::json::Json::Object(ref mut root) = legacy {
        root.insert("format".to_string(), spam::json::Json::from_u64(1));
        if let Some(spam::json::Json::Array(records)) = root.get_mut("packages") {
            for record in records {
                if let spam::json::Json::Object(fields) = record {
                    fields.remove("with_optional");
                }
            }
        }
    }
    c.check(
        Database::parse(spam::json::to_string(&legacy).as_bytes()).ok() == Some(db.clone()),
        "database: legacy v1 remains readable with optional disabled",
    );
    db.packages[0].with_optional = true;
    c.check(
        Database::parse(&db.encode().unwrap()).ok() == Some(db.clone()),
        "database: optional selection persists in v2",
    );
    db.packages[0].reason = Reason::Dependency;
    db.packages[0].protected = true;
    c.check(
        Database::parse(&db.encode().unwrap()).ok() == Some(db.clone()),
        "database: protection preserves underlying reason",
    );
    db.packages.push(record.clone());
    c.check(
        Database::parse(&db.encode().unwrap()).is_err(),
        "database: duplicate package names rejected",
    );
    db.packages.pop();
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
        b"{\"format\":2,\"id\":\"bad\",\"packages\":[]}",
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
        dir.children().ok() == Some(expected),
        "fs: bounded directory records across buffer boundaries",
    );
    let bad = fs::cstr("bad\0path");
    c.check(bad.is_err(), "fs: NUL path rejected");
}
