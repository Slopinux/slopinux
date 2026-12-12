//! The Stage 8 core command interface. Filesystem policy and transactions are in
//! store.rs, scopes in scope.rs, profiles in profile.rs and ~/.local/bin in
//! links.rs; this module handles byte arguments, plans, output and exit statuses.
use crate::{
    database::{self, Database, Reason},
    fs::{self, Error, Result},
    install::{Prepared, Request},
    json::{self, Json},
    package, profile, query,
    scope::{self, Target},
    links::{self, LinkSync},
    store::{self, Access, Hook, Store},
    versions::Spec,
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::{errln, outln};
const HELP: &str = "usage: spam COMMAND [ARG] [--user|--system] [--profile NAME] [--root DIR] [--key FILE] [--json] [--dry-run]
commands: install FILE.slpkg|NAME[@VERSION], remove NAME[@VERSION], list [NAME],
          info NAME[@VERSION], owns PATH, files NAME[@VERSION], verify NAME[@VERSION],
          check, mark-explicit, mark-dependency, protect, unprotect NAME[@VERSION]
Versions: versions NAME, current NAME, use NAME@VERSION, pin NAME[@VERSION], unpin NAME.
Profiles: profile list, profile create NAME, profile remove NAME [--yes].
History: history (also: transaction list), rollback [ID], clean [--yes].
rollback publishes a new state equal to the state before the current one, or to state ID
from spam history; clean removes the states older than the current one and the 3 before it.
VERSION is exact or a series (1, 1.2); a bare NAME means the default version.
An install argument containing '/' or ending in .slpkg is a local archive.
Local archives require --key FILE (raw 32-byte or lowercase hex Ed25519 public key).
Scope: an ordinary user uses the user scope ($HOME/.local/share/spam, programs linked
into ~/.local/bin); root uses the system scope (/var/lib/spam, programs in
/var/lib/spam/profiles/default/current/tree/bin). --system requires root.
Each profile has STATE/profiles/NAME/current/tree/ and current/aliases/NAME@VERSION/;
--profile NAME selects one (default: default). --root DIR selects another state directory.
Local candidates: --with FILE.slpkg (repeatable); --with-optional enables optional dependencies.
Dependency commands: deps NAME[@VERSION], rdeps NAME[@VERSION], graph NAME[@VERSION], autoremove.";
struct Options {
    command: String,
    /// `profile` subcommand: list, create or remove.
    sub: Option<String>,
    argument: Option<String>,
    root: Option<String>,
    key: Option<String>,
    profile: Option<String>,
    user: bool,
    system: bool,
    yes: bool,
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
        sub: None,
        argument: None,
        root: None,
        key: None,
        profile: None,
        user: false,
        system: false,
        yes: false,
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
                        _ => {
                            if !scope::valid_profile(value) {
                                return Err("invalid profile name".to_string());
                            }
                            if o.profile.replace(value.to_string()).is_some() {
                                return Err("duplicate --profile".to_string());
                            }
                        }
                    }
                }
                "--with-optional" => o.optional = true,
                "--json" => o.json = true,
                "--dry-run" => o.dry = true,
                "--verbose" => o.verbose = true,
                "--user" => o.user = true,
                "--system" => o.system = true,
                "--yes" => o.yes = true,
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
        } else if matches!(o.command.as_str(), "profile" | "transaction") && o.sub.is_none() {
            o.sub = Some(text.to_string());
        } else if o.argument.replace(text.to_string()).is_some() {
            return Err("too many arguments".to_string());
        }
    }
    // Some(true): argument required, Some(false): none, None: optional.
    let wants = match o.command.as_str() {
        "install" | "remove" | "info" | "owns" | "files" | "verify" | "mark-explicit"
        | "mark-dependency" | "protect" | "unprotect" | "deps" | "rdeps" | "graph"
        | "versions" | "current" | "use" | "pin" | "unpin" => Some(true),
        "check" | "autoremove" | "history" | "clean" => Some(false),
        "list" | "rollback" => None,
        "transaction" => match o.sub.as_deref() {
            Some("list") => Some(false),
            _ => return Err("transaction needs list".to_string()),
        },
        "profile" => match o.sub.as_deref() {
            Some("list") => Some(false),
            Some("create" | "remove") => Some(true),
            _ => return Err("profile needs list, create NAME or remove NAME".to_string()),
        },
        _ => return Err("missing or unknown command".to_string()),
    };
    if o.user && o.system {
        return Err("--user and --system cannot be combined".to_string());
    }
    if wants.is_some_and(|w| w != o.argument.is_some()) {
        return Err("wrong number of arguments".to_string());
    }
    let argument = o.argument.as_deref().unwrap_or("");
    if o.command == "profile" {
        if o.profile.is_some() {
            return Err("--profile cannot be combined with spam profile".to_string());
        }
        if o.argument.is_some() && !scope::valid_profile(argument) {
            return Err("invalid profile name".to_string());
        }
    }
    if o.command == "rollback" && o.argument.is_some() && !database::generation(argument) {
        return Err("rollback takes a state ID from spam history (g- and 32 lowercase hex digits)".to_string());
    }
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
    if o.dry && !is_mutation(&o.command) && !matches!(o.sub.as_deref(), Some("create" | "remove")) {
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
            | "rollback"
            | "clean"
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
/// The scope and state of this invocation (D-093). Privilege refusals are
/// operational errors; spam never escalates.
fn target(o: &Options) -> Result<Target> {
    // Read-only commands may query the system scope as an ordinary user.
    let read_only = !is_mutation(&o.command) && o.sub.as_deref() != Some("create") && o.sub.as_deref() != Some("remove");
    let kind = scope::select(fs::uid(), o.user, o.system, read_only).map_err(|r| match r {
        scope::Refusal::Usage(m) => Error::Invalid(m),
        scope::Refusal::Refused(m) => Error::Permission(m.to_string()),
    })?;
    Target::new(
        kind,
        o.root.as_deref(),
        o.profile.as_deref().unwrap_or(scope::DEFAULT),
        fs::environment("HOME").as_deref(),
    )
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
/// The plan of a database change plus its ~/.local/bin link changes.
fn full_plan(old: &Database, new: &Database, links: Option<&LinkSync>) -> Json {
    let mut plan = match query::changes(old, new) {
        Json::Array(list) => list,
        other => alloc::vec![other],
    };
    if let Some(l) = links {
        plan.extend(l.changes());
    }
    Json::Array(plan)
}
fn transaction_output(
    o: &Options,
    db: &Database,
    target: &Target,
    changed: bool,
    plan: Json,
) -> Result<()> {
    transaction_output_with(o, db, target, changed, plan, &[], None)
}
/// `transaction_output` with extra fields and, optionally, the operation text.
fn transaction_output_with(
    o: &Options,
    db: &Database,
    target: &Target,
    changed: bool,
    plan: Json,
    extra: &[(&str, Json)],
    operation: Option<String>,
) -> Result<()> {
    let path = format!("{}/current/tree", target.shown_profile());
    let mut fields = alloc::vec![
        ("plan", plan),
        ("ok", Json::Bool(true)),
        ("changed", Json::Bool(changed && !o.dry)),
        ("dry_run", Json::Bool(o.dry)),
        ("would_change", Json::Bool(changed)),
        ("generation", text(&db.id)),
        ("path", text(&path)),
        ("profile", text(&target.profile)),
        ("scope", text(target.kind.text())),
    ];
    fields.extend(extra.iter().cloned());
    let value = database::object(&fields);
    let operation =
        operation.unwrap_or_else(|| format!("{} {}", o.command, o.argument.as_deref().unwrap_or("")));
    let summary = if o.dry {
        format!("would {}", operation)
    } else if changed {
        format!("{} complete", operation)
    } else {
        "no change".to_string()
    };
    output(o, value, &format!("{}; active files: {}", summary, path))
}
/// `spam profile list|create|remove`.
fn profiles(o: &Options, target: &Target, hook: Hook) -> Result<()> {
    let name = o.argument.as_deref().unwrap_or("");
    let row = |name: &str, packages: usize| {
        database::object(&[
            ("name", text(name)),
            ("packages", Json::from_u64(packages as u64)),
            ("active", Json::Bool(name == scope::DEFAULT)),
            (
                "path",
                text(&format!(
                    "{}/current/tree",
                    scope::profile_path(&target.shown_state(), name)
                )),
            ),
        ])
    };
    let (action, packages) = match o.sub.as_deref() {
        Some("list") => {
            let rows = profile::list(target)?;
            let human = rows
                .iter()
                .map(|r| {
                    format!(
                        "{} {} package(s){}",
                        r.name,
                        r.packages,
                        if r.name == scope::DEFAULT { " active" } else { "" }
                    )
                })
                .collect::<Vec<_>>()
                .join("\n");
            let value = Json::Array(rows.iter().map(|r| row(&r.name, r.packages)).collect());
            return output(o, value, &human);
        }
        Some("create") => {
            show_plan(o, &Json::Array(alloc::vec![row(name, 0)]))?;
            profile::create(target, name, o.dry, hook)?;
            ("create-profile", 0)
        }
        _ => (
            "remove-profile",
            profile::remove(target, name, o.yes, o.dry, hook)?,
        ),
    };
    let plan = Json::Array(alloc::vec![database::object(&[
        ("action", text(action)),
        ("name", text(name)),
        ("packages", Json::from_u64(packages as u64)),
    ])]);
    let path = format!(
        "{}/current/tree",
        scope::profile_path(&target.shown_state(), name)
    );
    let value = database::object(&[
        ("plan", plan),
        ("ok", Json::Bool(true)),
        ("changed", Json::Bool(!o.dry)),
        ("dry_run", Json::Bool(o.dry)),
        ("would_change", Json::Bool(true)),
        ("path", text(&path)),
        ("profile", text(name)),
        ("scope", text(target.kind.text())),
    ]);
    let operation = format!("profile {} {}", o.sub.as_deref().unwrap_or(""), name);
    let summary = if o.dry {
        format!("would {}", operation)
    } else {
        format!("{} complete", operation)
    };
    output(o, value, &summary)
}
/// One human line for a plan entry of `query::changes`.
fn change_text(change: &Json) -> String {
    let field = |k: &str| change.get(k).and_then(Json::as_str).unwrap_or("");
    let identity = |v: &str| crate::versions::identity(field("name"), v);
    match field("action") {
        "default" => format!("default {} {} -> {}", field("name"), field("from"), field("to")),
        action @ ("pin" | "unpin" | "install" | "replace" | "remove") => {
            format!("{} {}", action, identity(field("version")))
        }
        other => other.to_string(),
    }
}
/// `spam history`, `spam transaction list` (the same list, owners' answer 3),
/// `spam rollback [ID]` and `spam clean` (Stage 8 #12 part 1, D-131).
fn history(o: &Options, target: &Target, hook: Hook) -> Result<()> {
    let access = if is_mutation(&o.command) && !o.dry {
        Access::Write
    } else {
        Access::Read
    };
    let mut store = Store::open(target, access)?;
    match o.command.as_str() {
        "rollback" => {
            let s = store.as_mut().ok_or_else(|| {
                Error::NoState(format!("profile {} has no package state to roll back", target.profile))
            })?;
            let (planned, restored) = s.plan_rollback(o.argument.as_deref())?;
            let changed = planned.packages != s.db.packages || planned.selections != s.db.selections;
            let links = if changed { s.link_plan(&planned)? } else { None };
            let plan = full_plan(&s.db, &planned, links.as_ref());
            show_plan(o, &plan)?;
            if changed && !o.dry {
                s.publish(planned.clone(), hook)?;
            }
            transaction_output_with(
                o,
                if o.dry { &planned } else { &s.db },
                target,
                changed,
                plan,
                &[("restored", text(&restored))],
                Some(format!("rollback to {}", restored)),
            )
        }
        "clean" => {
            let current = store.as_ref().map(|s| s.db.id.clone()).unwrap_or_default();
            let cleanup = match &store {
                Some(s) => {
                    if !o.dry {
                        hook("locked")?;
                    }
                    s.plan_clean()?
                }
                None => crate::history::Cleanup {
                    kept: Vec::new(),
                    remove: Vec::new(),
                    retired: Vec::new(),
                    unlisted: Vec::new(),
                },
            };
            let changed = cleanup.changes();
            if changed && !o.yes {
                return Err(Error::Confirm(format!(
                    "spam clean would remove {} earlier state(s) of profile {} ({} kept); pass --yes to remove them (spam clean --dry-run --yes lists them)",
                    cleanup.remove.len() + cleanup.retired.len(),
                    target.profile,
                    cleanup.kept.len()
                )));
            }
            let plan = cleanup.plan();
            show_plan(o, &plan)?;
            if let (Some(s), true, false) = (&store, changed, o.dry) {
                s.apply_clean(&cleanup, hook)?;
            }
            let ids = |list: &[String]| Json::Array(list.iter().map(|i| text(i)).collect());
            let path = format!("{}/current/tree", target.shown_profile());
            let value = database::object(&[
                ("plan", plan),
                ("ok", Json::Bool(true)),
                ("changed", Json::Bool(changed && !o.dry)),
                ("dry_run", Json::Bool(o.dry)),
                ("would_change", Json::Bool(changed)),
                ("generation", text(&current)),
                ("kept", ids(&cleanup.kept)),
                ("unlisted", ids(&cleanup.unlisted)),
                ("path", text(&path)),
                ("profile", text(&target.profile)),
                ("scope", text(target.kind.text())),
            ]);
            let mut human = if o.dry {
                format!("would remove {} earlier state(s)", cleanup.remove.len() + cleanup.retired.len())
            } else if changed {
                format!("clean complete: removed {} earlier state(s)", cleanup.remove.len() + cleanup.retired.len())
            } else {
                "no change".to_string()
            };
            human = format!("{}; kept {} state(s)", human, cleanup.kept.len());
            if !cleanup.unlisted.is_empty() {
                human = format!(
                    "{}\nnot removed (not states listed by spam history): {}",
                    human,
                    cleanup.unlisted.join(", ")
                );
            }
            output(o, value, &human)
        }
        _ => {
            let rows = match &store {
                Some(s) => s.history()?,
                None => Vec::new(),
            };
            let current = store.as_ref().map(|s| s.db.id.clone()).unwrap_or_default();
            let value = Json::Array(
                rows.iter()
                    .map(|(state, packages, changes)| {
                        database::object(&[
                            ("generation", text(&state.id)),
                            ("current", Json::Bool(state.id == current)),
                            ("packages", Json::from_u64(*packages as u64)),
                            (
                                "previous",
                                state.previous.as_deref().map_or(Json::Null, text),
                            ),
                            ("earlier", text(state.earlier.text())),
                            ("changes", changes.clone().unwrap_or(Json::Null)),
                        ])
                    })
                    .collect(),
            );
            let mut lines = Vec::new();
            for (state, packages, changes) in &rows {
                let listed = match changes {
                    Some(Json::Array(list)) if !list.is_empty() => {
                        list.iter().map(change_text).collect::<Vec<_>>().join(", ")
                    }
                    Some(_) => "no package change".to_string(),
                    None => "changes unknown".to_string(),
                };
                let note = match state.earlier {
                    crate::history::Earlier::Listed => String::new(),
                    crate::history::Earlier::None => " (first state)".to_string(),
                    crate::history::Earlier::Removed => format!(
                        " (the earlier state {} no longer exists)",
                        state.previous.as_deref().unwrap_or("")
                    ),
                    crate::history::Earlier::Unrecorded => " (earlier states were not recorded)".to_string(),
                };
                lines.push(format!(
                    "{}{} {} package(s): {}{}",
                    state.id,
                    if state.id == current { " (current)" } else { "" },
                    packages,
                    listed,
                    note
                ));
            }
            if lines.is_empty() {
                lines.push(format!("no package states in profile {}", target.profile));
            }
            output(o, value, &lines.join("\n"))
        }
    }
}
fn execute(o: &Options, hook: Hook) -> Result<()> {
    if o.command == "help" {
        return output(o, text(HELP), HELP);
    }
    if o.command == "version" {
        return output(o, text("spam 0.1.0"), "spam 0.1.0");
    }
    let target = target(o)?;
    if o.command == "profile" {
        return profiles(o, &target, hook);
    }
    if matches!(o.command.as_str(), "history" | "transaction" | "rollback" | "clean") {
        return history(o, &target, hook);
    }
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
            Prepared::prepare(&target, &request, &o.candidates, key.as_ref(), o.optional, o.dry)?;
        let changed = planned.changed();
        let old = planned
            .store
            .as_ref()
            .map(|s| s.db.clone())
            .unwrap_or_else(Database::empty);
        // A foreign ~/.local/bin entry refuses the install here, before any
        // store object is staged.
        let links = if !changed {
            None
        } else if let Some(s) = &planned.store {
            s.link_plan(&planned.db)?
        } else if let Some(dir) = &target.bin {
            // No active generation yet: every name is new.
            Some(LinkSync::plan(
                dir,
                &target.shown_state(),
                store::peek_record(&target, dir)?,
                &alloc::collections::BTreeSet::new(),
                &planned.db,
                false,
            )?)
        } else {
            None
        };
        let plan = full_plan(&old, &planned.db, links.as_ref());
        show_plan(o, &plan)?;
        if !o.dry && changed {
            planned.commit(hook)?;
        }
        return transaction_output(o, &planned.db, &target, changed, plan);
    }
    let named = !matches!(o.command.as_str(), "list" | "check" | "autoremove" | "owns");
    let spec = if named {
        Some(Spec::parse(argument)?)
    } else {
        None
    };
    // Every mutation here changes already installed records: it may lock and
    // recover an existing state but never creates a missing one. `check` also
    // opens for writing: it repairs ~/.local/bin after an interrupted operation,
    // except for an ordinary user reading the system scope (D-093 answer I).
    let reader = store::reader(target.policy());
    let access = if (is_mutation(&o.command) && !o.dry) || (o.command == "check" && !reader) {
        Access::Write
    } else {
        Access::Read
    };
    let mut store = Store::open(&target, access)?;
    let db = store
        .as_ref()
        .map(|s| s.db.clone())
        .unwrap_or_else(Database::empty);
    if is_mutation(&o.command) {
        if o.command == "autoremove" && store.is_none() {
            return transaction_output(o, &db, &target, false, Json::Array(Vec::new()));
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
        let links = if changed { s.link_plan(&planned)? } else { None };
        let plan = full_plan(&db, &planned, links.as_ref());
        show_plan(o, &plan)?;
        if changed && !o.dry {
            s.publish(planned.clone(), hook)?;
        }
        return transaction_output(
            o,
            if o.dry { &planned } else { &s.db },
            &target,
            changed,
            plan,
        );
    }
    let spec = spec.as_ref();
    let named = || spec.ok_or(Error::Invalid("missing package argument"));
    let (value, human) = match o.command.as_str() {
        "deps" | "rdeps" | "graph" => {
            query::graph(&o.command, &db, store.as_ref(), named()?, &target.profile)?
        }
        "list" => query::list(&db, o.argument.as_deref(), o.filter)?,
        "versions" => query::versions(&db, &named()?.name, &target)?,
        "current" => query::current(&db, &named()?.name, &target)?,
        "owns" => query::owns(&db, argument, &target)?,
        "files" | "info" | "verify" => {
            query::package(&o.command, &db, store.as_ref(), named()?, &target)?
        }
        "check" => {
            let mut report = links::Report::default();
            let mut pending = false;
            if let Some(s) = &store {
                s.audit()?;
                if reader {
                    pending = s.pending_pointer()?;
                } else {
                    report = s.repair_links()?;
                }
            }
            let mut human = "check: PASS".to_string();
            if !report.repaired.is_empty() {
                human = format!("{}\nrepaired executable links: {}", human, report.repaired.join(", "));
            }
            if !report.released.is_empty() {
                let names: Vec<String> =
                    report.released.iter().map(|(_, p, why)| format!("{} ({})", p, why)).collect();
                human = format!(
                    "{}\nreleased executable links (another entry has the name; spam leaves it alone): {}",
                    human,
                    names.join(", ")
                );
            }
            if !report.occupied.is_empty() {
                human = format!(
                    "{}\nnot linked (another entry has the name): {}",
                    human,
                    report.occupied.join(", ")
                );
            }
            for w in &report.warnings {
                human = format!("{}\nwarning: {}", human, w);
            }
            if reader {
                human.push_str("\nread-only check of the system scope: nothing was repaired (only root can repair it)");
                if pending {
                    human.push_str("; a pending generation pointer exists (root's operation is running or was interrupted; spam check as root recovers it)");
                }
            }
            (
                database::object(&[
                    ("ok", Json::Bool(true)),
                    ("packages", Json::from_u64(db.packages.len() as u64)),
                    ("repaired", Json::Array(report.repaired.iter().map(|r| text(r)).collect())),
                    (
                        "released",
                        Json::Array(
                            report
                                .released
                                .iter()
                                .map(|(n, p, why)| {
                                    database::object(&[("name", text(n)), ("path", text(p)), ("reason", text(why))])
                                })
                                .collect(),
                        ),
                    ),
                    ("occupied", Json::Array(report.occupied.iter().map(|p| text(p)).collect())),
                    ("warnings", Json::Array(report.warnings.iter().map(|w| text(w)).collect())),
                    ("read_only", Json::Bool(reader)),
                    ("pending_pointer", Json::Bool(pending)),
                ]),
                human,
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
        Error::Exists(_) => "exists",
        Error::Permission(_) => "permission",
        Error::Confirm(_) => "confirm",
        Error::OldLayout(_) => "unsupported-layout",
        Error::LinksIncomplete(_) => "links-incomplete",
        Error::NoState(_) => "not-found",
        Error::History(_) => "invalid",
        Error::Links(_) | Error::LinkDirectory(_) => "invalid",
    }
}
pub fn run(args: sloplibc::args::Args, hook: Hook) -> i32 {
    // Before any argument or environment variable is looked at.
    if !fs::ids_match() {
        let _ = errln!(
            "spam: refusing to run with different real and effective user or group ids; \
             spam must never be setuid or setgid (it never gains privileges: run it as the user whose packages it manages, or as root for the system scope)"
        );
        return 1;
    }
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
                Error::Dependency(message)|Error::NoState(message)|Error::History(message)|Error::Ambiguous(message)|Error::Pinned(message)|Error::Permission(message)|Error::Confirm(message)|Error::Links(message)|Error::LinkDirectory(message)=>message.clone(),
                Error::Exists(name)=>format!("profile already exists: {}",name),
                Error::OldLayout(path)=>format!("unsupported state layout: {} is from a SPAM development build before profiles; this version neither reads nor migrates it (move the state directory away and reinstall)",path),
                Error::LinksIncomplete(n)=>format!("the change is committed, but updating ~/.local/bin failed (errno {}); run spam check to repair the executable links",n),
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
