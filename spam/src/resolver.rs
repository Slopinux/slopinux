//! Bounded dependency solving and authenticated-metadata graph reconstruction.
//! No I/O and no catalogue discovery: callers supply candidates for one profile.
//! Several versions of one name may be selected together (Stage 8 #7, D-090);
//! a package identity is its name and exact version text.
use crate::{
    database,
    fs::{Error, Result},
    toml,
    version::{Version, VersionReq},
};
use alloc::{
    collections::BTreeSet,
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
        fn list<'a>(table: &'a toml::Value, key: &str) -> Result<Vec<&'a str>> {
            if table.get(key).is_none() {
                return Err(Error::Invalid("missing dependency array"));
            }
            strings(table, key)
        }
        Self::from_lists(
            name,
            version,
            [
                &list(deps, "runtime")?,
                &list(deps, "build")?,
                &list(deps, "optional")?,
                &strings(p, "provides")?,
                &strings(p, "conflicts")?,
            ],
            with_optional,
        )
    }
    /// A package from its name, version and the string arrays `runtime`,
    /// `build`, `optional`, `provides` and `conflicts`, as `parse` reads them
    /// from package metadata. Repository targets entries repeat exactly these
    /// arrays (D-091), so a repository candidate is resolved from its signed
    /// entry before its archive is fetched (D-114).
    pub fn from_lists<S: AsRef<str>>(
        name: &str,
        version: Version,
        [runtime, build, optional, provides_text, conflicts]: [&[S]; 5],
        with_optional: bool,
    ) -> Result<Self> {
        if !database::identifier(name) {
            return Err(Error::Invalid("package name"));
        }
        if [runtime.len(), build.len(), optional.len(), provides_text.len(), conflicts.len()]
            .iter()
            .any(|&n| n > MAX_EDGES)
        {
            return Err(Error::Invalid("dependency metadata limit"));
        }
        let requirements = |items: &[S]| -> Result<Vec<Requirement>> {
            items.iter().map(|s| Requirement::parse(s.as_ref())).collect()
        };
        let runtime = requirements(runtime)?;
        let build = requirements(build)?;
        let optional = requirements(optional)?;
        let conflicts = requirements(conflicts)?;
        let mut provides: Vec<Capability> = Vec::new();
        for s in provides_text {
            let (name, version) = s
                .as_ref()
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
    /// Same name and same exact version text: two archives of one identity.
    pub fn same_identity(&self, other: &Package) -> bool {
        self.name == other.name && self.version.as_str() == other.version.as_str()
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
            if packages[a].same_identity(&packages[b])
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
                    "conflicting packages: {}@{} and {}@{}",
                    packages[a].name, packages[a].version, packages[b].name, packages[b].version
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
/// Whether `package` satisfies `req` under the claimed-name rule (D-114): on
/// a name a repository lists as a package only a package of that very name
/// matches, never another package's `provides`.
pub fn satisfies_claimed(package: &Package, req: &Requirement, claimed: &BTreeSet<String>) -> bool {
    matches_requirement(package, req, claimed.contains(&req.name))
}
fn matches_requirement(package: &Package, req: &Requirement, strict: bool) -> bool {
    if strict {
        package.name == req.name && req.constraint.matches(&package.version)
    } else {
        package.satisfies(req)
    }
}
/// Select a deterministic acyclic provider for every requirement. Backtracking
/// can choose another virtual provider when the first one would create a cycle.
pub fn graph(packages: &[Package]) -> Result<Graph> {
    graph_strict(packages, &BTreeSet::new())
}
/// Apply the strict rule only where removing this particular version can
/// change the choice of provider. Other installed requirements keep their
/// original semantics even if a repository has since claimed the name.
pub fn graph_claimed(packages: &[Package], removed: &Package, claims: &crate::repos::Claims) -> Result<Graph> {
    graph_strict(packages, &after_removal(packages, &BTreeSet::new(), removed, claims))
}
/// Freeze the affected requirements (including constraints), not the live
/// repository list. A later removal re-evaluates only its own affected edges.
pub(crate) fn after_removal(
    packages: &[Package],
    prior: &BTreeSet<String>,
    removed: &Package,
    claims: &crate::repos::Claims,
) -> BTreeSet<String> {
    packages.iter().flat_map(Package::requirements).filter(|r| {
        if removed.satisfies(r) {
            claims.contains(&r.name)
        } else {
            prior.contains(&r.text())
        }
    }).map(Requirement::text).collect()
}
pub(crate) fn graph_strict(packages: &[Package], strict: &BTreeSet<String>) -> Result<Graph> {
    let graph = graph_with_budget(packages, strict, &mut 0)?;
    if !strict.is_empty() {
        let active: BTreeSet<_> = graph.edges.iter().map(|edge| &edge.requirement).collect();
        if !strict.iter().all(|r| active.contains(r)) {
            return Err(Error::Invalid("strict requirement absent from generation"));
        }
    }
    Ok(graph)
}
/// Metadata and generation records must be in the same canonical order.
/// Preserve format 4 when plain reconstruction already gives the same graph.
pub(crate) fn planned_graph(packages: &[Package], strict: &mut BTreeSet<String>) -> Result<Graph> {
    if strict.is_empty() {
        return graph(packages);
    }
    let active: BTreeSet<_> = packages.iter().flat_map(Package::requirements)
        .map(Requirement::text).collect();
    strict.retain(|r| active.contains(r));
    let chosen = graph_strict(packages, strict)?;
    if graph(packages).is_ok_and(|plain| plain == chosen) {
        strict.clear();
    }
    Ok(chosen)
}
fn graph_with_budget(
    packages: &[Package],
    required: &BTreeSet<String>,
    steps: &mut usize,
) -> Result<Graph> {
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
            let strict = !required.is_empty() && required.contains(&r.text());
            let mut providers: Vec<_> = packages
                .iter()
                .enumerate()
                .filter(|(_, p)| matches_requirement(p, r, strict))
                .map(|(i, _)| i)
                .collect();
            // Real names before virtual providers, then by name; among versions
            // of one name the newest first. Independent of default selection.
            providers.sort_by(|&a, &b| {
                (packages[a].name != r.name, &packages[a].name)
                    .cmp(&(packages[b].name != r.name, &packages[b].name))
                    .then_with(|| packages[b].version.cmp(&packages[a].version))
            });
            if providers.is_empty() {
                return Err(Error::Dependency(format!(
                    "{}@{} requires {}",
                    p.name,
                    p.version,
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
/// name and archive digest. Root is the exact explicitly requested archive; `keep`
/// are installed records that stay selected. A requirement is satisfied by any
/// selected matching version; a missing one adds a second version rather than
/// replacing an installed one (D-090).
pub fn solve(packages: &[Package], root: usize, keep: &[usize]) -> Result<Vec<usize>> {
    solve_claimed(packages, root, keep, &BTreeSet::new())
}
/// Which candidates may satisfy a requirement. `claimed` (repository installs,
/// D-114 after the review of PR #124) holds the names a configured repository
/// lists as packages: a requirement of a package that is not a retained
/// installed record on such a name is satisfied only by a package of that very
/// name, never by a capability (`provides`) of another package (D-091
/// decision 7: the first repository that has the name wins entirely). Empty for
/// local installs, which keep the plain rule.
struct Rule<'a> {
    claimed: &'a BTreeSet<String>,
    /// Per candidate index: a retained installed record (`keep`).
    kept: Vec<bool>,
}
impl Rule<'_> {
    fn satisfies(&self, packages: &[Package], from: usize, by: usize, req: &Requirement) -> bool {
        if !self.kept[from] {
            satisfies_claimed(&packages[by], req, self.claimed)
        } else {
            packages[by].satisfies(req)
        }
    }
}
/// `solve` with the claimed-name rule of repository installs (see `Rule`).
pub fn solve_claimed(
    packages: &[Package],
    root: usize,
    keep: &[usize],
    claimed: &BTreeSet<String>,
) -> Result<Vec<usize>> {
    bounded(packages)?;
    if root >= packages.len() {
        return Err(Error::Invalid("resolver root"));
    }
    if keep.len() > database::MAX_PACKAGES || keep.iter().any(|&i| i >= packages.len()) {
        return Err(Error::Invalid("retained packages"));
    }
    let mut selected = vec![root];
    for &i in keep {
        if !selected.contains(&i) {
            selected.push(i);
        }
    }
    if selected.len() > database::MAX_PACKAGES {
        return Err(Error::Invalid("package limit"));
    }
    let mut kept = vec![false; packages.len()];
    for &i in keep {
        kept[i] = true;
    }
    let rule = Rule { claimed, kept };
    let mut steps = 0;
    let mut last = String::new();
    if search(packages, &rule, &mut selected, &mut steps, &mut last)? {
        Ok(selected)
    } else {
        Err(Error::Dependency(if last.is_empty() {
            "unsatisfiable dependencies".to_string()
        } else {
            last
        }))
    }
}
fn chosen(packages: &[Package], selected: &[usize], i: usize) -> bool {
    selected.iter().any(|&j| packages[j].same_identity(&packages[i]))
}
fn search(
    packages: &[Package],
    rule: &Rule,
    selected: &mut Vec<usize>,
    steps: &mut usize,
    last: &mut String,
) -> Result<bool> {
    tick(steps)?;
    if let Some(message) = conflicts(packages, selected) {
        *last = message;
        return Ok(false);
    }
    let missing = selected.iter().find_map(|&i| {
        packages[i]
            .requirements()
            .find(|r| !selected.iter().any(|&j| rule.satisfies(packages, i, j, r)))
            .map(|r| (i, r))
    });
    let Some((from, req)) = missing else {
        let active: Vec<_> = selected.iter().map(|&i| packages[i].clone()).collect();
        match graph_with_budget(&active, &BTreeSet::new(), steps) {
            Ok(_) => return Ok(true),
            Err(Error::Dependency(message)) => *last = message,
            Err(e) => return Err(e),
        }
        // A selected virtual provider may form a cycle even though all version
        // constraints match. Another supplied provider can break that cycle.
        if selected.len() < database::MAX_PACKAGES {
            for i in 0..packages.len() {
                tick(steps)?;
                if !chosen(packages, selected, i)
                    && selected
                        .iter()
                        .any(|&j| packages[j].requirements().any(|r| rule.satisfies(packages, j, i, r)))
                {
                    selected.push(i);
                    if search(packages, rule, selected, steps, last)? {
                        return Ok(true);
                    }
                    selected.pop();
                }
            }
        }
        return Ok(false);
    };
    if selected.len() >= database::MAX_PACKAGES {
        *last = "package limit".to_string();
        return Ok(false);
    }
    *last = format!(
        "{}@{} requires {} (no compatible candidate)",
        packages[from].name,
        packages[from].version,
        req.text()
    );
    for i in 0..packages.len() {
        tick(steps)?;
        if rule.satisfies(packages, from, i, req) && !chosen(packages, selected, i) {
            selected.push(i);
            if search(packages, rule, selected, steps, last)? {
                return Ok(true);
            }
            selected.pop();
        }
    }
    Ok(false)
}
