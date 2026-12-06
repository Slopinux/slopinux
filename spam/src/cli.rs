//! The Stage 8 core command interface. Filesystem policy and transactions are in
//! store.rs; this module handles byte arguments, plans, output and exit statuses.
use crate::{
    database::{self, Database, Reason, Record},
    fs::{self, Error, Result},
    json::{self, Json},
    package,
    store::{Hook, Store},
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::{errln, outln};
const HELP:&str="usage: spam COMMAND [ARG] [--root DIR] [--key FILE] [--json] [--dry-run]\ncommands: install FILE.slpkg, remove NAME, list, info NAME, owns PATH, files NAME,\n          verify NAME, check, mark-explicit NAME, mark-dependency NAME,\n          protect NAME, unprotect NAME\nLocal install requires --key FILE (raw 32-byte or lowercase hex Ed25519 public key).\nDefault state: $HOME/.local/share/spam; active files: STATE/current/tree/.\nCore currently supports one active version and the default user profile.\n--user, --profile default, --yes and --verbose are also accepted.\nLocal candidates: --with FILE.slpkg (repeatable); --with-optional enables optional dependencies.\nDependency commands: deps NAME, rdeps NAME, graph NAME, autoremove.";
struct Options {
    command: String,
    argument: Option<String>,
    root: Option<String>,
    key: Option<String>,
    json: bool,
    dry: bool,
    verbose: bool,
    filter: Option<&'static str>,
    candidates: Vec<String>,
    optional: bool,
}
fn parse<'a>(mut args: impl Iterator<Item = &'a [u8]>) -> core::result::Result<Options, String> {
    let _ = args.next();
    let mut o = Options {
        command: String::new(),
        argument: None,
        root: None,
        key: None,
        json: false,
        dry: false,
        verbose: false,
        filter: None,
        candidates: Vec::new(),
        optional: false,
    };
    let mut positional = false;
    while let Some(raw) = args.next() {
        if raw.len() > 4095 {
            return Err("argument too long".to_string());
        }
        let text = core::str::from_utf8(raw).map_err(|_| "arguments must be UTF-8".to_string())?;
        if !positional && text == "--" {
            positional = true;
            continue;
        }
        if !positional && text.starts_with('-') {
            match text {
                "--root" | "--key" | "--profile" | "--with" => {
                    let value = args
                        .next()
                        .ok_or_else(|| format!("{} requires a value", text))?;
                    if value.len() > 4095 {
                        return Err("argument too long".to_string());
                    }
                    let value = core::str::from_utf8(value)
                        .map_err(|_| "arguments must be UTF-8".to_string())?;
                    if value.starts_with("--") {
                        return Err(format!("{} requires a value before the next option", text));
                    }
                    match text {
                        "--with" => o.candidates.push(value.to_string()),
                        "--root" => {
                            if o.root.replace(value.to_string()).is_some() {
                                return Err("duplicate --root".to_string());
                            }
                        }
                        "--key" => {
                            if o.key.replace(value.to_string()).is_some() {
                                return Err("duplicate --key".to_string());
                            }
                        }
                        _ if value != "default" => {
                            return Err("named profiles are not available yet".to_string())
                        }
                        _ => {}
                    }
                }
                "--with-optional" => o.optional = true,
                "--json" => o.json = true,
                "--dry-run" => o.dry = true,
                "--verbose" => o.verbose = true,
                "--user" | "--yes" => {}
                "--explicit" => {
                    if o.filter.replace("explicit").is_some() {
                        return Err("conflicting list filters".to_string());
                    }
                }
                "--dependencies" => {
                    if o.filter.replace("dependency").is_some() {
                        return Err("conflicting list filters".to_string());
                    }
                }
                "--system" => {
                    return Err(if fs::uid() != 0 {
                        "--system requires root"
                    } else {
                        "system scope is not available yet"
                    }
                    .to_string())
                }
                "--help" => {
                    o.command = "help".to_string();
                    return Ok(o);
                }
                "--version" => {
                    o.command = "version".to_string();
                    return Ok(o);
                }
                _ => return Err(format!("unknown option {}", text)),
            }
        } else if o.command.is_empty() {
            o.command = text.to_string();
        } else if o.argument.replace(text.to_string()).is_some() {
            return Err("too many arguments".to_string());
        }
    }
    let wants = match o.command.as_str() {
        "install" | "remove" | "info" | "owns" | "files" | "verify" | "mark-explicit"
        | "mark-dependency" | "protect" | "unprotect" | "deps" | "rdeps" | "graph" => true,
        "list" | "check" | "autoremove" => false,
        _ => return Err("missing or unknown command".to_string()),
    };
    if wants != o.argument.is_some() {
        return Err("wrong number of arguments".to_string());
    }
    if o.command != "install" && (!o.candidates.is_empty() || o.optional) {
        return Err("--with and --with-optional require install".to_string());
    }
    if o.command != "install" && o.key.is_some() {
        return Err("--key is only valid for local install".to_string());
    }
    if o.command == "install" && o.key.is_none() {
        return Err("local install requires --key FILE".to_string());
    }
    if o.command != "list" && o.filter.is_some() {
        return Err("list filters require list".to_string());
    }
    if o.dry && !is_mutation(&o.command) {
        return Err("--dry-run requires a mutation".to_string());
    }
    Ok(o)
}
/// Validate command syntax without reading files or changing state.
pub fn validate_arguments(args: &[&[u8]]) -> core::result::Result<(), String> {
    if args.len() > 128 {
        return Err("too many arguments".to_string());
    }
    parse(args.iter().copied()).map(|_| ())
}
fn is_mutation(command: &str) -> bool {
    matches!(
        command,
        "install"
            | "remove"
            | "mark-explicit"
            | "mark-dependency"
            | "protect"
            | "unprotect"
            | "autoremove"
    )
}
fn text(s: &str) -> Json {
    Json::String(s.to_string())
}
fn output(o: &Options, value: Json, human: &str) -> Result<()> {
    let result = if o.json {
        outln!("{}", json::to_string(&value))
    } else {
        outln!("{}", human)
    };
    result.map_err(|e| Error::Io(e.0))
}
fn root(o: &Options) -> Result<String> {
    if let Some(path) = &o.root {
        return Ok(path.clone());
    }
    let home = fs::environment("HOME")
        .filter(|p| p.starts_with('/') && p != "/")
        .ok_or(Error::Invalid("set HOME or pass --root DIR"))?;
    Ok(format!("{}/.local/share/spam", home.trim_end_matches('/')))
}
fn trusted_key(path: &str) -> Result<[u8; 32]> {
    let raw = fs::read_external(path, 128, true)?;
    if raw.len() == 32 {
        let mut key = [0; 32];
        key.copy_from_slice(&raw);
        return Ok(key);
    }
    let bytes = raw.strip_suffix(b"\n").unwrap_or(&raw);
    database::unhex32(
        core::str::from_utf8(bytes)
            .map_err(|_| Error::Invalid("public key must be 32 bytes or lowercase hex"))?,
    )
}
fn changes(old: &Database, new: &Database) -> Json {
    let mut changes = Vec::new();
    for p in &new.packages {
        let previous = old.packages.iter().find(|q| q.name == p.name);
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
            ]));
        }
    }
    for p in &old.packages {
        if !new.packages.iter().any(|q| q.name == p.name) {
            changes.push(database::object(&[
                ("action", text("remove")),
                ("name", text(&p.name)),
                ("version", text(&p.version)),
            ]));
        }
    }
    Json::Array(changes)
}
fn show_plan(o: &Options, plan: &Json) -> Result<()> {
    // Machine output stays one JSON document. Human output previews every change
    // before staging/publication and reports a failed output write before mutation.
    if !o.json {
        outln!("plan: {}", json::to_string(plan)).map_err(|e| Error::Io(e.0))?;
    }
    Ok(())
}
fn graph_output(o: &Options, db: &Database, store: Option<&Store>, name: &str) -> Result<()> {
    let start = db
        .packages
        .iter()
        .position(|p| p.name == name)
        .ok_or_else(|| Error::Missing(name.to_string()))?;
    let graph = store.ok_or(Error::Invalid("missing state"))?.graph(db)?;
    if o.command != "graph" {
        let nodes = graph.closure(start, o.command == "rdeps");
        let names: Vec<_> = nodes
            .iter()
            .map(|&i| db.packages[i].name.as_str())
            .collect();
        return output(
            o,
            Json::Array(names.iter().map(|s| text(s)).collect()),
            &names.join("\n"),
        );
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
        ("profile", text("default")),
        ("root", text(name)),
        (
            "nodes",
            Json::Array(nodes.iter().map(|&i| text(&db.packages[i].name)).collect()),
        ),
        (
            "edges",
            Json::Array(
                edges
                    .iter()
                    .map(|e| {
                        database::object(&[
                            ("from", text(&db.packages[e.from].name)),
                            ("to", text(&db.packages[e.to].name)),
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
            .map(|e| format!(
                "  \"{}\" -> \"{}\";",
                db.packages[e.from].name, db.packages[e.to].name
            ))
            .collect::<Vec<_>>()
            .join("\n")
    );
    output(o, value, &human)
}
fn transaction_output(
    o: &Options,
    db: &Database,
    state: &str,
    changed: bool,
    plan: Json,
) -> Result<()> {
    let path = if state.ends_with('/') {
        format!("{}current/tree", state)
    } else {
        format!("{}/current/tree", state)
    };
    let value = database::object(&[
        ("plan", plan),
        ("ok", Json::Bool(true)),
        ("changed", Json::Bool(changed && !o.dry)),
        ("dry_run", Json::Bool(o.dry)),
        ("would_change", Json::Bool(changed)),
        ("generation", text(&db.id)),
        ("path", text(&path)),
    ]);
    let operation = format!("{} {}", o.command, o.argument.as_deref().unwrap_or(""));
    let summary = if o.dry {
        format!("would {}", operation)
    } else if changed {
        format!("{} complete", operation)
    } else {
        "no change".to_string()
    };
    output(o, value, &format!("{}; active files: {}", summary, path))
}
fn execute(o: &Options, hook: Hook) -> Result<()> {
    if o.command == "help" {
        return output(o, text(HELP), HELP);
    }
    if o.command == "version" {
        return output(o, text("spam 0.1.0"), "spam 0.1.0");
    }
    let state = root(o)?;
    let argument = o.argument.as_deref().unwrap_or("");
    if o.command == "install" {
        let key = trusted_key(o.key.as_deref().ok_or(Error::Invalid("missing key"))?)?;
        let mut planned = crate::install::Prepared::prepare(
            &state,
            argument,
            &o.candidates,
            &key,
            o.optional,
            o.dry,
        )?;
        let changed = planned.changed();
        let old = planned
            .store
            .as_ref()
            .map(|s| s.db.clone())
            .unwrap_or_else(Database::empty);
        let plan = changes(&old, &planned.db);
        show_plan(o, &plan)?;
        if !o.dry && changed {
            planned.commit(hook)?;
        }
        return transaction_output(o, &planned.db, &state, changed, plan);
    }
    if is_mutation(&o.command) && o.command != "autoremove" && !database::identifier(argument) {
        return Err(Error::Invalid("invalid package name"));
    }
    let mut store = Store::open(&state, is_mutation(&o.command) && !o.dry)?;
    let db = store
        .as_ref()
        .map(|s| s.db.clone())
        .unwrap_or_else(Database::empty);
    if is_mutation(&o.command) {
        if o.command != "autoremove" && !database::identifier(argument) {
            return Err(Error::Invalid("invalid package name"));
        }
        if o.command == "autoremove" && store.is_none() {
            return transaction_output(o, &db, &state, false, Json::Array(Vec::new()));
        }
        let s = store
            .as_mut()
            .ok_or_else(|| Error::Missing(argument.to_string()))?;
        let planned = match o.command.as_str() {
            "remove" => s.plan_remove(argument)?,
            "autoremove" => s.plan_autoremove()?,
            "mark-explicit" => s.plan_reason(argument, Some(Reason::Explicit), None)?,
            "mark-dependency" => s.plan_reason(argument, Some(Reason::Dependency), None)?,
            "protect" => s.plan_reason(argument, None, Some(true))?,
            "unprotect" => s.plan_reason(argument, None, Some(false))?,
            _ => return Err(Error::Invalid("mutation")),
        };
        let changed = planned.packages != db.packages;
        let plan = changes(&db, &planned);
        show_plan(o, &plan)?;
        if changed && !o.dry {
            s.publish(planned.clone(), hook)?;
        }
        return transaction_output(
            o,
            if o.dry { &planned } else { &s.db },
            &state,
            changed,
            plan,
        );
    }
    match o.command.as_str() {
        "deps" | "rdeps" | "graph" => graph_output(o, &db, store.as_ref(), argument),
        "list" => {
            let selected: Vec<&Record> = db
                .packages
                .iter()
                .filter(|p| o.filter.is_none_or(|reason| p.reason.text() == reason))
                .collect();
            let names = selected
                .iter()
                .map(|p| {
                    database::object(&[
                        ("name", text(&p.name)),
                        ("version", text(&p.version)),
                        ("reason", text(p.reason.text())),
                        ("protected", Json::Bool(p.protected)),
                    ])
                })
                .collect();
            let human = selected
                .iter()
                .map(|p| {
                    format!(
                        "{} {} {}{}",
                        p.name,
                        p.version,
                        p.reason.text(),
                        if p.protected { " protected" } else { "" }
                    )
                })
                .collect::<Vec<_>>()
                .join("\n");
            output(o, Json::Array(names), &human)
        }
        "check" => {
            if let Some(s) = &store {
                s.audit()?;
            }
            output(
                o,
                database::object(&[
                    ("ok", Json::Bool(true)),
                    ("packages", Json::from_u64(db.packages.len() as u64)),
                ]),
                "check: PASS",
            )
        }
        "owns" => {
            let prefix = format!("{}/current/tree/", state.trim_end_matches('/'));
            let path = argument.strip_prefix(&prefix).unwrap_or(argument);
            if !package::valid_path(path) {
                return Err(Error::Invalid(
                    "owns needs a relative package path or an active-tree path",
                ));
            }
            let owners: Vec<&str> = db
                .packages
                .iter()
                .filter(|p| p.files.iter().any(|f| f.path == path))
                .map(|p| p.name.as_str())
                .collect();
            if owners.is_empty() {
                return Err(Error::Missing(path.to_string()));
            }
            output(
                o,
                Json::Array(owners.iter().map(|s| text(s)).collect()),
                &owners.join("\n"),
            )
        }
        "files" | "info" | "verify" => {
            let p = db
                .packages
                .iter()
                .find(|p| p.name == argument)
                .ok_or_else(|| Error::Missing(argument.to_string()))?;
            if o.command == "verify" {
                store
                    .as_ref()
                    .ok_or(Error::Invalid("missing state"))?
                    .verify_package(argument)?;
                return output(
                    o,
                    database::object(&[("ok", Json::Bool(true)), ("name", text(argument))]),
                    &format!("{}: PASS", argument),
                );
            }
            if o.command == "info" {
                return output(
                    o,
                    database::object(&[
                        ("name", text(&p.name)),
                        ("version", text(&p.version)),
                        ("reason", text(p.reason.text())),
                        ("protected", Json::Bool(p.protected)),
                        ("archive", text(&p.archive)),
                        ("files", Json::from_u64(p.files.len() as u64)),
                    ]),
                    &format!(
                        "{} {}\nreason: {}\nprotected: {}\nfiles: {}",
                        p.name,
                        p.version,
                        p.reason.text(),
                        p.protected,
                        p.files.len()
                    ),
                );
            }
            let paths: Vec<String> = p
                .files
                .iter()
                .map(|f| format!("{}/current/tree/{}", state.trim_end_matches('/'), f.path))
                .collect();
            output(
                o,
                Json::Array(paths.iter().map(|s| text(s)).collect()),
                &paths.join("\n"),
            )
        }
        _ => Err(Error::Invalid("command")),
    }
}
fn code(e: &Error) -> &'static str {
    match e {
        Error::Io(_) => "io",
        Error::Invalid(_) => "invalid",
        Error::Dirty(_) => "modified",
        Error::Missing(_) => "not-found",
        Error::Conflict(_) => "conflict",
        Error::Dependency(_) => "dependency",
        Error::Busy => "busy",
        Error::Package(_) => "package",
        Error::CommitUncertain(_) => "commit-uncertain",
    }
}
pub fn run(args: sloplibc::args::Args, hook: Hook) -> i32 {
    let input: Vec<_> = args.take(129).collect();
    let json = input.iter().any(|a| *a == b"--json");
    let parsed = if input.len() > 128 {
        Err("too many arguments".to_string())
    } else {
        parse(input.into_iter())
    };
    let options = match parsed {
        Ok(o) => o,
        Err(message) => {
            if json {
                let _ = errln!(
                    "{}",
                    crate::json::to_string(&database::object(&[(
                        "error",
                        database::object(&[("code", text("usage")), ("message", text(&message))])
                    )]))
                );
            } else {
                let _ = errln!("spam: {}\n{}", message, HELP);
            }
            return 2;
        }
    };
    if options.verbose
        && !options.json
        && errln!(
            "spam: {}{}",
            options.command,
            if options.dry { " (dry run)" } else { "" }
        )
        .is_err()
    {
        return 1;
    }
    match execute(&options, hook) {
        Ok(()) => 0,
        Err(e) => {
            let message=match &e {Error::CommitUncertain(n)=>format!("generation switch may already be committed (errno {}); inspect spam check before retrying",n),Error::Invalid(message)=>(*message).to_string(),
                Error::Missing(name)=>format!("not installed or not owned: {}",name),
                Error::Dependency(message)=>message.clone(),
                Error::Conflict(path)=>format!("file conflict at {}",path),
                Error::Dirty(path)=>format!("modified, missing or unmanaged files: {}; mutation refused",path),
                Error::Busy=>"another spam process holds the state lock".to_string(),
                Error::Package(package::Error::Signature)=>"package signature does not match the supplied trusted key".to_string(),
                _=>format!("{:?}",e)};
            if options.json {
                let _ = errln!(
                    "{}",
                    json::to_string(&database::object(&[(
                        "error",
                        database::object(&[("code", text(code(&e))), ("message", text(&message))])
                    )]))
                );
            } else {
                let _ = errln!("spam: {}", message);
            }
            1
        }
    }
}
