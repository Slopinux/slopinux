//! Read-only command results (Stage 8 #5–#7). Each function returns the JSON
//! value and the human text; cli.rs chooses one and prints it.
use crate::{
    aliases,
    database::{self, Database, Record},
    fs::{Error, Result},
    json::Json,
    scope::Target,
    store::Store,
    versions::{self, Bare, Link, Spec},
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};

pub type Answer = (Json, String);

fn text(s: &str) -> Json {
    Json::String(s.to_string())
}
fn record(db: &Database, p: &Record) -> Json {
    database::object(&[
        ("name", text(&p.name)),
        ("version", text(&p.version)),
        ("reason", text(p.reason.text())),
        ("protected", Json::Bool(p.protected)),
        ("default", Json::Bool(db.is_default(p))),
        ("pinned", Json::Bool(db.is_pinned(p))),
    ])
}
fn line(db: &Database, p: &Record) -> String {
    crate::display::line(&format!(
        "{} {} {}{}{}{}",
        p.name,
        p.version,
        p.reason.text(),
        if p.protected { " protected" } else { "" },
        if db.is_default(p) { " default" } else { "" },
        if db.is_pinned(p) { " pinned" } else { "" }
    ))
}
fn require_installed(db: &Database, name: &str) -> Result<()> {
    if db.selection(name).is_none() {
        return Err(Error::Missing(name.to_string()));
    }
    Ok(())
}

/// `list [NAME]`: every installed version, or one name's versions.
pub fn list(db: &Database, name: Option<&str>, filter: Option<&str>) -> Result<Answer> {
    if let Some(name) = name {
        require_installed(db, name)?;
    }
    let selected: Vec<&Record> = db
        .packages
        .iter()
        .filter(|p| name.is_none_or(|n| p.name == n))
        .filter(|p| filter.is_none_or(|reason| p.reason.text() == reason))
        .collect();
    Ok((
        Json::Array(selected.iter().map(|p| record(db, p)).collect()),
        selected
            .iter()
            .map(|p| line(db, p))
            .collect::<Vec<_>>()
            .join("\n"),
    ))
}

/// `versions NAME`: that name's versions plus its alias table.
pub fn versions(db: &Database, name: &str, target: &Target) -> Result<Answer> {
    require_installed(db, name)?;
    let (rows, human) = list(db, Some(name), None)?;
    let selection = db
        .selection(name)
        .ok_or_else(|| Error::Missing(name.to_string()))?;
    let mut entries = Vec::new();
    let mut lines = Vec::new();
    let prefix = format!("{}@", name);
    for (alias, link) in versions::table(db)? {
        if alias != name && !alias.starts_with(&prefix) {
            continue;
        }
        let (version, shown) = match &link {
            Link::Store(_) => (
                alias[prefix.len()..].to_string(),
                aliases::target(&link, &target.shown_state()),
            ),
            Link::Entry(entry) => (entry[prefix.len()..].to_string(), entry.clone()),
        };
        lines.push(crate::display::line(&format!("{} -> {}", alias, shown)));
        entries.push(database::object(&[
            ("alias", text(&alias)),
            ("version", text(&version)),
            (
                "path",
                text(&format!("{}/current/aliases/{}", target.shown_profile(), alias)),
            ),
        ]));
    }
    Ok((
        database::object(&[
            ("name", text(name)),
            ("default", text(&selection.default)),
            ("pinned", Json::Bool(selection.pinned)),
            ("versions", rows),
            ("aliases", Json::Array(entries)),
        ]),
        format!("{}\naliases:\n{}", human, lines.join("\n")),
    ))
}

/// `current NAME`: the default version.
pub fn current(db: &Database, name: &str, target: &Target) -> Result<Answer> {
    let s = db
        .selection(name)
        .ok_or_else(|| Error::Missing(name.to_string()))?;
    Ok((
        database::object(&[
            ("name", text(name)),
            ("version", text(&s.default)),
            ("pinned", Json::Bool(s.pinned)),
            (
                "path",
                text(&format!("{}/current/aliases/{}", target.shown_profile(), name)),
            ),
        ]),
        crate::display::line(&format!(
            "{}{}",
            versions::identity(name, &s.default),
            if s.pinned { " (pinned)" } else { "" }
        )),
    ))
}

/// `info`, `files` and `verify` for NAME (default version) or NAME@SPEC.
pub fn package(
    command: &str,
    db: &Database,
    store: Option<&Store>,
    spec: &Spec,
    target: &Target,
) -> Result<Answer> {
    let at = versions::find(db, spec, Bare::Default)?;
    let p = &db.packages[at];
    match command {
        "verify" => {
            store
                .ok_or(Error::Invalid("missing state"))?
                .verify_package(at)?;
            Ok((
                database::object(&[
                    ("ok", Json::Bool(true)),
                    ("name", text(&p.name)),
                    ("version", text(&p.version)),
                ]),
                crate::display::line(&format!("{}: PASS", p.identity())),
            ))
        }
        "info" => Ok((
            database::object(&[
                ("name", text(&p.name)),
                ("version", text(&p.version)),
                ("reason", text(p.reason.text())),
                ("protected", Json::Bool(p.protected)),
                ("default", Json::Bool(db.is_default(p))),
                ("pinned", Json::Bool(db.is_pinned(p))),
                ("archive", text(&p.archive)),
                ("files", Json::from_u64(p.files.len() as u64)),
                ("installed", Json::Bool(true)),
                ("repository", p.repository.as_deref().map_or(Json::Null, text)),
            ]),
            format!(
                "{} {}\nreason: {}\nprotected: {}\ndefault: {}\npinned: {}\nfiles: {}\nrepository: {}",
                crate::display::line(&p.name),
                crate::display::line(&p.version),
                crate::display::line(p.reason.text()),
                p.protected,
                db.is_default(p),
                db.is_pinned(p),
                p.files.len(),
                crate::display::line(p.repository.as_deref().unwrap_or("none (installed from a local archive)"))
            ),
        )),
        _ => {
            // A default version's files are in the active tree; any other
            // version is reached only through its exact alias entry.
            let root = if db.is_default(p) {
                format!("{}/current/tree", target.shown_profile())
            } else {
                format!("{}/current/aliases/{}", target.shown_profile(), p.identity())
            };
            let paths: Vec<String> = p
                .files
                .iter()
                .map(|f| format!("{}/{}", root, f.path))
                .collect();
            Ok((
                Json::Array(paths.iter().map(|s| text(s)).collect()),
                paths
                    .iter()
                    .map(|p| crate::display::line(p))
                    .collect::<Vec<_>>()
                    .join("\n"),
            ))
        }
    }
}

/// `deps`, `rdeps` and `graph`: nodes are records, printed as `name@version`.
pub fn graph(
    command: &str,
    db: &Database,
    store: Option<&Store>,
    spec: &Spec,
    profile: &str,
) -> Result<Answer> {
    let start = versions::find(db, spec, Bare::Default)?;
    let graph = store.ok_or(Error::Invalid("missing state"))?.graph(db)?;
    let id = |i: usize| db.packages[i].identity();
    if command != "graph" {
        let nodes: Vec<String> = graph
            .closure(start, command == "rdeps")
            .into_iter()
            .map(id)
            .collect();
        return Ok((
            Json::Array(nodes.iter().map(|s| text(s)).collect()),
            nodes
                .iter()
                .map(|s| crate::display::line(s))
                .collect::<Vec<_>>()
                .join("\n"),
        ));
    }
    let mut nodes = graph.closure(start, false);
    nodes.push(start);
    nodes.sort_unstable();
    let edges: Vec<_> = graph
        .edges
        .iter()
        .filter(|e| nodes.contains(&e.from))
        .collect();
    let value = database::object(&[
        ("profile", text(profile)),
        ("root", text(&id(start))),
        (
            "nodes",
            Json::Array(nodes.iter().map(|&i| text(&id(i))).collect()),
        ),
        (
            "edges",
            Json::Array(
                edges
                    .iter()
                    .map(|e| {
                        database::object(&[
                            ("from", text(&id(e.from))),
                            ("to", text(&id(e.to))),
                            ("requirement", text(&e.requirement)),
                        ])
                    })
                    .collect(),
            ),
        ),
    ]);
    let human = format!(
        "digraph dependencies {{\n{}\n}}",
        edges
            .iter()
            .map(|e| crate::display::line(&format!("  \"{}\" -> \"{}\";", id(e.from), id(e.to))))
            .collect::<Vec<_>>()
            .join("\n")
    );
    Ok((value, human))
}

/// `owns PATH`: the owners of a path in the active tree (default versions).
pub fn owns(db: &Database, argument: &str, target: &Target) -> Result<Answer> {
    // The shown (normalised) active-tree path and the --root text as given.
    let prefixes = [
        format!("{}/current/tree/", target.shown_profile()),
        format!("{}/current/tree/", target.given_profile()),
    ];
    let path = prefixes
        .iter()
        .find_map(|p| argument.strip_prefix(p.as_str()))
        .unwrap_or(argument);
    if !crate::package::valid_path(path) {
        return Err(Error::Invalid(
            "owns needs a relative package path or an active-tree path",
        ));
    }
    let owners: Vec<&str> = db
        .packages
        .iter()
        .filter(|p| db.is_default(p) && p.files.iter().any(|f| f.path == path))
        .map(|p| p.name.as_str())
        .collect();
    if owners.is_empty() {
        return Err(Error::Missing(path.to_string()));
    }
    Ok((
        Json::Array(owners.iter().map(|s| text(s)).collect()),
        owners
            .iter()
            .map(|s| crate::display::line(s))
            .collect::<Vec<_>>()
            .join("\n"),
    ))
}

/// The plan of a mutation: record changes by name@version, then default and
/// pin changes of names that stay installed.
pub fn changes(old: &Database, new: &Database) -> Json {
    let mut changes = Vec::new();
    for p in &new.packages {
        let previous = old.packages.iter().find(|q| q.identity() == p.identity());
        if previous != Some(p) {
            changes.push(database::object(&[
                (
                    "action",
                    text(if previous.is_some() {
                        "replace"
                    } else {
                        "install"
                    }),
                ),
                ("name", text(&p.name)),
                ("version", text(&p.version)),
                ("reason", text(p.reason.text())),
                ("protected", Json::Bool(p.protected)),
                ("default", Json::Bool(new.is_default(p))),
            ]));
        }
    }
    for p in &old.packages {
        if !new.packages.iter().any(|q| q.identity() == p.identity()) {
            changes.push(database::object(&[
                ("action", text("remove")),
                ("name", text(&p.name)),
                ("version", text(&p.version)),
            ]));
        }
    }
    for s in &new.selections {
        if let Some(o) = old.selection(&s.name) {
            if o.default != s.default {
                changes.push(database::object(&[
                    ("action", text("default")),
                    ("name", text(&s.name)),
                    ("from", text(&o.default)),
                    ("to", text(&s.default)),
                ]));
            }
            if o.pinned != s.pinned {
                changes.push(database::object(&[
                    ("action", text(if s.pinned { "pin" } else { "unpin" })),
                    ("name", text(&s.name)),
                    ("version", text(&s.default)),
                ]));
            }
        }
    }
    Json::Array(changes)
}
