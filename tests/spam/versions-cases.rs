//! Stage 8 #7 (D-090): NAME@SPEC arguments, alias selection, the default-version
//! policy and pin rules. Pure functions; no filesystem effects.
use super::Checks;
use alloc::{
    collections::BTreeMap,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    database::{Database, Reason, Record, Selection},
    fs::Error,
    version::Version,
    versions::{self, Bare, Spec, Target},
};

fn parsed(list: &[&str]) -> Vec<Version> {
    list.iter().map(|v| Version::parse(v).unwrap()).collect()
}
/// The alias table rendered as "alias -> version" (exact entries "alias -> root").
fn table(list: &[&str], default: &str) -> Vec<String> {
    let versions = parsed(list);
    let d = list.iter().position(|v| *v == default).unwrap();
    versions::aliases("xyz", &versions, d)
        .iter()
        .map(|(alias, target)| match target {
            Target::Root(i) => alloc::format!("{} = {}", alias, list[*i]),
            Target::Entry(i) => alloc::format!("{} -> {}", alias, list[*i]),
        })
        .collect()
}
fn record(name: &str, version: &str) -> Record {
    Record {
        name: name.to_string(),
        version: version.to_string(),
        archive: "0".repeat(64),
        key: "0".repeat(64),
        reason: Reason::Explicit,
        protected: false,
        with_optional: false,
        files: Vec::new(),
        repository: None,
    }
}
fn records(list: &[(&str, &str)]) -> Vec<Record> {
    list.iter().map(|(n, v)| record(n, v)).collect()
}
fn sel(name: &str, default: &str, pinned: bool) -> Selection {
    Selection {
        name: name.to_string(),
        default: default.to_string(),
        pinned,
    }
}
fn defaults(result: Result<Vec<Selection>, Error>) -> Option<BTreeMap<String, (String, bool)>> {
    result
        .ok()
        .map(|list| list.into_iter().map(|s| (s.name, (s.default, s.pinned))).collect())
}
fn expect(pairs: &[(&str, &str, bool)]) -> Option<BTreeMap<String, (String, bool)>> {
    Some(
        pairs
            .iter()
            .map(|(n, v, p)| (n.to_string(), (v.to_string(), *p)))
            .collect(),
    )
}

pub(super) fn run(c: &mut Checks) {
    // NAME[@SPEC] arguments.
    for ok in ["xyz", "xyz@1", "xyz@1.2", "xyz@1.2.3", "xyz@1.0.0-rc.1+b.5", "lib.so+x@2024.1"] {
        c.check(Spec::parse(ok).is_ok_and(|s| s.text() == ok), "versions: NAME@SPEC parses and prints back");
    }
    c.check(
        Spec::parse("xyz@1.2").ok()
            == Some(Spec {
                name: "xyz".to_string(),
                version: Some("1.2".to_string()),
            }),
        "versions: NAME@SPEC fields",
    );
    for (bad, why) in [
        ("", "invalid package name"),
        ("@1", "invalid package name"),
        ("../xyz", "invalid package name"),
        ("xyz@", "invalid version in NAME@VERSION"),
        ("xyz@@1", "invalid version in NAME@VERSION"),
        ("xyz@1@2", "invalid version in NAME@VERSION"),
        ("xyz@>=1.0.0", "invalid version in NAME@VERSION"),
        ("xyz@1 2", "invalid version in NAME@VERSION"),
        ("xyz@1.0.0-", "invalid version in NAME@VERSION"),
    ] {
        c.check(
            matches!(Spec::parse(bad), Err(Error::Invalid(m)) if m == why),
            "versions: malformed NAME@SPEC gives its defined error",
        );
    }

    // Specification §5.1 example.
    c.check(
        table(&["1.1.0", "1.2.3", "2.0.0"], "1.2.3")
            == [
                "xyz -> 1.2.3",
                "xyz@1 -> 1.2.3",
                "xyz@1.1 -> 1.1.0",
                "xyz@1.1.0 = 1.1.0",
                "xyz@1.2 -> 1.2.3",
                "xyz@1.2.3 = 1.2.3",
                "xyz@2 -> 2.0.0",
                "xyz@2.0 -> 2.0.0",
                "xyz@2.0.0 = 2.0.0",
            ],
        "versions: specification alias example",
    );
    // The bare name follows the default, not the newest version.
    c.check(
        table(&["1.1.0", "2.0.0"], "1.1.0")[0] == "xyz -> 1.1.0",
        "versions: bare alias is the default version",
    );
    // Gaps: no 1.0/1.2 series entries exist when nothing is installed there.
    c.check(
        table(&["1.1.0", "2.0.0"], "2.0.0")
            == [
                "xyz -> 2.0.0",
                "xyz@1 -> 1.1.0",
                "xyz@1.1 -> 1.1.0",
                "xyz@1.1.0 = 1.1.0",
                "xyz@2 -> 2.0.0",
                "xyz@2.0 -> 2.0.0",
                "xyz@2.0.0 = 2.0.0",
            ],
        "versions: gaps produce no empty series entries",
    );
    c.check(
        table(&["0.1.0"], "0.1.0") == ["xyz -> 0.1.0", "xyz@0 -> 0.1.0", "xyz@0.1 -> 0.1.0", "xyz@0.1.0 = 0.1.0"],
        "versions: single version",
    );
    // Pre-releases appear in a series only when it has no release (decision 7).
    let pre = table(&["1.2.3", "1.3.0-rc.1", "2.0.0-alpha", "2.0.0-beta"], "1.2.3");
    for entry in ["xyz@1 -> 1.2.3", "xyz@1.3 -> 1.3.0-rc.1", "xyz@2 -> 2.0.0-beta", "xyz@2.0 -> 2.0.0-beta"] {
        c.check(pre.iter().any(|e| e == entry), "versions: pre-release only when the series has no release");
    }
    c.check(
        table(&["1.0.0-rc.2", "1.0.0-rc.10", "1.0.0-rc.9"], "1.0.0-rc.2")
            .iter()
            .any(|e| e == "xyz@1 -> 1.0.0-rc.10"),
        "versions: numeric pre-release identifiers compare numerically",
    );
    // Build metadata is not a pre-release; equal precedence orders by text.
    let build = table(&["1.0.0+b2", "1.0.0", "1.0.0+b1", "1.1.0-rc.1"], "1.0.0");
    c.check(
        build.iter().any(|e| e == "xyz@1 -> 1.0.0+b2") && build.iter().any(|e| e == "xyz@1.0 -> 1.0.0+b2"),
        "versions: build metadata releases count as releases",
    );
    c.check(
        build.iter().any(|e| e == "xyz@1.0.0+b1 = 1.0.0+b1"),
        "versions: build metadata keeps its own exact entry",
    );
    // Generic versions get exact entries only; an exact version wins over a series.
    c.check(
        table(&["2024.1", "9.6p1"], "9.6p1") == ["xyz -> 9.6p1", "xyz@2024.1 = 2024.1", "xyz@9.6p1 = 9.6p1"],
        "versions: generic versions have no series entries",
    );
    c.check(
        table(&["1", "1.2", "1.2.3", "1.5.0"], "1.2.3")
            == [
                "xyz -> 1.2.3",
                "xyz@1 = 1",
                "xyz@1.2 = 1.2",
                "xyz@1.2.3 = 1.2.3",
                "xyz@1.5 -> 1.5.0",
                "xyz@1.5.0 = 1.5.0",
            ],
        "versions: an installed exact version wins over a series of the same text",
    );
    let list = parsed(&["1.1.0", "1.2.3", "2.0.0-rc.1"]);
    c.check(versions::select(&list, "1.1.0") == Some(0), "versions: exact select");
    c.check(versions::select(&list, "1") == Some(1), "versions: major select");
    c.check(versions::select(&list, "2") == Some(2), "versions: pre-release-only series select");
    c.check(versions::select(&list, "2.1").is_none(), "versions: empty series select");
    c.check(versions::select(&list, "01").is_none(), "versions: series key is canonical");
    c.check(versions::select(&list, "1.2.4").is_none(), "versions: absent exact select");
    c.check(versions::newest(&list, 0..3) == Some(1), "versions: newest prefers a release");
    c.check(versions::newest(&list, [2].into_iter()) == Some(2), "versions: newest pre-release when no release");
    c.check(versions::newest(&list, core::iter::empty()).is_none(), "versions: newest of nothing");

    // Default-version policy (decisions 1, 5, 6).
    let two = records(&[("xyz", "1.0.0"), ("xyz", "2.0.0")]);
    c.check(
        defaults(versions::reselect(&[], &records(&[("xyz", "1.0.0")]), Some(("xyz", "1.0.0"))))
            == expect(&[("xyz", "1.0.0", false)]),
        "policy: the first explicit version is the default",
    );
    c.check(
        defaults(versions::reselect(&[], &records(&[("lib", "1.0.0"), ("lib", "2.0.0-rc.1")]), None))
            == expect(&[("lib", "1.0.0", false)]),
        "policy: a new dependency name defaults to its newest release",
    );
    c.check(
        defaults(versions::reselect(&[sel("xyz", "1.0.0", false)], &two, Some(("xyz", "2.0.0"))))
            == expect(&[("xyz", "2.0.0", false)]),
        "policy: an explicit install becomes the default",
    );
    c.check(
        defaults(versions::reselect(&[sel("xyz", "2.0.0", false)], &two, Some(("xyz", "1.0.0"))))
            == expect(&[("xyz", "1.0.0", false)]),
        "policy: explicitly installing an older version also selects it",
    );
    c.check(
        defaults(versions::reselect(&[sel("xyz", "1.0.0", false)], &two, Some(("app", "1.0.0"))))
            == expect(&[("xyz", "1.0.0", false)]),
        "policy: a dependency never steals an existing default",
    );
    c.check(
        defaults(versions::reselect(&[sel("xyz", "1.0.0", true)], &two, Some(("xyz", "2.0.0"))))
            == expect(&[("xyz", "1.0.0", true)]),
        "policy: a pin holds the default against an explicit install",
    );
    c.check(
        matches!(
            versions::reselect(&[sel("xyz", "1.0.0", true)], &records(&[("xyz", "2.0.0")]), None),
            Err(Error::Pinned(_))
        ),
        "policy: removing the pinned version is refused",
    );
    c.check(
        defaults(versions::reselect(
            &[sel("xyz", "3.0.0", false)],
            &records(&[("xyz", "1.5.0"), ("xyz", "2.0.0-rc.1"), ("xyz", "1.2.0")]),
            None
        )) == expect(&[("xyz", "1.5.0", false)]),
        "policy: a removed default moves to the newest remaining release",
    );
    c.check(
        defaults(versions::reselect(
            &[sel("xyz", "3.0.0", false)],
            &records(&[("xyz", "2.0.0-rc.1"), ("xyz", "2.0.0-rc.2")]),
            None
        )) == expect(&[("xyz", "2.0.0-rc.2", false)]),
        "policy: only pre-releases remain: the newest pre-release",
    );
    c.check(
        defaults(versions::reselect(&[sel("gone", "1.0.0", false), sel("xyz", "1.0.0", false)], &two, None))
            == expect(&[("xyz", "1.0.0", false)]),
        "policy: a removed unpinned name loses its selection",
    );
    c.check(
        matches!(
            versions::reselect(&[sel("gone", "1.0.0", true), sel("xyz", "1.0.0", false)], &two, None),
            Err(Error::Pinned(_))
        ),
        "policy: removing the only version of a pinned name is refused",
    );

    // Record lookup: bare NAME means the default; remove needs it unique.
    let db = Database {
        strict: Default::default(),
        id: String::new(),
        packages: records(&[("app", "1.0.0"), ("xyz", "1.0.0"), ("xyz", "1.2.0"), ("xyz", "2.0.0")]),
        selections: vec![sel("app", "1.0.0", false), sel("xyz", "1.2.0", false)],
    };
    let find = |text: &str, bare| versions::find(&db, &Spec::parse(text).unwrap(), bare);
    c.check(find("xyz", Bare::Default).ok() == Some(2), "find: bare name is the default");
    c.check(find("xyz@1", Bare::Default).ok() == Some(2), "find: series by alias rules");
    c.check(
        matches!(find("xyz@1", Bare::Unique), Err(Error::Ambiguous(m)) if m.contains("1.0.0, 1.2.0") && !m.contains("2.0.0")),
        "find: remove of a series matching several versions is ambiguous",
    );
    c.check(find("xyz@1.2", Bare::Unique).ok() == Some(2), "find: remove of a series matching one version");
    c.check(find("xyz@2", Bare::Unique).ok() == Some(3), "find: remove of a major series matching one version");
    c.check(find("xyz@2.0.0", Bare::Unique).ok() == Some(3), "find: exact version");
    c.check(find("app", Bare::Unique).ok() == Some(0), "find: a single version is unique");
    c.check(
        matches!(find("xyz", Bare::Unique), Err(Error::Ambiguous(m)) if m.contains("1.0.0, 1.2.0, 2.0.0")),
        "find: bare remove with several versions is ambiguous",
    );
    c.check(matches!(find("xyz@3", Bare::Default), Err(Error::Missing(_))), "find: no matching version");
    c.check(matches!(find("none", Bare::Default), Err(Error::Missing(_))), "find: not installed");
    // Exact beats series for remove too (owner answer E): a generic `1` is exact.
    let generic = Database {
        strict: Default::default(),
        id: String::new(),
        packages: records(&[("xyz", "1"), ("xyz", "1.2.3"), ("xyz", "1.5.0")]),
        selections: vec![sel("xyz", "1.5.0", false)],
    };
    c.check(
        versions::find(&generic, &Spec::parse("xyz@1").unwrap(), Bare::Unique).ok() == Some(0),
        "find: remove of an exact version equal to a series key is not ambiguous",
    );
    let table = versions::table(&db).unwrap();
    c.check(
        table.len() == 4 + 9 && table.get("xyz") == Some(&versions::Link::Entry("xyz@1.2.0".to_string())),
        "table: whole-database alias table",
    );
    c.check(
        versions::check_component(&"n".repeat(128), &"1".repeat(126)).is_ok()
            && versions::check_component(&"n".repeat(128), &"1".repeat(127)).is_err(),
        "versions: 255-byte alias entry bound",
    );
}
