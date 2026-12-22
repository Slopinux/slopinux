//! Stage 8 #12 part 2 (D-134): the version an upgrade takes (`upgrade::newer`)
//! and the comparison of installed names with repositories that cannot answer
//! (`upgrade::compare`). Pure; the CLI cases are in
//! scripts/tests/spam-upgrade-test.py.
use super::Checks;
use alloc::{
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    database::{Database, Reason, Record, Selection},
    fs::Error,
    package::MAX_PACKAGE,
    repo_config::Entry,
    repos::{Damage, Loaded},
    upgrade::{self, Status},
    version::Version,
};

fn parsed(list: &[&str]) -> Vec<Version> {
    list.iter().map(|v| Version::parse(v).unwrap()).collect()
}

/// The version `newer` picks, as text.
fn newer(installed: &[&str], offered: &[&str]) -> Option<String> {
    let offered_versions = parsed(offered);
    upgrade::newer(&parsed(installed), &offered_versions).map(|i| offered[i].to_string())
}

fn record(name: &str, version: &str, repository: Option<&str>) -> Record {
    Record {
        name: name.to_string(),
        version: version.to_string(),
        archive: "0".repeat(64),
        key: "0".repeat(64),
        reason: Reason::Explicit,
        protected: false,
        with_optional: false,
        files: Vec::new(),
        repository: repository.map(ToString::to_string),
    }
}

fn entry(name: &str) -> Entry {
    Entry {
        name: name.to_string(),
        url: "/srv/repo".to_string(),
        mirrors: Vec::new(),
        ca: None,
        root_sha256: [1; 32],
        state: "s-00000000000000000000000000000000".to_string(),
        state_sha256: [2; 32],
        checked: 100,
        result: "ok".to_string(),
    }
}

pub(super) fn run(c: &mut Checks) {
    // The bare-NAME install rule, and only when newer than every installed version.
    c.check(newer(&["1.0.0"], &["1.0.0", "1.1.0"]).as_deref() == Some("1.1.0"), "upgrade: newer release taken");
    c.check(newer(&["1.0.0"], &["1.0.0"]).is_none(), "upgrade: the same version is no upgrade");
    c.check(newer(&["1.1.0"], &["1.0.0"]).is_none(), "upgrade: never an older version");
    c.check(newer(&["1.0.0"], &[]).is_none(), "upgrade: nothing offered");
    c.check(newer(&["1.0.0"], &["2.0.0", "1.5.0"]).as_deref() == Some("2.0.0"), "upgrade: a major version is crossed");
    c.check(
        newer(&["1.0.0"], &["1.0.0", "1.1.0-rc.1"]).is_none(),
        "upgrade: a newer pre-release is not taken while a release is offered",
    );
    c.check(
        newer(&["1.0.0"], &["1.1.0-rc.1"]).is_none(),
        "upgrade: a release is never upgraded to a pre-release",
    );
    c.check(
        newer(&["1.1.0-rc.1"], &["1.1.0-rc.2"]).as_deref() == Some("1.1.0-rc.2"),
        "upgrade: a pre-release is upgraded to a newer pre-release",
    );
    c.check(
        newer(&["1.1.0-rc.1"], &["1.1.0-rc.2", "1.1.0"]).as_deref() == Some("1.1.0"),
        "upgrade: a pre-release is upgraded to the release",
    );
    c.check(newer(&[], &["1.0.0"]).is_none(), "upgrade: nothing installed, nothing upgraded");
    c.check(
        newer(&["2.0.0-rc.1"], &["1.9.0", "2.0.0-rc.2"]).is_none(),
        "upgrade: the release rule picks 1.9.0, older than the installed pre-release: no downgrade",
    );
    c.check(
        newer(&["1.0.0", "3.0.0"], &["2.0.0"]).is_none(),
        "upgrade: compared with every installed version, not only the default",
    );
    c.check(newer(&["2.0.0"], &["2.0.0", "2.0.1"]).as_deref() == Some("2.0.1"), "upgrade: patch release");

    // compare without repositories: every name is not offered.
    let db = Database {
        strict: Default::default(),
        id: String::new(),
        packages: vec![
            record("app", "1.0.0", Some("main")),
            record("app", "2.0.0", None),
            record("lib", "1.0.0", Some("main")),
        ],
        selections: vec![
            Selection { name: "app".to_string(), default: "1.0.0".to_string(), pinned: true },
            Selection { name: "lib".to_string(), default: "1.0.0".to_string(), pinned: false },
        ],
    };
    let none = Loaded { entries: Vec::new(), states: Vec::new(), now: 200 };
    let rows = upgrade::compare(&db, &none, None).unwrap_or_default();
    c.check(rows.len() == 2, "upgrade: one row per installed name");
    c.check(
        rows.iter().all(|r| r.status == Status::Absent && r.available.is_none() && r.repository.is_none()),
        "upgrade: no repository lists the names",
    );
    c.check(
        rows.first().is_some_and(|r| r.installed == "2.0.0" && r.default == "1.0.0" && r.pinned && r.from.is_none()),
        "upgrade: the newest installed version is compared; default, pin and source reported",
    );
    // A repository whose state cannot be used decides every name: unavailable,
    // never skipped to a later repository.
    let damaged = Loaded {
        entries: vec![entry("main"), entry("later")],
        states: vec![
            Err(Damage { ca: false, why: "damaged".to_string() }),
            Err(Damage { ca: false, why: "damaged".to_string() }),
        ],
        now: 200,
    };
    let rows = upgrade::compare(&db, &damaged, None).unwrap_or_default();
    c.check(
        rows.len() == 2
            && rows.iter().all(|r| {
                r.status == Status::Unavailable
                    && r.repository.as_deref() == Some("main")
                    && r.message.as_deref().is_some_and(|m| m.contains("repository main is unavailable"))
            }),
        "upgrade: an unusable first repository makes every name unavailable",
    );
    let (ages, lines) = upgrade::ages(&damaged);
    c.check(
        matches!(&ages, spam::json::Json::Array(a) if a.len() == 2)
            && lines.first().is_some_and(|l| l.contains("1970-01-01T00:01:40Z") && l.contains("100 seconds ago")),
        "upgrade: each repository's metadata age is reported",
    );
    let statuses = [
        (Status::Current, "current"),
        (Status::Outdated, "outdated"),
        (Status::Pinned, "pinned"),
        (Status::Source, "other-source"),
        (Status::Absent, "not-offered"),
        (Status::Removed, "not-offered"),
        (Status::Unavailable, "unavailable"),
        (Status::Unsupported, "unsupported"),
    ];
    c.check(statuses.iter().all(|(s, t)| s.text() == *t), "upgrade: status codes");
    c.check(
        Status::Pinned.held()
            && Status::Source.held()
            && Status::Unsupported.held()
            && Status::Locked.held()
            && Status::Removed.held()
            && !Status::Absent.held()
            && !Status::Current.held()
            && !Status::Outdated.held()
            && !Status::Unavailable.held(),
        "upgrade: held includes a repository removal, never an absent name",
    );

    // Issue #198: the one-install archive limit is checked for the upgrade before
    // any archive is fetched, with an upgrade-specific refusal and, for a full
    // upgrade, the same hint as the package-version limit.
    let max = MAX_PACKAGE as u64;
    c.check(
        upgrade::archive_limit(&[], false).is_ok() && upgrade::archive_limit(&[max], false).is_ok(),
        "upgrade: archives totaling at most 128 MiB pass the pre-check",
    );
    let refused = |lengths: &[u64], named: bool| match upgrade::archive_limit(lengths, named) {
        Err(Error::Repo("invalid", message)) => Some(message),
        _ => None,
    };
    let message = refused(&[max / 2, max / 2 + 1], false).unwrap_or_default();
    c.check(
        message.contains("nothing was changed")
            && message.contains("an upgrade is refused")
            && message.contains("134217729 bytes")
            && message.contains("128 MiB")
            && message.contains("spam upgrade NAME upgrades one name at a time"),
        "upgrade: more than 128 MiB of archives is refused with the upgrade limit and the hint",
    );
    let named = refused(&[max + 1], true).unwrap_or_default();
    c.check(
        named.contains("128 MiB") && !named.contains("spam upgrade NAME"),
        "upgrade: upgrade NAME over the archive limit gives no hint it cannot follow",
    );
    c.check(
        matches!(upgrade::archive_limit(&[u64::MAX, 1], false), Err(Error::Invalid("candidate size overflow"))),
        "upgrade: an overflowing archive total is refused like the fetch",
    );
}
