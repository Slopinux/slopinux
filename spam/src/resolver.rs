//! Bounded dependency solving and authenticated-metadata graph reconstruction.
//! No I/O and no catalogue discovery: callers supply candidates for one profile.
use crate::{
    database,
    fs::{Error, Result},
    toml,
    version::{Version, VersionReq},
};
use alloc::{
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};

pub const MAX_EDGES: usize = 4096;
pub const MAX_CANDIDATES: usize = 512;
const MAX_STEPS: usize = 100_000;

#[derive(Clone, Debug)]
pub struct Requirement {
    pub name: String,
    pub constraint: VersionReq,
}
impl Requirement {
    pub fn parse(text: &str) -> Result<Self> {
        if text.len() > 1024 {
            return Err(Error::Invalid("dependency too long"));
        }
        let (name, constraint) = text.split_once('@').unwrap_or((text, "*"));
        if !database::identifier(name) {
            return Err(Error::Dependency(format!(
                "invalid dependency name: {}",
                text
            )));
        }
        Ok(Self {
            name: name.to_string(),
            constraint: VersionReq::parse(constraint)
                .map_err(|e| Error::Dependency(format!("invalid constraint {}: {}", text, e)))?,
        })
    }
    pub fn text(&self) -> String {
        format!("{}@{}", self.name, self.constraint.as_str())
    }
}
#[derive(Clone, Debug)]
pub struct Capability {
    pub name: String,
    pub version: Version,
}
#[derive(Clone, Debug)]
pub struct Package {
    pub name: String,
    pub version: Version,
    pub runtime: Vec<Requirement>,
    pub build: Vec<Requirement>,
    pub optional: Vec<Requirement>,
    pub provides: Vec<Capability>,
    pub conflicts: Vec<Requirement>,
    pub with_optional: bool,
}
fn strings<'a>(table: &'a toml::Value, key: &str) -> Result<Vec<&'a str>> {
    match table.get(key) {
        None => Ok(Vec::new()),
        Some(value) => {
            let list = value
                .as_array()
                .ok_or(Error::Invalid("dependency metadata must be arrays"))?;
            if list.len() > MAX_EDGES {
                return Err(Error::Invalid("dependency metadata limit"));
            }
            list.iter()
                .map(|v| {
                    v.as_str()
                        .ok_or(Error::Invalid("dependency metadata must contain strings"))
                })
                .collect()
        }
    }
}
impl Package {
    pub fn parse(text: &str, with_optional: bool) -> Result<Self> {
        let meta =
            toml::parse(text.as_bytes()).map_err(|_| Error::Invalid("dependency metadata TOML"))?;
        let p = meta
            .get("package")
            .ok_or(Error::Invalid("package metadata"))?;
        let name = p
            .get("name")
            .and_then(toml::Value::as_str)
            .ok_or(Error::Invalid("package name"))?;
        if !database::identifier(name) {
            return Err(Error::Invalid("package name"));
        }
        let version = Version::parse(
            p.get("version")
                .and_then(toml::Value::as_str)
                .ok_or(Error::Invalid("package version"))?,
        )
        .map_err(|_| Error::Invalid("package version"))?;
        let deps = meta
            .get("dependencies")
            .filter(|v| v.as_table().is_some())
            .ok_or(Error::Invalid("dependencies metadata"))?;
        let requirements = |key| -> Result<Vec<Requirement>> {
            if deps.get(key).is_none() {
                return Err(Error::Invalid("missing dependency array"));
            }
            strings(deps, key)?
                .iter()
                .map(|s| Requirement::parse(s))
                .collect()
        };
        let runtime = requirements("runtime")?;
        let build = requirements("build")?;
        let optional = requirements("optional")?;
        let conflicts = strings(p, "conflicts")?
            .iter()
            .map(|s| Requirement::parse(s))
            .collect::<Result<Vec<_>>>()?;
        let mut provides: Vec<Capability> = Vec::new();
        for s in strings(p, "provides")? {
            let (name, version) = s
                .split_once('@')
                .ok_or(Error::Invalid("provides requires capability@VERSION"))?;
            if !database::identifier(name) || provides.iter().any(|p| p.name == name) {
                return Err(Error::Invalid("invalid or duplicate provided capability"));
            }
            provides.push(Capability {
                name: name.to_string(),
                version: Version::parse(version)
                    .map_err(|_| Error::Invalid("provided capability version"))?,
            });
        }
        if runtime.len() + build.len() + optional.len() + conflicts.len() + provides.len()
            > MAX_EDGES
        {
            return Err(Error::Invalid("dependency metadata limit"));
        }
        Ok(Self {
            name: name.to_string(),
            version,
            runtime,
            build,
            optional,
            provides,
            conflicts,
            with_optional,
        })
    }
    pub fn requirements(&self) -> impl Iterator<Item = &Requirement> {
        self.runtime
            .iter()
            .chain(self.optional.iter().filter(|_| self.with_optional))
    }
    pub fn satisfies(&self, req: &Requirement) -> bool {
        (self.name == req.name && req.constraint.matches(&self.version))
            || self
                .provides
                .iter()
                .any(|p| p.name == req.name && req.constraint.matches(&p.version))
    }
}
fn bounded(packages: &[Package]) -> Result<()> {
    if packages.len() > MAX_CANDIDATES
        || packages
            .iter()
            .map(|p| {
                p.runtime.len()
                    + p.optional.len()
                    + p.build.len()
                    + p.provides.len()
                    + p.conflicts.len()
            })
            .sum::<usize>()
            > MAX_EDGES
    {
        Err(Error::Invalid("dependency catalogue limit"))
    } else {
        Ok(())
    }
}
fn tick(steps: &mut usize) -> Result<()> {
    *steps += 1;
    if *steps > MAX_STEPS {
        Err(Error::Dependency(
            "dependency search limit exceeded".to_string(),
        ))
    } else {
        Ok(())
    }
}
fn conflicts(packages: &[Package], selected: &[usize]) -> Option<String> {
    for (n, &a) in selected.iter().enumerate() {
        for &b in &selected[n + 1..] {
            if packages[a].name == packages[b].name
                || packages[a]
                    .conflicts
                    .iter()
                    .any(|r| packages[b].satisfies(r))
                || packages[b]
                    .conflicts
                    .iter()
                    .any(|r| packages[a].satisfies(r))
            {
                return Some(format!(
                    "conflicting packages: {} and {}",
                    packages[a].name, packages[b].name
                ));
            }
        }
    }
    None
}
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Edge {
    pub from: usize,
    pub to: usize,
    pub requirement: String,
}
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Graph {
    pub edges: Vec<Edge>,
    pub count: usize,
}
impl Graph {
    /// A complete transitive closure, excluding the starting node itself.
    pub fn closure(&self, start: usize, reverse: bool) -> Vec<usize> {
        let mut seen = vec![false; self.count];
        let mut pending = vec![start];
        seen[start] = true;
        while let Some(node) = pending.pop() {
            for e in &self.edges {
                let (from, to) = if reverse {
                    (e.to, e.from)
                } else {
                    (e.from, e.to)
                };
                if from == node && !seen[to] {
                    seen[to] = true;
                    pending.push(to);
                }
            }
        }
        (0..self.count).filter(|&i| i != start && seen[i]).collect()
    }
    pub fn reachable(&self, roots: &[usize]) -> Vec<bool> {
        let mut seen = vec![false; self.count];
        for &root in roots {
            seen[root] = true;
            for i in self.closure(root, false) {
                seen[i] = true;
            }
        }
        seen
    }
}
fn would_cycle(edges: &[Edge], from: usize, to: usize, count: usize) -> bool {
    if from == to {
        return true;
    }
    let mut seen = vec![false; count];
    let mut pending = vec![to];
    seen[to] = true;
    while let Some(node) = pending.pop() {
        for e in edges {
            if e.from == node {
                if e.to == from {
                    return true;
                }
                if !seen[e.to] {
                    seen[e.to] = true;
                    pending.push(e.to);
                }
            }
        }
    }
    false
}
/// Select a deterministic acyclic provider for every requirement. Backtracking
/// can choose another virtual provider when the first one would create a cycle.
pub fn graph(packages: &[Package]) -> Result<Graph> {
    graph_with_budget(packages, &mut 0)
}
fn graph_with_budget(packages: &[Package], steps: &mut usize) -> Result<Graph> {
    bounded(packages)?;
    if packages.len() > database::MAX_PACKAGES {
        return Err(Error::Invalid("package limit"));
    }
    let selected: Vec<_> = (0..packages.len()).collect();
    if let Some(message) = conflicts(packages, &selected) {
        return Err(Error::Dependency(message));
    }
    let mut tasks: Vec<(usize, &Requirement, Vec<usize>)> = Vec::new();
    for (from, p) in packages.iter().enumerate() {
        for r in p.requirements() {
            let mut providers: Vec<_> = packages
                .iter()
                .enumerate()
                .filter(|(_, p)| p.satisfies(r))
                .map(|(i, _)| i)
                .collect();
            providers.sort_by(|&a, &b| {
                (packages[a].name != r.name, &packages[a].name)
                    .cmp(&(packages[b].name != r.name, &packages[b].name))
            });
            if providers.is_empty() {
                return Err(Error::Dependency(format!(
                    "{} requires {}",
                    p.name,
                    r.text()
                )));
            }
            tasks.push((from, r, providers));
        }
    }
    let mut edges = Vec::new();
    let mut choices = vec![0; tasks.len()];
    let mut at = 0;
    while at < tasks.len() {
        tick(steps)?;
        let (from, req, providers) = &tasks[at];
        if choices[at] == providers.len() {
            choices[at] = 0;
            if at == 0 {
                return Err(Error::Dependency(
                    "circular dependencies (no acyclic provider graph)".to_string(),
                ));
            }
            at -= 1;
            edges.pop();
            continue;
        }
        let to = providers[choices[at]];
        choices[at] += 1;
        if !would_cycle(&edges, *from, to, packages.len()) {
            edges.push(Edge {
                from: *from,
                to,
                requirement: req.text(),
            });
            at += 1;
        }
    }
    Ok(Graph {
        edges,
        count: packages.len(),
    })
}
/// Candidate order is a caller policy: installed first, then descending Version,
/// name and archive digest. Root is the exact explicitly requested archive; keep
/// names are installed names that must survive this transaction.
pub fn solve(packages: &[Package], root: usize, keep: &[String]) -> Result<Vec<usize>> {
    bounded(packages)?;
    if keep.len() > database::MAX_PACKAGES || keep.iter().any(|name| !database::identifier(name)) {
        return Err(Error::Invalid("retained package names"));
    }
    if root >= packages.len() {
        return Err(Error::Invalid("resolver root"));
    }
    let mut selected = vec![root];
    let mut steps = 0;
    let mut last = String::new();
    if search(packages, keep, &mut selected, &mut steps, &mut last)? {
        Ok(selected)
    } else {
        Err(Error::Dependency(if last.is_empty() {
            "unsatisfiable dependencies".to_string()
        } else {
            last
        }))
    }
}
fn search(
    packages: &[Package],
    keep: &[String],
    selected: &mut Vec<usize>,
    steps: &mut usize,
    last: &mut String,
) -> Result<bool> {
    tick(steps)?;
    if let Some(message) = conflicts(packages, selected) {
        *last = message;
        return Ok(false);
    }
    let missing_name = keep
        .iter()
        .find(|name| !selected.iter().any(|&i| packages[i].name == **name));
    let missing_req = selected.iter().find_map(|&i| {
        packages[i]
            .requirements()
            .find(|r| !selected.iter().any(|&j| packages[j].satisfies(r)))
            .map(|r| (i, r))
    });
    if missing_name.is_none() && missing_req.is_none() {
        let active: Vec<_> = selected.iter().map(|&i| packages[i].clone()).collect();
        match graph_with_budget(&active, steps) {
            Ok(_) => return Ok(true),
            Err(Error::Dependency(message)) => *last = message,
            Err(e) => return Err(e),
        }
        // A selected virtual provider may form a cycle even though all version
        // constraints match. Another supplied provider can break that cycle.
        if selected.len() < database::MAX_PACKAGES {
            for i in 0..packages.len() {
                tick(steps)?;
                if !selected
                    .iter()
                    .any(|&j| packages[j].name == packages[i].name)
                    && selected
                        .iter()
                        .any(|&j| packages[j].requirements().any(|r| packages[i].satisfies(r)))
                {
                    selected.push(i);
                    if search(packages, keep, selected, steps, last)? {
                        return Ok(true);
                    }
                    selected.pop();
                }
            }
        }
        return Ok(false);
    }
    if selected.len() >= database::MAX_PACKAGES {
        *last = "package limit".to_string();
        return Ok(false);
    }
    if let Some((from, r)) = missing_req {
        *last = format!(
            "{} requires {} (no compatible candidate)",
            packages[from].name,
            r.text()
        );
    }
    // Resolve retained names first, so replacements can backtrack if a later
    // incoming constraint makes the preferred installed version unsuitable.
    for i in 0..packages.len() {
        tick(steps)?;
        let matches = if let Some(name) = missing_name {
            packages[i].name == *name
        } else {
            packages[i].satisfies(missing_req.unwrap().1)
        };
        if matches
            && !selected
                .iter()
                .any(|&j| packages[j].name == packages[i].name)
        {
            selected.push(i);
            if search(packages, keep, selected, steps, last)? {
                return Ok(true);
            }
            selected.pop();
        }
    }
    Ok(false)
}
