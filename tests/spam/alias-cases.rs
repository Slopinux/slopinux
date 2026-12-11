//! Stage 8 #7 alias trees (D-090 as amended 2026-12-06): the dependency closure
//! of each exact alias, the merged tree it contains, its partial links, every
//! refusal and both bounds. Pure functions; no filesystem effects.
use super::Checks;
use alloc::{
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    aliases::{self, Layout},
    database::{Database, File, Reason, Record, Selection},
    fs::Error,
    resolver::{self, Capability, Package},
    version::Version,
};

/// An entry: "dir/" is a directory (mode 0755), "path->target" a symlink, "path%700"
/// a directory with that mode, anything else a regular file.
fn file(spec: &str) -> File {
    let (path, kind, mode, target) = if let Some((path, target)) = spec.split_once("->") {
        (path, "symlink", 0o777, target)
    } else if let Some(path) = spec.strip_suffix('/') {
        (path, "directory", 0o755, "")
    } else if let Some((path, mode)) = spec.split_once('%') {
        (path, "directory", u32::from_str_radix(mode, 8).unwrap(), "")
    } else {
        (spec, "file", 0o755, "")
    };
    File {
        path: path.to_string(),
        kind: kind.to_string(),
        mode,
        size: target.len(),
        // Not read by the alias planner; empty to keep the large cases cheap
        // under sloplibc's first-fit allocator.
        hash: String::new(),
        target: target.to_string(),
    }
}
fn record(name: &str, version: &str, files: &[&str]) -> Record {
    let mut files: Vec<File> = files.iter().map(|f| file(f)).collect();
    files.sort_by(|a, b| a.path.cmp(&b.path));
    Record {
        name: name.to_string(),
        version: version.to_string(),
        archive: format!("{:0>64}", name.len() * 100 + version.len()),
        key: "0".repeat(64),
        reason: Reason::Explicit,
        protected: false,
        with_optional: false,
        files,
        repository: None,
    }
}
/// One installed package: identity, dependencies, provided capabilities, files.
struct Spec<'a>(&'a str, &'a str, &'a [&'a str], &'a [&'a str], &'a [&'a str]);
/// Database (records in the given order, which must be the canonical one; the first
/// version of a name is its default) and the dependency graph of `specs`.
fn installed(specs: &[Spec]) -> (Database, resolver::Graph) {
    let mut db = Database::empty();
    let mut packages = Vec::new();
    for Spec(name, version, deps, provides, files) in specs {
        db.packages.push(record(name, version, files));
        if db.selection(name).is_none() {
            db.selections.push(Selection {
                name: name.to_string(),
                default: version.to_string(),
                pinned: false,
            });
        }
        let mut p = super::resolver_cases::pkg(name, version, deps);
        p.provides = provides
            .iter()
            .map(|c| {
                let (n, v) = c.split_once('@').unwrap();
                Capability {
                    name: n.to_string(),
                    version: Version::parse(v).unwrap(),
                }
            })
            .collect();
        packages.push(p);
    }
    db.selections.sort_by(|a, b| a.name.cmp(&b.name));
    let graph = resolver::graph(&packages).unwrap();
    (db, graph)
}
fn members(layout: &Layout, db: &Database, alias: &str) -> Vec<String> {
    layout.trees[alias]
        .members
        .iter()
        .map(|&m| db.packages[m].identity())
        .collect()
}
/// "path=owner" for every entry of one alias tree.
fn contents(layout: &Layout, alias: &str) -> Vec<String> {
    layout.trees[alias]
        .files
        .iter()
        .map(|(path, (owner, _))| format!("{}={}", path, owner.identity()))
        .collect()
}
fn conflict(result: Result<Layout, Error>, parts: &[&str]) -> bool {
    matches!(result, Err(Error::Conflict(m)) if parts.iter().all(|p| m.contains(p)))
}

pub(super) fn run(c: &mut Checks) {
    // No dependencies: the tree is the version's own files.
    let (db, graph) = installed(&[Spec("a", "1.0.0", &[], &[], &["bin/", "bin/a"])]);
    let layout = aliases::layout(&db, &graph).unwrap();
    c.check(members(&layout, &db, "a@1.0.0") == ["a@1.0.0"], "aliases: no dependencies");
    c.check(contents(&layout, "a@1.0.0") == ["bin=a@1.0.0", "bin/a=a@1.0.0"], "aliases: own files only");
    c.check(
        layout.links.iter().map(|(k, v)| format!("{}->{}", k, v)).collect::<Vec<_>>()
            == ["a->a@1.0.0", "a@1->a@1.0.0", "a@1.0->a@1.0.0"],
        "aliases: partial entries link to the exact entry",
    );
    c.check(layout.entries == 1 + 2 + 3, "aliases: entry count");

    // The reviewer's shape (PR #106): launch's link resolves through its dependency.
    let shape = [
        Spec("engine", "1.0.0", &[], &[], &["lib/", "lib/engine"]),
        Spec("launch", "1.0.0", &["engine"], &[], &["bin/", "bin/launch->../lib/engine"]),
    ];
    let (db, graph) = installed(&shape);
    let layout = aliases::layout(&db, &graph).unwrap();
    c.check(
        contents(&layout, "launch@1.0.0")
            == ["bin=launch@1.0.0", "bin/launch=launch@1.0.0", "lib=engine@1.0.0", "lib/engine=engine@1.0.0"],
        "aliases: the tree holds the dependency's files",
    );
    c.check(members(&layout, &db, "engine@1.0.0") == ["engine@1.0.0"], "aliases: no reverse dependencies");
    // Leaving the dependency out (the original bug) is a dangling link.
    let (db, graph) = installed(&[Spec("launch", "1.0.0", &[], &[], &["bin/", "bin/launch->../lib/engine"])]);
    c.check(
        conflict(aliases::layout(&db, &graph), &["aliases/launch@1.0.0/bin/launch", "does not resolve", "launch@1.0.0"]),
        "aliases: a link that does not resolve inside its tree is refused",
    );

    // A chain.
    let (db, graph) = installed(&[
        Spec("a", "1.0.0", &["b"], &[], &["a"]),
        Spec("b", "1.0.0", &["c"], &[], &["b"]),
        Spec("c", "1.0.0", &[], &[], &["c"]),
    ]);
    let layout = aliases::layout(&db, &graph).unwrap();
    c.check(members(&layout, &db, "a@1.0.0") == ["a@1.0.0", "b@1.0.0", "c@1.0.0"], "aliases: chain closure");
    c.check(members(&layout, &db, "b@1.0.0") == ["b@1.0.0", "c@1.0.0"], "aliases: chain middle");
    c.check(members(&layout, &db, "c@1.0.0") == ["c@1.0.0"], "aliases: chain end");

    // A diamond with a directory shared at equal modes.
    let (db, graph) = installed(&[
        Spec("a", "1.0.0", &["b", "c"], &[], &["a"]),
        Spec("b", "1.0.0", &["d"], &[], &["lib/", "lib/b"]),
        Spec("c", "1.0.0", &["d"], &[], &["lib/", "lib/c"]),
        Spec("d", "1.0.0", &[], &[], &["lib/", "lib/d"]),
    ]);
    let layout = aliases::layout(&db, &graph).unwrap();
    c.check(
        members(&layout, &db, "a@1.0.0") == ["a@1.0.0", "b@1.0.0", "c@1.0.0", "d@1.0.0"],
        "aliases: diamond closure contains the shared dependency once",
    );
    c.check(
        contents(&layout, "a@1.0.0") == ["a=a@1.0.0", "lib=b@1.0.0", "lib/b=b@1.0.0", "lib/c=c@1.0.0", "lib/d=d@1.0.0"],
        "aliases: diamond tree merges the shared directory",
    );

    // A virtual provider.
    let (db, graph) = installed(&[
        Spec("app", "1.0.0", &["editor@>=1"], &[], &["bin/", "bin/app->vim"]),
        Spec("vim", "9.0.0", &[], &["editor@1.0.0"], &["bin/", "bin/vim"]),
    ]);
    let layout = aliases::layout(&db, &graph).unwrap();
    c.check(members(&layout, &db, "app@1.0.0") == ["app@1.0.0", "vim@9.0.0"], "aliases: virtual provider in the closure");

    // Several installed versions of a dependency: each edge uses its newest match;
    // a package in several closures appears in each tree.
    let (db, graph) = installed(&[
        Spec("one", "1.0.0", &["lib@<2.0.0"], &[], &["one->lib"]),
        Spec("two", "1.0.0", &["lib@>=1.0.0"], &[], &["two->lib"]),
        Spec("lib", "1.0.0", &[], &[], &["lib"]),
        Spec("lib", "2.0.0", &[], &[], &["lib"]),
    ]);
    let layout = aliases::layout(&db, &graph).unwrap();
    c.check(members(&layout, &db, "one@1.0.0") == ["one@1.0.0", "lib@1.0.0"], "aliases: the edge's version is in the closure");
    c.check(members(&layout, &db, "two@1.0.0") == ["two@1.0.0", "lib@2.0.0"], "aliases: newest matching version");
    c.check(
        contents(&layout, "one@1.0.0") == ["lib=lib@1.0.0", "one=one@1.0.0"]
            && contents(&layout, "two@1.0.0") == ["lib=lib@2.0.0", "two=two@1.0.0"],
        "aliases: each tree holds the files of its own dependency version",
    );
    c.check(
        layout.trees["lib@2.0.0"].members == [3] && layout.links["lib"] == "lib@1.0.0",
        "aliases: a dependency's own tree and its default entry",
    );
    c.check(aliases::closure(&graph, 0) == [0, 2], "aliases: closure() returns sorted record indices");

    // Refusals name the alias and the packages involved.
    let (db, graph) = installed(&[
        Spec("app", "1.0.0", &["x", "y"], &[], &["app"]),
        Spec("x", "1.0.0", &[], &[], &["bin/", "bin/z"]),
        Spec("y", "1.0.0", &[], &[], &["bin/", "bin/z"]),
    ]);
    c.check(
        conflict(aliases::layout(&db, &graph), &["aliases/app@1.0.0/bin/z", "x@1.0.0", "y@1.0.0"]),
        "aliases: a file conflict inside one closure is refused",
    );
    let (db, graph) = installed(&[
        Spec("app", "1.0.0", &["x", "y"], &[], &["app"]),
        Spec("x", "1.0.0", &[], &[], &["share%755", "share/x"]),
        Spec("y", "1.0.0", &[], &[], &["share%700", "share/y"]),
    ]);
    c.check(
        conflict(aliases::layout(&db, &graph), &["aliases/app@1.0.0/share", "x@1.0.0", "y@1.0.0"]),
        "aliases: directories with disagreeing modes in one closure are refused",
    );
    let (db, graph) = installed(&[
        Spec("app", "1.0.0", &["x", "y"], &[], &["app"]),
        Spec("x", "1.0.0", &[], &[], &["a"]),
        Spec("y", "1.0.0", &[], &[], &["a/b"]),
    ]);
    c.check(
        conflict(aliases::layout(&db, &graph), &["aliases/app@1.0.0/a/b", "x@1.0.0", "y@1.0.0"]),
        "aliases: a file above another member's path is refused",
    );
    let (db, graph) = installed(&[
        Spec("d", "2.0.0", &[], &[], &["a->."]),
        Spec("up", "1.0.0", &["d"], &[], &["x->a/../a/f"]),
    ]);
    c.check(
        conflict(aliases::layout(&db, &graph), &["aliases/up@1.0.0", "unsafe link graph", "d@2.0.0"]),
        "aliases: a link escaping the alias tree is refused",
    );
    let (db, graph) = installed(&[
        Spec("d", "1.0.0", &[], &[], &["a/", "a/f"]),
        Spec("up", "1.0.0", &["d"], &[], &["x->a/../a/f"]),
    ]);
    c.check(aliases::layout(&db, &graph).is_ok(), "aliases: the same link resolves with a directory");
    let (db, graph) = installed(&[Spec("l", "1.0.0", &[], &[], &["x->y", "y->x"])]);
    c.check(
        conflict(aliases::layout(&db, &graph), &["aliases/l@1.0.0", "unsafe link graph"]),
        "aliases: a link loop is refused",
    );
    for (files, ok) in [
        (&["bin/", "bin/up->.."][..], true),
        (&["top->."][..], true),
        (&["bin/", "bin/f", "bin/l->f/x"][..], false),
        (&["bin/", "bin/l->missing/../f"][..], false),
        (&["bin/", "bin/l->../missing"][..], false),
    ] {
        let (db, graph) = installed(&[Spec("l", "1.0.0", &[], &[], files)]);
        c.check(aliases::layout(&db, &graph).is_ok() == ok, "aliases: link resolution inside one tree");
    }

    // Bounds: one tree, and all alias entries of a generation.
    let names: Vec<String> = (0..=aliases::MAX_TREE_ENTRIES).map(|i| format!("f{:05}", i)).collect();
    let all: Vec<&str> = names.iter().map(String::as_str).collect();
    // (Trees of 3,853 entries are accepted in the generation case below.)
    let (db, graph) = installed(&[Spec("big", "1.0.0", &[], &[], &all)]);
    c.check(
        matches!(aliases::layout(&db, &graph), Err(Error::Invalid(m)) if m == "an alias tree exceeds 4,096 entries"),
        "aliases: a tree above its entry limit is refused",
    );
    // A base package with B files and 16 dependents with 16 entries each: the base
    // tree has 1 + B entries, each dependent's 1 + B + 16, plus 3 partial links per
    // name, so B = 3,836 reaches 65,536 exactly (4,092 installed files in total).
    let own: Vec<Vec<String>> = (0..16)
        .map(|i| {
            let mut v: Vec<String> = (0..15).map(|j| format!("o{:02}/f{:02}", i, j)).collect();
            v.push(format!("o{:02}/", i));
            v
        })
        .collect();
    let own: Vec<Vec<&str>> = own.iter().map(|v| v.iter().map(String::as_str).collect()).collect();
    let pkgs: Vec<String> = (0..16).map(|i| format!("p{:02}", i)).collect();
    let generation = |base: usize| {
        let mut specs = vec![Spec("base", "1.0.0", &[], &[], &all[..base])];
        for (name, files) in pkgs.iter().zip(&own) {
            specs.push(Spec(name, "1.0.0", &["base"], &[], files));
        }
        installed(&specs)
    };
    let (db, graph) = generation(3836);
    c.check(
        aliases::layout(&db, &graph).is_ok_and(|l| l.entries == aliases::MAX_ENTRIES),
        "aliases: a generation at its alias entry limit",
    );
    let (db, graph) = generation(3837);
    c.check(
        matches!(aliases::layout(&db, &graph), Err(Error::Invalid(m)) if m == "alias trees exceed 65,536 entries in one generation"),
        "aliases: a generation above its alias entry limit is refused",
    );
    // A graph that does not belong to the database is an error, not a wrong tree.
    let (db, _) = installed(&shape);
    let (_, other) = installed(&shape[..1]);
    c.check(aliases::layout(&db, &other).is_err(), "aliases: mismatched graph");
    let _: Option<Package> = None;
}
