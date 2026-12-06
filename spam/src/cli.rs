//! The Stage 8 core command interface. Filesystem policy and transactions are in
//! store.rs; this module handles byte arguments, plans, output and exit statuses.
use crate::{
    database::{self, Database, Reason},
    fs::{self, Error, Result},
    install::{Prepared, Request},
    json::{self, Json},
    package, query,
    store::{Access, Hook, Store},
    versions::Spec,
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::{errln, outln};
const HELP:&str="usage: spam COMMAND [ARG] [--root DIR] [--key FILE] [--json] [--dry-run]\ncommands: install FILE.slpkg|NAME[@VERSION], remove NAME[@VERSION], list [NAME],\n          info NAME[@VERSION], owns PATH, files NAME[@VERSION], verify NAME[@VERSION],\n          check, mark-explicit, mark-dependency, protect, unprotect NAME[@VERSION]\nVersions: versions NAME, current NAME, use NAME@VERSION, pin NAME[@VERSION], unpin NAME.\nVERSION is exact or a series (1, 1.2); a bare NAME means the default version.\nAn install argument containing '/' or ending in .slpkg is a local archive.\nLocal archives require --key FILE (raw 32-byte or lowercase hex Ed25519 public key).\nDefault state: $HOME/.local/share/spam; active files: STATE/current/tree/;\nevery version: STATE/current/aliases/NAME@VERSION/. Default user profile only.\n--user, --profile default, --yes and --verbose are also accepted.\nLocal candidates: --with FILE.slpkg (repeatable); --with-optional enables optional dependencies.\nDependency commands: deps NAME[@VERSION], rdeps NAME[@VERSION], graph NAME[@VERSION], autoremove.";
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
    // Some(true): argument required, Some(false): none, None: optional.
    let wants = match o.command.as_str() {
        "install" | "remove" | "info" | "owns" | "files" | "verify" | "mark-explicit"
        | "mark-dependency" | "protect" | "unprotect" | "deps" | "rdeps" | "graph"
        | "versions" | "current" | "use" | "pin" | "unpin" => Some(true),
        "check" | "autoremove" => Some(false),
        "list" => None,
        _ => return Err("missing or unknown command".to_string()),
    };
    if wants.is_some_and(|w| w != o.argument.is_some()) {
        return Err("wrong number of arguments".to_string());
    }
    let argument = o.argument.as_deref().unwrap_or("");
    if o.command == "use" && !argument.contains('@') {
        return Err("use requires NAME@VERSION".to_string());
    }
    if matches!(o.command.as_str(), "versions" | "current" | "unpin" | "list") && argument.contains('@') {
        return Err(format!("{} takes a package NAME without @VERSION", o.command));
    }
    if o.command != "install" && (!o.candidates.is_empty() || o.optional) {
        return Err("--with and --with-optional require install".to_string());
    }
    if o.command != "install" && o.key.is_some() {
        return Err("--key is only valid for local install".to_string());
    }
    if o.command == "install" {
        let archives = archive_path(argument) || !o.candidates.is_empty();
        if archives && o.key.is_none() {
            return Err("local install requires --key FILE".to_string());
        }
        if !archives && o.key.is_some() {
            return Err("--key needs a local archive (FILE.slpkg or --with)".to_string());
        }
    }
    if o.command != "list" && o.filter.is_some() {
        return Err("list filters require list".to_string());
    }
    if o.dry && !is_mutation(&o.command) {
        return Err("--dry-run requires a mutation".to_string());
    }
    Ok(o)
}
/// An install argument naming a local archive rather than NAME[@VERSION].
fn archive_path(argument: &str) -> bool {
    argument.contains('/') || argument.ends_with(".slpkg")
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
            | "use"
            | "pin"
            | "unpin"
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
fn show_plan(o: &Options, plan: &Json) -> Result<()> {
    // Machine output stays one JSON document. Human output previews every change
    // before staging/publication and reports a failed output write before mutation.
    if !o.json {
        outln!("plan: {}", json::to_string(plan)).map_err(|e| Error::Io(e.0))?;
    }
    Ok(())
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
        let key = match &o.key {
            Some(path) => Some(trusted_key(path)?),
            None => None,
        };
        let request = if archive_path(argument) {
            Request::File(argument.to_string())
        } else {
            Request::Package(Spec::parse(argument)?)
        };
        let mut planned =
            Prepared::prepare(&state, &request, &o.candidates, key.as_ref(), o.optional, o.dry)?;
        let changed = planned.changed();
        let old = planned
            .store
            .as_ref()
            .map(|s| s.db.clone())
            .unwrap_or_else(Database::empty);
        let plan = query::changes(&old, &planned.db);
        show_plan(o, &plan)?;
        if !o.dry && changed {
            planned.commit(hook)?;
        }
        return transaction_output(o, &planned.db, &state, changed, plan);
    }
    let named = !matches!(o.command.as_str(), "list" | "check" | "autoremove" | "owns");
    let spec = if named {
        Some(Spec::parse(argument)?)
    } else {
        None
    };
    // Every mutation here changes already installed records: it may lock and
    // recover an existing state but never creates a missing one.
    let access = if is_mutation(&o.command) && !o.dry {
        Access::Write
    } else {
        Access::Read
    };
    let mut store = Store::open(&state, access)?;
    let db = store
        .as_ref()
        .map(|s| s.db.clone())
        .unwrap_or_else(Database::empty);
    if is_mutation(&o.command) {
        if o.command == "autoremove" && store.is_none() {
            return transaction_output(o, &db, &state, false, Json::Array(Vec::new()));
        }
        let s = store
            .as_mut()
            .ok_or_else(|| Error::Missing(argument.to_string()))?;
        let spec = spec.as_ref();
        let named = || spec.ok_or(Error::Invalid("missing package argument"));
        let planned = match o.command.as_str() {
            "remove" => s.plan_remove(named()?)?,
            "autoremove" => s.plan_autoremove()?,
            "mark-explicit" => s.plan_reason(named()?, Some(Reason::Explicit), None)?,
            "mark-dependency" => s.plan_reason(named()?, Some(Reason::Dependency), None)?,
            "protect" => s.plan_reason(named()?, None, Some(true))?,
            "unprotect" => s.plan_reason(named()?, None, Some(false))?,
            "use" => s.plan_select(named()?, false)?,
            "pin" => s.plan_select(named()?, true)?,
            "unpin" => s.plan_unpin(&named()?.name)?,
            _ => return Err(Error::Invalid("mutation")),
        };
        let changed = planned.packages != db.packages || planned.selections != db.selections;
        let plan = query::changes(&db, &planned);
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
    let spec = spec.as_ref();
    let named = || spec.ok_or(Error::Invalid("missing package argument"));
    let (value, human) = match o.command.as_str() {
        "deps" | "rdeps" | "graph" => query::graph(&o.command, &db, store.as_ref(), named()?)?,
        "list" => query::list(&db, o.argument.as_deref(), o.filter)?,
        "versions" => query::versions(&db, &named()?.name, &state)?,
        "current" => query::current(&db, &named()?.name, &state)?,
        "owns" => query::owns(&db, argument, &state)?,
        "files" | "info" | "verify" => {
            query::package(&o.command, &db, store.as_ref(), named()?, &state)?
        }
        "check" => {
            if let Some(s) = &store {
                s.audit()?;
            }
            (
                database::object(&[
                    ("ok", Json::Bool(true)),
                    ("packages", Json::from_u64(db.packages.len() as u64)),
                ]),
                "check: PASS".to_string(),
            )
        }
        _ => return Err(Error::Invalid("command")),
    };
    output(o, value, &human)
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
        Error::Ambiguous(_) => "ambiguous",
        Error::Pinned(_) => "pinned",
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
                Error::Dependency(message)|Error::Ambiguous(message)|Error::Pinned(message)=>message.clone(),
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
