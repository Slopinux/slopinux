//! Resolver tests use specification examples and a small exhaustive oracle.
use super::Checks;
use alloc::{collections::BTreeSet, format, string::ToString, vec, vec::Vec};
use spam::{
    fs::Error,
    resolver::{self, Package, Requirement},
    version::Version,
};
pub(super) fn pkg(name: &str, version: &str, deps: &[&str]) -> Package {
    Package {
        name: name.to_string(),
        version: Version::parse(version).unwrap(),
        runtime: deps
            .iter()
            .map(|s| Requirement::parse(s).unwrap())
            .collect(),
        build: Vec::new(),
        optional: Vec::new(),
        provides: Vec::new(),
        conflicts: Vec::new(),
        with_optional: false,
    }
}
fn names(p: &[Package], result: &[usize]) -> Vec<alloc::string::String> {
    let mut names: Vec<_> = result
        .iter()
        .map(|&i| format!("{}@{}", p[i].name, p[i].version))
        .collect();
    names.sort();
    names
}
pub(super) fn run(c: &mut Checks) {
    for input in [
        "lib",
        "lib@*",
        "lib@>=1.0.0,<2.0.0",
        "cap@^0.2.3",
        "a@=1.0.0-rc.1",
    ] {
        c.check(
            Requirement::parse(input).is_ok(),
            "resolver: dependency syntax",
        );
    }
    for input in [
        "", "../a", "a@", "a@@1", "a @*", "@1", "a@>==1", "a\n", "a@1||2",
    ] {
        c.check(
            Requirement::parse(input).is_err(),
            "resolver: malformed dependency refused",
        );
    }
    let mut p = vec![
        pkg("app", "1.0.0", &["lib@>=1.0.0,<2.0.0"]),
        pkg("lib", "2.0.0", &[]),
        pkg("lib", "1.0.0", &["leaf"]),
        pkg("leaf", "1.0.0", &[]),
    ];
    let result = resolver::solve(&p, 0, &[]).unwrap();
    c.check(
        names(&p, &result) == ["app@1.0.0", "leaf@1.0.0", "lib@1.0.0"],
        "resolver: recursive compatible version",
    );
    p[2].runtime.push(Requirement::parse("missing").unwrap());
    c.check(
        resolver::solve(&p, 0, &[]).is_err(),
        "resolver: missing transitive dependency refused",
    );
    // Stage 8 #7 (D-090): disjoint constraints on one name are satisfied by
    // two versions side by side (before #7 this was unsatisfiable).
    let mut p = vec![
        pkg("app", "1.0.0", &["lib@<2.0.0", "other"]),
        pkg("lib", "2.0.0", &[]),
        pkg("lib", "1.0.0", &[]),
        pkg("other", "1.0.0", &["lib@>=2.0.0"]),
    ];
    c.check(
        names(&p, &resolver::solve(&p, 0, &[]).unwrap())
            == ["app@1.0.0", "lib@1.0.0", "lib@2.0.0", "other@1.0.0"],
        "resolver: several versions of one dependency coexist",
    );
    // A self-conflict makes those versions mutually exclusive again.
    p[1].conflicts.push(Requirement::parse("lib@<2.0.0").unwrap());
    c.check(
        resolver::solve(&p, 0, &[]).is_err(),
        "resolver: self-conflict refuses two versions of one name",
    );
    let p = vec![
        pkg("app", "1.0.0", &["lib@>=2.0.0"]),
        pkg("lib", "1.0.0", &[]),
        pkg("lib", "2.0.0", &[]),
    ];
    let chosen = resolver::solve(&p, 0, &[1]).unwrap();
    c.check(
        chosen == [0, 1, 2],
        "resolver: an installed version stays; a compatible second version is added",
    );
    let mut q = p.clone();
    q[2].conflicts.push(Requirement::parse("lib@<2.0.0").unwrap());
    c.check(
        resolver::solve(&q, 0, &[1]).is_err(),
        "resolver: self-conflict with a retained installed version refused",
    );
    c.check(
        resolver::solve(&q, 2, &[]).ok() == Some(vec![2]),
        "resolver: a self-conflict does not conflict with the package itself",
    );
    c.check(
        resolver::solve(&p, 0, &[3]).is_err(),
        "resolver: out-of-range retained index refused",
    );
    let twin = vec![pkg("lib", "1.0.0", &[]), pkg("lib", "1.0.0", &[])];
    c.check(
        resolver::solve(&twin, 0, &[1]).is_err() && resolver::graph(&twin).is_err(),
        "resolver: two archives of one name@version cannot both be selected",
    );
    let both = vec![
        pkg("app", "1.0.0", &["lib@>=1.0.0"]),
        pkg("lib", "1.0.0", &[]),
        pkg("lib", "2.0.0", &[]),
        pkg("lib", "1.5.0-rc.1", &[]),
    ];
    let graph = resolver::graph(&both).unwrap();
    c.check(
        graph.edges.len() == 1 && graph.edges[0].to == 2,
        "resolver: graph edge goes to the newest matching installed version",
    );
    c.check(
        graph.reachable(&[0]) == [true, false, true, false],
        "resolver: autoremove reachability keeps only the chosen version",
    );
    let installed_other = vec![
        pkg("app", "1.0.0", &["lib@<2.0.0"]),
        pkg("lib", "2.0.0", &[]),
        pkg("lib", "1.0.0", &[]),
    ];
    c.check(
        resolver::solve(&installed_other, 0, &[1]).ok() == Some(vec![0, 1, 2]),
        "resolver: an installed non-matching version does not block a matching one",
    );
    let p = vec![
        pkg("app", "1.0.0", &["lib"]),
        pkg("lib", "1.0.0", &[]),
        pkg("lib", "2.0.0", &[]),
    ];
    c.check(
        resolver::solve(&p, 0, &[]).unwrap() == [0, 1],
        "resolver: installed-first caller order is respected",
    );
    for deps in [
        vec![pkg("a", "1.0.0", &["a"])],
        vec![pkg("a", "1.0.0", &["b"]), pkg("b", "1.0.0", &["a"])],
    ] {
        c.check(
            resolver::graph(&deps).is_err(),
            "resolver: self and mutual cycles refused",
        );
        c.check(
            resolver::solve(&deps, 0, &[]).is_err(),
            "resolver: solver refuses cycles",
        );
    }
    let mut p = vec![
        pkg("app", "1.0.0", &["tls@>=3.0.0"]),
        pkg("provider", "2.0.0", &[]),
    ];
    p[1].provides.push(resolver::Capability {
        name: "tls".to_string(),
        version: Version::parse("3.1.0").unwrap(),
    });
    c.check(
        resolver::solve(&p, 0, &[]).unwrap() == [0, 1],
        "resolver: capability has its own version",
    );
    p[1].conflicts.push(Requirement::parse("app").unwrap());
    c.check(
        resolver::solve(&p, 0, &[]).is_err(),
        "resolver: conflicts checked in both directions",
    );
    p[1].conflicts.clear();
    p[0].conflicts
        .push(Requirement::parse("tls@>=3.0.0").unwrap());
    c.check(
        resolver::solve(&p, 0, &[]).is_err(),
        "resolver: conflicts include provided capabilities",
    );
    // Issue #180: graph_claimed applies install's claimed-name rule to affected requirements.
    let mut p = vec![
        pkg("xuser", "1.0.0", &["foo@<2.0.0"]),
        pkg("foo", "2.0.0", &[]),
        pkg("fooprov", "1.0.0", &[]),
    ];
    p[2].provides.push(resolver::Capability {
        name: "foo".to_string(),
        version: Version::parse("1.5.0").unwrap(),
    });
    let claimed = |names: &[&str]| names.iter().map(|s| s.to_string()).collect::<BTreeSet<_>>();
    let removed = pkg("foo", "1.0.0", &[]);
    let claims = |names: &[&str]| spam::repos::Claims { names: claimed(names), all: false };
    c.check(
        resolver::graph_claimed(&p, &p[1], &claims(&["foo"])).is_ok(),
        "resolver: removing an out-of-range version leaves the provider eligible",
    );
    c.check(
        resolver::graph(&p).is_ok(),
        "resolver: plain graph accepts a provider for a package name",
    );
    c.check(
        matches!(
            resolver::graph_claimed(&p, &removed, &claims(&["foo"])),
            Err(Error::Dependency(ref m)) if m.as_str() == "xuser@1.0.0 requires foo@<2.0.0"
        ),
        "resolver: graph_claimed refuses a provider for a claimed name",
    );
    c.check(
        resolver::graph_claimed(&p, &removed, &claims(&["other"])).is_ok(),
        "resolver: graph_claimed keeps the plain rule for an unclaimed capability",
    );
    let mut with_foo = p.clone();
    with_foo[1].version = Version::parse("1.0.0").unwrap();
    let graph = resolver::graph_claimed(&with_foo, &removed, &claims(&["foo"])).unwrap();
    c.check(
        graph.edges.len() == 1 && graph.edges[0].from == 0 && graph.edges[0].to == 1,
        "resolver: graph_claimed chooses the package of the claimed name, not a provider",
    );
    let mut p = vec![pkg("app", "1.0.0", &[]), pkg("optional", "1.0.0", &[])];
    p[0].optional.push(Requirement::parse("optional").unwrap());
    p[0].build.push(Requirement::parse("compiler").unwrap());
    c.check(
        resolver::solve(&p, 0, &[]).unwrap() == [0],
        "resolver: optional/build are not automatic runtime edges",
    );
    p[0].with_optional = true;
    c.check(
        resolver::solve(&p, 0, &[]).unwrap() == [0, 1],
        "resolver: selected optional dependencies become graph edges",
    );
    let p = vec![
        pkg("app", "1.0.0", &["b", "c"]),
        pkg("b", "1.0.0", &["leaf"]),
        pkg("c", "1.0.0", &["leaf"]),
        pkg("leaf", "1.0.0", &[]),
    ];
    let graph = resolver::graph(&p).unwrap();
    c.check(
        graph.closure(0, false) == [1, 2, 3],
        "resolver: diamond graph closure deduplicates",
    );
    c.check(
        graph.closure(3, true) == [0, 1, 2],
        "resolver: reverse graph closure complete",
    );
    c.check(
        graph.reachable(&[1]) == [false, true, false, true],
        "resolver: autoremove reachability includes protected root dependencies",
    );
    let mut p = vec![
        pkg("a", "1.0.0", &["cap"]),
        pkg("b", "1.0.0", &["a"]),
        pkg("c", "1.0.0", &[]),
    ];
    for i in [1, 2] {
        p[i].provides.push(resolver::Capability {
            name: "cap".to_string(),
            version: Version::parse("1.0.0").unwrap(),
        });
    }
    c.check(
        resolver::graph(&p)
            .unwrap()
            .edges
            .iter()
            .any(|e| e.from == 0 && e.to == 2),
        "resolver: cycle avoided with alternate virtual provider",
    );
    let mut self_provider = pkg("root", "1.0.0", &["cap"]);
    self_provider.provides.push(resolver::Capability {
        name: "cap".to_string(),
        version: Version::parse("1.0.0").unwrap(),
    });
    let mut alternative = pkg("external", "1.0.0", &[]);
    alternative.provides = self_provider.provides.clone();
    c.check(
        resolver::solve(&[self_provider, alternative], 0, &[]).ok() == Some(vec![0, 1]),
        "resolver: add an alternative to cyclic self-provided capability",
    );
    let meta="[package]\nname='app'\nversion='1.0.0'\nprovides=['cap@2.0.0']\nconflicts=['bad@<2.0.0']\n[dependencies]\nruntime=['lib@^1.0.0']\nbuild=['cc']\noptional=['extra']\n";
    c.check(
        Package::parse(meta, true).is_ok(),
        "resolver: all metadata arrays parsed",
    );
    for bad in ["cap", "cap@*", "cap@>=1.0.0", "cap@1.0.0','cap@2.0.0"] {
        c.check(
            Package::parse(&meta.replace("cap@2.0.0", bad), false).is_err(),
            "resolver: invalid or duplicate provides refused",
        );
    }
    // Independent exhaustive oracle: every combination of two lib versions and
    // two consumer constraints. Direct comparisons implement the oracle; no
    // VersionReq or graph code is reused to calculate the expected result.
    for a in 1..=3 {
        for b in 1..=3 {
            for mask in 0..4 {
                let mut p = vec![
                    pkg("app", "1.0.0", &[&format!("lib@>={}.0.0", a), "consumer"]),
                    pkg("consumer", "1.0.0", &[&format!("lib@<={}.0.0", b)]),
                ];
                for v in 1..=2 {
                    if mask & (1 << (v - 1)) != 0 {
                        p.push(pkg("lib", &format!("{}.0.0", v), &[]));
                    }
                }
                // Several versions may coexist (D-090): each constraint needs
                // its own matching version, not one version matching both.
                let present = |v: i32| mask & (1 << (v - 1)) != 0;
                let expected = (1..=2).any(|v| present(v) && v >= a)
                    && (1..=2).any(|v| present(v) && v <= b);
                c.check(
                    resolver::solve(&p, 0, &[]).is_ok() == expected,
                    "resolver: exhaustive constraint oracle",
                );
            }
        }
    }
    c.check(
        resolver::solve(&[], 0, &[]).is_err(),
        "resolver: invalid root refused",
    );
}
