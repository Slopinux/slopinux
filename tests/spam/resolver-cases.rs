//! Resolver tests use specification examples and a small exhaustive oracle.
use super::Checks;
use alloc::{format, string::ToString, vec, vec::Vec};
use spam::{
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
    let p = vec![
        pkg("app", "1.0.0", &["lib@<2.0.0", "other"]),
        pkg("lib", "2.0.0", &[]),
        pkg("lib", "1.0.0", &[]),
        pkg("other", "1.0.0", &["lib@>=2.0.0"]),
    ];
    c.check(
        resolver::solve(&p, 0, &[]).is_err(),
        "resolver: unsatisfiable intersecting constraints",
    );
    let p = vec![
        pkg("app", "1.0.0", &["lib@>=2.0.0"]),
        pkg("lib", "1.0.0", &[]),
        pkg("lib", "2.0.0", &[]),
    ];
    let chosen = resolver::solve(&p, 0, &["lib".to_string()]).unwrap();
    c.check(
        chosen.contains(&2) && !chosen.contains(&1),
        "resolver: retained installed version can backtrack to compatible candidate",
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
                let expected = (1..=2).any(|v| mask & (1 << (v - 1)) != 0 && v >= a && v <= b);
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
