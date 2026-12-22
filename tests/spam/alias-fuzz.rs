//! Stage 8 #7 alias trees (D-090 as amended 2026-12-06): generated package sets
//! with dependencies and several versions, planned by `aliases::layout` and
//! compared with a separately written brute-force oracle: the closure of every
//! exact alias, the paths its tree contains with their owners, where every link
//! resolves, and which alias is refused for which reason.
use super::Rng;
use alloc::{
    collections::{BTreeMap, BTreeSet},
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    aliases,
    database::{Database, File, Reason, Record, Selection},
    fs::Error,
    resolver::{self, Package, Requirement},
    version::Version,
};

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Kind {
    Dir(u32),
    File,
    Link(&'static str),
}
/// Paths a generated package may provide (parents are added as 0755 directories).
const POOL: [(&str, Kind); 12] = [
    ("a", Kind::Dir(0o755)),
    ("a", Kind::Dir(0o700)),
    ("a/c", Kind::Dir(0o755)),
    ("a/f", Kind::File),
    ("b/g", Kind::File),
    ("h", Kind::File),
    ("x", Kind::File),
    ("x/y", Kind::File),
    ("a/c/k", Kind::File),
    ("l", Kind::Link("")),
    ("a/l", Kind::Link("")),
    ("b/m", Kind::Link("")),
];
const TARGETS: [&str; 13] = [
    "h", "a/f", "../h", "a", "b/g", "a/../h", "l", "a/l", "zz", "c/../f", ".", "f/x", "../b/m",
];
/// A dependency: name rank, then one of any, `>=v`, `<v`, `=v`.
#[derive(Clone, Copy)]
struct Dep(usize, u8, u64);
impl Dep {
    fn matches(&self, v: u64) -> bool {
        match self.1 {
            0 => true,
            1 => v >= self.2,
            2 => v < self.2,
            _ => v == self.2,
        }
    }
    fn text(&self) -> String {
        let name = format!("n{}", self.0);
        match self.1 {
            0 => name,
            1 => format!("{}@>={}.0.0", name, self.2),
            2 => format!("{}@<{}.0.0", name, self.2),
            _ => format!("{}@={}.0.0", name, self.2),
        }
    }
}
/// One generated record: name rank, version number, dependencies, entries.
struct Gen {
    name: usize,
    version: u64,
    deps: Vec<Dep>,
    files: BTreeMap<String, Kind>,
}
impl Gen {
    fn identity(&self) -> String {
        format!("n{}@{}.0.0", self.name, self.version)
    }
}

fn generate(rng: &mut Rng) -> Vec<Gen> {
    let names = 1 + rng.below(4);
    let mut out = Vec::new();
    for name in 0..names {
        let mut versions: Vec<u64> = (1..=3).filter(|_| rng.chance(50)).collect();
        if versions.is_empty() {
            versions.push(1 + rng.below(3) as u64);
        }
        for version in versions {
            let mut deps = Vec::new();
            for lower in 0..name {
                if rng.chance(50) {
                    deps.push(Dep(lower, rng.below(4) as u8, 1 + rng.below(3) as u64));
                }
            }
            let mut files: BTreeMap<String, Kind> = BTreeMap::new();
            for _ in 0..1 + rng.below(3) {
                let (path, kind) = *rng.pick(&POOL);
                let kind = match kind {
                    Kind::Link(_) => Kind::Link(rng.pick(&TARGETS)),
                    k => k,
                };
                // Keep each package internally consistent: one kind per path, and
                // every parent a directory.
                let mut parents = Vec::new();
                let mut at = path;
                while let Some((parent, _)) = at.rsplit_once('/') {
                    parents.push(parent);
                    at = parent;
                }
                if files.contains_key(path)
                    || parents.iter().any(|p| matches!(files.get(*p), Some(k) if !matches!(k, Kind::Dir(_))))
                    || (!matches!(kind, Kind::Dir(_)) && files.keys().any(|f| f.starts_with(&format!("{}/", path))))
                {
                    continue;
                }
                for p in parents {
                    files.entry(p.to_string()).or_insert(Kind::Dir(0o755));
                }
                files.insert(path.to_string(), kind);
            }
            out.push(Gen { name, version, deps, files });
        }
    }
    out
}

fn record(g: &Gen) -> Record {
    Record {
        name: format!("n{}", g.name),
        version: format!("{}.0.0", g.version),
        archive: format!("{:064x}", g.name * 10 + g.version as usize),
        key: "0".repeat(64),
        reason: Reason::Explicit,
        protected: false,
        with_optional: false,
        files: g
            .files
            .iter()
            .map(|(path, kind)| {
                let (kind, mode, target) = match kind {
                    Kind::Dir(mode) => ("directory", *mode, ""),
                    Kind::File => ("file", 0o644, ""),
                    Kind::Link(t) => ("symlink", 0o777, *t),
                };
                File {
                    path: path.clone(),
                    kind: kind.to_string(),
                    mode,
                    size: target.len(),
                    hash: "0".repeat(64),
                    target: target.to_string(),
                }
            })
            .collect(),
        repository: None,
    }
}

/// Oracle verdict for one alias.
#[derive(Debug, PartialEq, Eq)]
enum Verdict {
    Ok(BTreeMap<String, (usize, Kind)>),
    Path(String),
    Parent,
    Links,
    Dangling(String),
}

/// Resolve the link at `path` inside `tree`, recursively: Err for an escape, a
/// loop (more than 40 links followed) or a file used as a directory; Ok(final
/// path, all components existed).
fn resolve(
    tree: &BTreeMap<String, (usize, Kind)>,
    base: Vec<String>,
    target: &str,
    rest: &[String],
    hops: &mut usize,
) -> Result<(Vec<String>, bool), ()> {
    let mut comps: Vec<String> = target.split('/').map(ToString::to_string).collect();
    comps.extend_from_slice(rest);
    let mut at = base;
    let mut found = true;
    for (n, part) in comps.iter().enumerate() {
        match part.as_str() {
            "." => {}
            ".." => {
                at.pop().ok_or(())?;
            }
            name => {
                at.push(name.to_string());
                match tree.get(&at.join("/")) {
                    Some((_, Kind::Link(t))) => {
                        *hops += 1;
                        if *hops > 40 {
                            return Err(());
                        }
                        at.pop();
                        let (end, ok) = resolve(tree, at, t, &comps[n + 1..], hops)?;
                        return Ok((end, found && ok));
                    }
                    Some((_, Kind::File)) if n + 1 < comps.len() => return Err(()),
                    Some(_) => {}
                    None => found = false,
                }
            }
        }
    }
    Ok((at, found))
}

fn oracle(set: &[Gen], members: &[usize]) -> Verdict {
    let mut tree: BTreeMap<String, (usize, Kind)> = BTreeMap::new();
    for &m in members {
        for (path, &kind) in &set[m].files {
            match tree.get(path) {
                Some(&(_, Kind::Dir(a))) if kind == Kind::Dir(a) => {}
                Some(_) => return Verdict::Path(path.clone()),
                None => {
                    tree.insert(path.clone(), (m, kind));
                }
            }
        }
    }
    for path in tree.keys() {
        if let Some((parent, _)) = path.rsplit_once('/') {
            if !matches!(tree.get(parent), Some((_, Kind::Dir(_)))) {
                return Verdict::Parent;
            }
        }
    }
    Verdict::Ok(tree)
}
/// The link verdict of a merged tree that passed the path checks.
fn links(tree: BTreeMap<String, (usize, Kind)>) -> Verdict {
    let mut dangling = None;
    for (path, (_, kind)) in &tree {
        if let Kind::Link(t) = kind {
            let base: Vec<String> = match path.rsplit_once('/') {
                Some((parent, _)) => parent.split('/').map(ToString::to_string).collect(),
                None => Vec::new(),
            };
            match resolve(&tree, base, t, &[], &mut 0) {
                Err(()) => return Verdict::Links,
                Ok((_, false)) if dangling.is_none() => dangling = Some(path.clone()),
                Ok(_) => {}
            }
        }
    }
    match dangling {
        Some(path) => Verdict::Dangling(path),
        None => Verdict::Ok(tree),
    }
}

pub(super) fn run(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let set = generate(rng);
        // Oracle edges: each dependency uses the newest installed matching version.
        let mut edges: Vec<Vec<usize>> = Vec::new();
        let mut satisfiable = true;
        for g in &set {
            let mut out = Vec::new();
            for d in &g.deps {
                match (0..set.len())
                    .filter(|&j| set[j].name == d.0 && d.matches(set[j].version))
                    .max_by_key(|&j| set[j].version)
                {
                    Some(j) => out.push(j),
                    None => satisfiable = false,
                }
            }
            edges.push(out);
        }
        let db = Database {
            strict: Default::default(),
            id: String::new(),
            packages: set.iter().map(record).collect(),
            selections: {
                let mut s: Vec<Selection> = Vec::new();
                for g in &set {
                    if !s.iter().any(|x| x.name == format!("n{}", g.name)) {
                        s.push(Selection {
                            name: format!("n{}", g.name),
                            default: format!("{}.0.0", g.version),
                            pinned: false,
                        });
                    }
                }
                s
            },
        };
        let packages: Vec<Package> = set
            .iter()
            .map(|g| {
                Package {
                    name: format!("n{}", g.name),
                    version: Version::parse(&format!("{}.0.0", g.version)).unwrap(),
                    runtime: g.deps.iter().map(|d| Requirement::parse(&d.text()).unwrap()).collect(),
                    build: Vec::new(),
                    optional: Vec::new(),
                    provides: Vec::new(),
                    conflicts: Vec::new(),
                    with_optional: false,
                }
            })
            .collect();
        let graph = match resolver::graph(&packages) {
            Ok(graph) => graph,
            Err(_) if !satisfiable => continue,
            Err(e) => return Err(format!("alias trees {}: graph refused a satisfiable set: {:?}", i, e)),
        };
        if !satisfiable {
            return Err(format!("alias trees {}: graph accepted an unsatisfiable set", i));
        }
        // Brute-force closure: repeat until no edge adds a member.
        let closure = |start: usize| {
            let mut seen = vec![false; set.len()];
            seen[start] = true;
            loop {
                let mut grew = false;
                for (from, to) in edges.iter().enumerate() {
                    for &t in to {
                        if seen[from] && !seen[t] {
                            seen[t] = true;
                            grew = true;
                        }
                    }
                }
                if !grew {
                    break;
                }
            }
            (0..set.len()).filter(|&j| seen[j]).collect::<Vec<_>>()
        };
        // Paths of every alias first (in record order), then every link graph.
        let mut expected = Vec::new();
        for start in 0..set.len() {
            let members = closure(start);
            let verdict = oracle(&set, &members);
            let failed = !matches!(verdict, Verdict::Ok(_));
            expected.push((start, members, verdict));
            if failed {
                break;
            }
        }
        if expected.iter().all(|(_, _, v)| matches!(v, Verdict::Ok(_))) {
            let mut checked = Vec::new();
            for (start, members, verdict) in expected {
                let Verdict::Ok(tree) = verdict else { unreachable!() };
                let verdict = links(tree);
                let failed = !matches!(verdict, Verdict::Ok(_));
                checked.push((start, members, verdict));
                if failed {
                    break;
                }
            }
            expected = checked;
        }
        let result = aliases::layout(&db, &graph);
        let (start, _, last) = expected.last().ok_or("empty set")?;
        match (&result, last) {
            (Ok(layout), Verdict::Ok(_)) => {
                *accepted += 1;
                if layout.trees.len() != set.len() {
                    return Err(format!("alias trees {}: tree count", i));
                }
                for (start, members, verdict) in &expected {
                    let Verdict::Ok(tree) = verdict else { unreachable!() };
                    let actual = &layout.trees[&set[*start].identity()];
                    if actual.members != *members {
                        return Err(format!("alias trees {}: closure of {}", i, set[*start].identity()));
                    }
                    let got: BTreeSet<(String, String)> = actual
                        .files
                        .iter()
                        .map(|(p, (r, _))| (p.to_string(), r.identity()))
                        .collect();
                    let want: BTreeSet<(String, String)> = tree
                        .iter()
                        .map(|(p, (m, _))| (p.clone(), set[*m].identity()))
                        .collect();
                    if got != want {
                        return Err(format!("alias trees {}: contents of {}: {:?} != {:?}", i, set[*start].identity(), got, want));
                    }
                    // Every link resolves to an entry of the tree (or its root).
                    for (path, (_, kind)) in tree {
                        if let Kind::Link(t) = kind {
                            let base: Vec<String> = match path.rsplit_once('/') {
                                Some((parent, _)) => parent.split('/').map(ToString::to_string).collect(),
                                None => Vec::new(),
                            };
                            let (end, ok) = resolve(tree, base, t, &[], &mut 0).map_err(|_| "resolve")?;
                            let end = end.join("/");
                            if !ok || !(end.is_empty() || actual.files.contains_key(end.as_str())) {
                                return Err(format!("alias trees {}: {} does not resolve", i, path));
                            }
                        }
                    }
                }
                for exact in layout.links.values() {
                    if !layout.trees.contains_key(exact) {
                        return Err(format!("alias trees {}: partial link to {}", i, exact));
                    }
                }
            }
            (Err(Error::Conflict(message)), verdict) if !matches!(verdict, Verdict::Ok(_)) => {
                let alias = set[*start].identity();
                let ok = message.starts_with(&format!("aliases/{}", alias))
                    && match verdict {
                        Verdict::Path(path) => {
                            message.starts_with(&format!("aliases/{}/{}:", alias, path))
                                && message.contains("provided differently")
                        }
                        Verdict::Parent => message.contains("below a non-directory"),
                        Verdict::Links => message.contains("unsafe link graph"),
                        Verdict::Dangling(path) => {
                            message.starts_with(&format!("aliases/{}/{}:", alias, path))
                                && message.contains("does not resolve")
                        }
                        Verdict::Ok(_) => false,
                    };
                if !ok {
                    return Err(format!("alias trees {}: refusal {:?} != {:?}", i, message, verdict));
                }
            }
            (result, verdict) => {
                return Err(format!(
                    "alias trees {}: layout {:?} != oracle {:?}",
                    i,
                    result.as_ref().map(|l| l.entries),
                    verdict
                ))
            }
        }
    }
    Ok(())
}
