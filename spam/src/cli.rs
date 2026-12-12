//! The Stage 8 core command interface. Filesystem policy and transactions are in
//! store.rs, scopes in scope.rs, profiles in profile.rs and ~/.local/bin in
//! links.rs; this module handles byte arguments, plans, output and exit statuses.
use crate::{
    database::{self, Database, Reason},
    fs::{self, Error, Result},
    install::{Prepared, Request},
    json::{self, Json},
    package, profile, query, repo_cli, repo_config,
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
Updates: outdated (installed packages against the repositories' metadata of the last
          spam update), upgrade [NAME] [--dry-run] (newer versions from the repository
          each package came from; old versions go unless pinned, protected or needed).
Locking: lock (record the profile's exact versions and archive digests in
          STATE/profiles/NAME/lock.json; while it exists, install, upgrade and import
          use only those), unlock (remove it).
Export: export FILE (the explicitly installed NAME@VERSION list, a new file),
          import FILE (install that list from the repositories into an empty profile).
Profiles: profile list, profile create NAME, profile remove NAME [--yes].
Repositories (per scope, in the order added; the first that has a name wins):
          repo add NAME DIRECTORY|http://URL --root-sha256 HEX [--mirror http://URL ...],
          repo list, repo remove NAME, repo set-mirrors NAME [--mirror http://URL ...],
          repo update [NAME] (also: update [NAME]), search TEXT; info NAME shows a
          repository's entry for a package that is not installed. install NAME
          (without --with) takes NAME and its dependencies from the repositories.
          repo remove --forget NAME also forgets its kept trusted state.
VERSION is exact or a series (1, 1.2); a bare NAME means the default version.
An install argument containing '/' or ending in .slpkg is a local archive;
anything else is a package NAME[@VERSION].
Local archives require --key FILE (raw 32-byte or lowercase hex Ed25519 public key).
Scope: an ordinary user uses the user scope ($HOME/.local/share/spam, programs linked
into ~/.local/bin); root uses the system scope (/var/lib/spam, programs in
/var/lib/spam/profiles/default/current/tree/bin). --system requires root.
Each profile has STATE/profiles/NAME/current/tree/ and current/aliases/NAME@VERSION/;
--profile NAME selects one (default: default). --root DIR selects another state directory.
Local candidates: --with FILE.slpkg (repeatable); --with-optional enables optional dependencies.
Dependency commands: deps NAME[@VERSION], rdeps NAME[@VERSION], graph NAME[@VERSION], autoremove.
Publishing (a repository directory and key files; no scope, profile or state):
          key generate FILE (FILE mode 0600 and FILE.pub),
          repo create DIR --name NAME --role-key ROLE=FILE.pub ... [--threshold ROLE=M]
            --expires ROLE=DATE ... --signing-key FILE ...,
          repo publish DIR FILE.slpkg ... --root-sha256 HEX --publisher-key FILE.pub
            --expires targets=DATE [--expires snapshot=DATE --expires timestamp=DATE] --signing-key FILE ...,
          repo sign DIR --root-sha256 HEX [--expires ROLE=DATE ...] [--signing-key FILE ...],
          repo rotate-key DIR --root-sha256 HEX --role ROLE --old FILE.pub --new FILE.pub
            --expires root=DATE [--expires ROLE=DATE ...] --signing-key FILE ...
          ROLE: root, timestamp, snapshot, targets; DATE: YYYY-MM-DDTHH:MM:SSZ (UTC).";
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
    /// The second operand of `repo add NAME DIRECTORY`.
    extra: Option<String>,
    root_sha256: Option<String>,
    /// `repo add … --mirror URL` (repeatable, in order; D-118).
    mirrors: Vec<String>,
    /// `repo remove --forget NAME`.
    forget: bool,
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
        extra: None,
        root_sha256: None,
        mirrors: Vec::new(),
        forget: false,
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
                "--root" | "--key" | "--profile" | "--with" | "--root-sha256" | "--mirror" => {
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
                        "--mirror" => o.mirrors.push(value.to_string()),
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
                        "--root-sha256" => {
                            if o.root_sha256.replace(value.to_string()).is_some() {
                                return Err("duplicate --root-sha256".to_string());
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
                "--forget" => o.forget = true,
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
        } else if matches!(o.command.as_str(), "profile" | "repo") && o.sub.is_none() {
            o.sub = Some(text.to_string());
        } else if o.argument.is_none() {
            o.argument = Some(text.to_string());
        } else if o.command == "repo" && o.sub.as_deref() == Some("add") && o.extra.is_none() {
            o.extra = Some(text.to_string());
        } else {
            return Err("too many arguments".to_string());
        }
    }
    // Some(true): argument required, Some(false): none, None: optional.
    let wants = match o.command.as_str() {
        "install" | "remove" | "info" | "owns" | "files" | "verify" | "mark-explicit"
        | "mark-dependency" | "protect" | "unprotect" | "deps" | "rdeps" | "graph"
        | "versions" | "current" | "use" | "pin" | "unpin" => Some(true),
        "check" | "autoremove" | "outdated" | "lock" | "unlock" => Some(false),
        "export" | "import" => Some(true),
        "list" | "update" | "upgrade" => None,
        "search" => Some(true),
        "repo" => match o.sub.as_deref() {
            Some("list") => Some(false),
            Some("add" | "remove" | "set-mirrors") => Some(true),
            Some("update") => None,
            _ => {
                return Err(
                    "repo needs list, add NAME URL --root-sha256 HEX, remove NAME, set-mirrors NAME [--mirror URL ...] or update [NAME]"
                        .to_string(),
                )
            }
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
    repository_arguments(&o)?;
    if o.command == "use" && !argument.contains('@') {
        return Err("use requires NAME@VERSION".to_string());
    }
    if matches!(o.command.as_str(), "versions" | "current" | "unpin" | "list" | "upgrade") && argument.contains('@') {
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
/// The rules of the repository commands (D-114): names, the directory, the
/// root metadata SHA-256, and options that do not apply to them.
fn repository_arguments(o: &Options) -> core::result::Result<(), String> {
    let repository = matches!(o.command.as_str(), "repo" | "update" | "search");
    let add = o.command == "repo" && o.sub.as_deref() == Some("add");
    if o.root_sha256.is_some() && !add {
        return Err("--root-sha256 is only valid for repo add".to_string());
    }
    let set_mirrors = o.command == "repo" && o.sub.as_deref() == Some("set-mirrors");
    if !o.mirrors.is_empty() && !add && !set_mirrors {
        return Err("--mirror is only valid for repo add and repo set-mirrors".to_string());
    }
    if set_mirrors {
        // The repository URL is known only from the list: here each mirror's own
        // rules and duplicates among them; the rest when the command runs.
        let mut seen: Vec<String> = Vec::new();
        for m in &o.mirrors {
            let m = repo_config::mirror(m).map_err(|r| match r {
                repo_config::Refused::Unavailable(m) | repo_config::Refused::Invalid(m) => m.to_string(),
            })?;
            if seen.contains(&m) {
                return Err("a mirror is given twice".to_string());
            }
            seen.push(m);
        }
        if seen.len() > repo_config::MAX_MIRRORS {
            return Err("at most 8 mirrors per repository".to_string());
        }
    }
    if o.forget && !(o.command == "repo" && o.sub.as_deref() == Some("remove")) {
        return Err("--forget is only valid for repo remove NAME".to_string());
    }
    if !repository {
        return Ok(());
    }
    if o.profile.is_some() {
        return Err("repositories belong to the scope, not a profile: --profile does not apply".to_string());
    }
    if o.dry {
        return Err("--dry-run is not available for repository commands".to_string());
    }
    if o.command == "search" {
        if o.argument.as_deref().is_some_and(str::is_empty) {
            return Err("search TEXT must not be empty".to_string());
        }
        return Ok(());
    }
    if let Some(name) = o.argument.as_deref() {
        if !crate::repo_metadata::valid_name(name) {
            return Err(format!("invalid repository name: {}", name));
        }
    }
    if add {
        let url = o.extra.as_deref().ok_or("repo add needs NAME URL --root-sha256 HEX")?;
        let refused = |r| match r {
            repo_config::Refused::Unavailable(m) | repo_config::Refused::Invalid(m) => m.to_string(),
        };
        let url = repo_config::location(url).map_err(refused)?;
        repo_config::mirrors(&url, &o.mirrors).map_err(refused)?;
        let hex = o.root_sha256.as_deref().ok_or(
            "repo add requires --root-sha256 HEX: the SHA-256 of a root metadata file obtained from a trusted place",
        )?;
        if repo_config::digest(hex).is_none() {
            return Err("--root-sha256 must be 64 lowercase hex digits".to_string());
        }
    }
    Ok(())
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
    if crate::publish_cli::wants(args) {
        return crate::publish_cli::parse(args).map(|_| ());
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
            | "upgrade"
            | "lock"
            | "unlock"
            | "import"
    )
}
fn text(s: &str) -> Json {
    Json::String(s.to_string())
}
fn output(o: &Options, value: Json, human: &str) -> Result<()> {
    let result = if o.json {
        outln!("{}", json::to_string_terminal(&value))
    } else {
        outln!("{}", crate::display::lines(human))
    };
    result.map_err(|e| Error::Io(e.0))
}
/// Commands that change nothing (D-093 answer I: an ordinary user may run them
/// on the system scope).
fn read_only(o: &Options) -> bool {
    match o.command.as_str() {
        "repo" | "profile" => o.sub.as_deref() == Some("list"),
        "update" => false,
        command => !is_mutation(command),
    }
}
/// The scope and state of this invocation (D-093). Privilege refusals are
/// operational errors; spam never escalates.
fn target(o: &Options) -> Result<Target> {
    // Read-only commands may query the system scope as an ordinary user.
    let read_only = read_only(o);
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
        outln!("plan: {}", json::to_string_terminal(plan)).map_err(|e| Error::Io(e.0))?;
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
    let (value, human) = transaction_answer(o, db, target, changed, plan);
    output(o, value, &human)
}
/// The result of a transaction: the JSON object and the human summary line.
fn transaction_answer(
    o: &Options,
    db: &Database,
    target: &Target,
    changed: bool,
    plan: Json,
) -> (Json, String) {
    let path = format!("{}/current/tree", target.shown_profile());
    let value = database::object(&[
        ("plan", plan),
        ("ok", Json::Bool(true)),
        ("changed", Json::Bool(changed && !o.dry)),
        ("dry_run", Json::Bool(o.dry)),
        ("would_change", Json::Bool(changed)),
        ("generation", text(&db.id)),
        ("path", text(&path)),
        ("profile", text(&target.profile)),
        ("scope", text(target.kind.text())),
    ]);
    let operation = format!("{} {}", o.command, o.argument.as_deref().unwrap_or(""));
    let summary = if o.dry {
        format!("would {}", operation)
    } else if changed {
        format!("{} complete", operation)
    } else {
        "no change".to_string()
    };
    (value, format!("{}; active files: {}", summary, path))
}
/// Add a field to a JSON object.
fn with_field(mut value: Json, key: &str, field: Json) -> Json {
    if let Json::Object(map) = &mut value {
        map.insert(key.to_string(), field);
    }
    value
}
/// Optional dependencies of an install or upgrade as recommendations (owners'
/// answer 15, D-134): JSON `recommendations` (`package`, `requirement`,
/// `installed`), one human line each. Nothing is installed for them.
fn with_recommendations(value: Json, mut human: String, list: &[crate::install::Recommendation]) -> (Json, String) {
    let rows = list
        .iter()
        .map(|r| {
            database::object(&[
                ("package", text(&r.package)),
                ("requirement", text(&r.requirement)),
                ("installed", Json::Bool(r.installed)),
            ])
        })
        .collect();
    for r in list {
        // A neutral statement (review of D-134, P3-6): a command to follow
        // could fail, change a reason or install another version.
        human.push_str(&format!(
            "\nrecommended by {}: {} ({})",
            r.package,
            r.requirement,
            if r.installed { "installed" } else { "not installed" }
        ));
    }
    (with_field(value, "recommendations", Json::Array(rows)), human)
}
/// `spam upgrade [NAME]` (D-134): the plan (record changes, `~/.local/bin`
/// changes and the replaced versions kept) is shown before anything is staged;
/// then one generation switch.
fn upgrade(o: &Options, target: &Target, hook: Hook) -> Result<()> {
    let name = o.argument.as_deref();
    if let Some(n) = name {
        Spec::parse(n)?;
    }
    let downloads = crate::repo_install::Downloads {
        progress: if o.json { None } else { crate::progress::stderr_terminal() },
        hook,
    };
    let mut up = crate::upgrade::plan(target, name, o.dry, downloads)?;
    let (db, changed, mut plan, recommended) = match up.prepared.as_mut() {
        None => (Database::empty(), false, Vec::new(), Vec::new()),
        Some(planned) => {
            let changed = planned.changed();
            let old = planned.store.as_ref().map(|s| s.db.clone()).unwrap_or_else(Database::empty);
            let links = match (&planned.store, changed) {
                (Some(s), true) => s.link_plan(&planned.db)?,
                _ => None,
            };
            let plan = match full_plan(&old, &planned.db, links.as_ref()) {
                Json::Array(list) => list,
                other => alloc::vec![other],
            };
            (planned.db.clone(), changed, plan, planned.recommendations())
        }
    };
    for k in &up.kept {
        plan.push(database::object(&[
            ("action", text("keep")),
            ("name", text(&k.name)),
            ("version", text(&k.version)),
            ("reason", text(k.reason)),
        ]));
    }
    let plan = Json::Array(plan);
    show_plan(o, &plan)?;
    let mut db = db;
    if let (Some(planned), true, false) = (up.prepared.as_mut(), changed, o.dry) {
        planned.commit(hook)?;
        db = planned.db.clone();
    }
    let (value, mut human) = transaction_answer(o, &db, target, changed, plan);
    let held: Vec<&crate::upgrade::Row> = up
        .rows
        .iter()
        .filter(|r| {
            matches!(
                r.status,
                crate::upgrade::Status::Pinned
                    | crate::upgrade::Status::Source
                    | crate::upgrade::Status::Unsupported
                    | crate::upgrade::Status::Locked
            )
                && name.is_none_or(|n| n == r.name)
        })
        .collect();
    let mut lines = up.repositories.1.clone();
    for s in &up.steps {
        lines.push(format!("upgrade {} {} -> {} (repository {})", s.name, s.from, s.to, s.repository));
    }
    for k in &up.kept {
        lines.push(format!("keep {}", k.message));
    }
    for r in &held {
        lines.push(format!("held {}: {}", r.name, r.message.as_deref().unwrap_or("")));
    }
    if up.steps.is_empty() {
        lines.push("nothing to upgrade".to_string());
    }
    lines.push(human);
    human = lines.join("\n");
    let value = with_field(
        value,
        "upgrades",
        Json::Array(
            up.steps
                .iter()
                .map(|s| {
                    database::object(&[
                        ("name", text(&s.name)),
                        ("from", text(&s.from)),
                        ("to", text(&s.to)),
                        ("repository", text(&s.repository)),
                    ])
                })
                .collect(),
        ),
    );
    let value = with_field(
        value,
        "kept",
        Json::Array(
            up.kept
                .iter()
                .map(|k| {
                    database::object(&[
                        ("name", text(&k.name)),
                        ("version", text(&k.version)),
                        ("reason", text(k.reason)),
                        ("message", text(&k.message)),
                    ])
                })
                .collect(),
        ),
    );
    let value = with_field(value, "held", Json::Array(held.iter().map(|r| crate::upgrade::row_json(r)).collect()));
    let value = with_field(value, "repositories", core::mem::replace(&mut up.repositories.0, Json::Null));
    let (value, human) = with_recommendations(value, human, &recommended);
    output(o, value, &human)
}
/// Show and (unless a dry run) commit a planned install or import: the plan
/// (record changes and `~/.local/bin` changes, a foreign entry refusing it
/// before anything is staged), the commit, the answer with recommendations.
fn apply(o: &Options, target: &Target, mut planned: Prepared, hook: Hook, extra: Option<(&str, Json, String)>) -> Result<()> {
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
            store::peek_record(target, dir)?,
            &alloc::collections::BTreeSet::new(),
            &planned.db,
            false,
        )?)
    } else {
        None
    };
    let plan = full_plan(&old, &planned.db, links.as_ref());
    show_plan(o, &plan)?;
    let recommended = planned.recommendations();
    if !o.dry && changed {
        planned.commit(hook)?;
    }
    let (mut value, mut human) = transaction_answer(o, &planned.db, target, changed, plan);
    if let Some((key, field, line)) = extra {
        value = with_field(value, key, field);
        human = format!("{}\n{}", line, human);
    }
    let (value, human) = with_recommendations(value, human, &recommended);
    output(o, value, &human)
}
/// `spam import FILE` (D-135): the export file's `NAME@VERSION` list from the
/// repositories, all or nothing, into a profile without packages.
fn import(o: &Options, target: &Target, hook: Hook) -> Result<()> {
    let path = o.argument.as_deref().unwrap_or("");
    let wanted = crate::export::read(path)?;
    let names = Json::Array(
        wanted
            .iter()
            .map(|l| text(&crate::versions::identity(&l.name, &l.version)))
            .collect(),
    );
    if wanted.is_empty() {
        let db = Store::open(target, Access::Read)?.map(|s| s.db).unwrap_or_else(Database::empty);
        // D-135 (h) also for a file that lists nothing (review P3-4).
        if !db.packages.is_empty() {
            return Err(crate::import::occupied(target, db.packages.len()));
        }
        let (value, human) = transaction_answer(o, &db, target, false, Json::Array(Vec::new()));
        let value = with_field(value, "imported", names);
        return output(o, value, &format!("{} lists no package; nothing to import\n{}", path, human));
    }
    let downloads = crate::repo_install::Downloads {
        progress: if o.json { None } else { crate::progress::stderr_terminal() },
        hook,
    };
    let planned = crate::import::plan(target, &wanted, o.dry, downloads)?;
    let line = format!("import of {} package(s) listed in {}", wanted.len(), path);
    apply(o, target, planned, hook, Some(("imported", names, line)))
}
/// `spam export FILE` (D-135): the profile's explicitly installed records, as a
/// new file. Reads the profile like every query; changes no state.
fn export(o: &Options, target: &Target) -> Result<()> {
    let path = o.argument.as_deref().unwrap_or("");
    let db = Store::open(target, Access::Read)?.map(|s| s.db).unwrap_or_else(Database::empty);
    let lines = crate::export::lines(&db);
    crate::export::write(path, &crate::export::encode(&lines))?;
    let names: Vec<String> = lines.iter().map(|l| crate::versions::identity(&l.name, &l.version)).collect();
    let value = database::object(&[
        ("ok", Json::Bool(true)),
        ("path", text(path)),
        ("packages", Json::Array(names.iter().map(|n| text(n)).collect())),
        ("profile", text(&target.profile)),
        ("scope", text(target.kind.text())),
    ]);
    let human = format!(
        "exported {} explicitly installed package version(s) of profile {} to {}{}",
        names.len(),
        target.profile,
        path,
        if names.is_empty() { String::new() } else { format!(": {}", names.join(", ")) }
    );
    output(o, value, &human)
}
/// `spam lock` and `spam unlock` (D-135).
fn lock(o: &Options, target: &Target, hook: Hook) -> Result<()> {
    let locking = o.command == "lock";
    let access = if o.dry { Access::Read } else { Access::Write };
    let path = crate::lockfile::shown(&target.shown_profile());
    let nothing = || {
        crate::repos::error(
            "not-found",
            format!("profile {} has no installed package; there is nothing to lock", target.profile),
        )
    };
    // The scope lock is held until the end; a profile without a generation
    // can hold a lockfile too, which unlock removes (review of D-135, P3-3).
    let opened = store::open_scope(target, access)?;
    let bare = match &opened.store {
        Some(s) => {
            s.audit()?;
            None
        }
        None if locking => return Err(nothing()),
        None => store::bare_home(target, opened.root.as_ref())?,
    };
    let Some(home) = opened.store.as_ref().map(|s| s.home()).or(bare.as_ref()) else {
        return Err(crate::repos::error(
            "not-found",
            format!("the profile is not locked ({} does not exist)", path),
        ));
    };
    let policy = target.policy();
    let lock = opened.store.as_ref().map(|s| crate::lockfile::Lock::of(&s.db)).unwrap_or_default();
    if locking {
        if lock.entries.is_empty() {
            return Err(nothing());
        }
        if crate::lockfile::present(home)? {
            return Err(crate::repos::error(
                "exists",
                format!("the profile is already locked ({} exists); spam unlock removes the lock first", path),
            ));
        }
    }
    let entries: Vec<Json> = lock
        .entries
        .iter()
        .map(|e| {
            database::object(&[
                ("name", text(&e.name)),
                ("version", text(&e.version)),
                ("archive", text(&e.archive)),
            ])
        })
        .collect();
    let mut step = alloc::vec![
        ("action", text(&o.command)),
        ("path", text(&path)),
    ];
    if locking {
        step.push(("packages", Json::Array(entries.clone())));
    }
    let plan = Json::Array(alloc::vec![database::object(&step)]);
    if !locking {
        // Checked before the plan is shown, as `lock` checks the name is free.
        crate::lockfile::remove(home, policy, &path, true, hook)?;
    }
    show_plan(o, &plan)?;
    if locking && !o.dry {
        crate::lockfile::write(home, policy, &path, &lock, hook)?;
    } else if !locking && !o.dry {
        crate::lockfile::remove(home, policy, &path, false, hook)?;
    }
    let mut fields = alloc::vec![
        ("plan", plan),
        ("ok", Json::Bool(true)),
        ("changed", Json::Bool(!o.dry)),
        ("dry_run", Json::Bool(o.dry)),
        ("would_change", Json::Bool(true)),
        ("lockfile", text(&path)),
        ("profile", text(&target.profile)),
        ("scope", text(target.kind.text())),
    ];
    if locking {
        fields.push(("packages", Json::Array(entries)));
    }
    let what = if locking {
        format!("lock profile {}: {} package version(s) in {}", target.profile, lock.entries.len(), path)
    } else {
        format!("unlock profile {}: {} removed", target.profile, path)
    };
    let human = if o.dry { format!("would {}", what) } else { format!("{} (done)", what) };
    output(o, database::object(&fields), &human)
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
/// `spam repo …`, `spam update` and `spam search` (repo_cli.rs).
fn repositories(o: &Options, target: &Target, hook: Hook) -> Result<()> {
    let argument = o.argument.as_deref();
    let (answer, failure) = match (o.command.as_str(), o.sub.as_deref()) {
        ("search", _) => (repo_cli::search(target, argument.unwrap_or(""))?, None),
        ("repo", Some("list")) => (repo_cli::list(target)?, None),
        ("repo", Some("add")) => {
            let url = o.extra.as_deref().unwrap_or("");
            let url = repo_config::location(url).map_err(|_| Error::Invalid("repository URL"))?;
            let mirrors =
                repo_config::mirrors(&url, &o.mirrors).map_err(|_| Error::Invalid("repository mirror"))?;
            let digest = o
                .root_sha256
                .as_deref()
                .and_then(repo_config::digest)
                .ok_or(Error::Invalid("--root-sha256"))?;
            (repo_cli::add(target, argument.unwrap_or(""), &url, &mirrors, &digest, hook)?, None)
        }
        ("repo", Some("remove")) => (repo_cli::remove(target, argument.unwrap_or(""), o.forget, hook)?, None),
        ("repo", Some("set-mirrors")) => (repo_cli::set_mirrors(target, argument.unwrap_or(""), &o.mirrors, hook)?, None),
        _ => repo_cli::update(target, argument, hook)?,
    };
    output(o, answer.0, &answer.1)?;
    failure.map_or(Ok(()), Err)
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
    if matches!(o.command.as_str(), "repo" | "update" | "search") {
        return repositories(o, &target, hook);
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
        let planned =
            Prepared::prepare(
                &target,
                &request,
                &o.candidates,
                key.as_ref(),
                o.optional,
                o.dry,
                crate::repo_install::Downloads {
                    progress: if o.json { None } else { crate::progress::stderr_terminal() },
                    hook,
                },
            )?;
        return apply(o, &target, planned, hook, None);
    }
    if o.command == "import" {
        return import(o, &target, hook);
    }
    if o.command == "export" {
        return export(o, &target);
    }
    if matches!(o.command.as_str(), "lock" | "unlock") {
        return lock(o, &target, hook);
    }
    if o.command == "upgrade" {
        return upgrade(o, &target, hook);
    }
    if o.command == "outdated" {
        let (value, human) = crate::upgrade::outdated(&target)?;
        return output(o, value, &human);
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
    // `check` by the scope's owner also repairs the repositories and the cache
    // (D-114), so it holds the scope lock even when the profile is inactive.
    let (mut store, _held) = if o.command == "check" && !reader {
        let opened = store::open_scope(&target, Access::Write)?;
        (opened.store, (opened.root, opened.lock))
    } else {
        (Store::open(&target, access)?, (None, None))
    };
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
            match query::package(&o.command, &db, store.as_ref(), named()?, &target) {
                // D-114: info of a package that is not installed shows the
                // repository's entry (read without the lock this store holds).
                Err(Error::Missing(_)) if o.command == "info" => repo_cli::info(&target, named()?)?,
                other => other?,
            }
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
            // The scope's repositories and cache: a writer removes interrupted
            // `.tmp-` writes; damaged entries fail the check (D-114).
            let mut removed = repo_cli::check(&target, !reader)?;
            // The profile's lockfile must be usable; a writer removes
            // interrupted lockfile writes (D-135).
            // Also a profile without a generation (review of D-135, P3-3).
            let bare = match &store {
                Some(_) => None,
                None => store::bare_home(&target, _held.0.as_ref())?,
            };
            if let Some(home) = store.as_ref().map(|s| s.home()).or(bare.as_ref()) {
                removed.extend(crate::lockfile::check_profile(
                    home,
                    target.policy(),
                    &target.shown_profile(),
                    !reader,
                )?);
            }
            let mut human = "check: PASS".to_string();
            if !removed.is_empty() {
                human = format!("{}\nremoved interrupted writes: {}", human, removed.join(", "));
            }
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
                    ("removed", Json::Array(removed.iter().map(|r| text(r)).collect())),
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
        Error::Links(_) | Error::LinkDirectory(_) => "invalid",
        Error::Repo(code, _) => code,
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
    // Repository publishing (D-116) has its own options and acts on no state.
    if crate::publish_cli::wants(&input) {
        return publish(&input, json, hook);
    }
    let parsed = if input.len() > 128 {
        Err("too many arguments".to_string())
    } else {
        parse(input.into_iter())
    };
    let options = match parsed {
        Ok(o) => o,
        Err(message) => return usage(json, &message),
    };
    if options.verbose
        && !options.json
        && errln!(
            "spam: {}{}",
            crate::display::line(&options.command),
            if options.dry { " (dry run)" } else { "" }
        )
        .is_err()
    {
        return 1;
    }
    match execute(&options, hook) {
        Ok(()) => 0,
        Err(e) => fail(options.json, &e),
    }
}
/// `spam key generate` and `spam repo create|publish|sign|rotate-key` (D-116).
fn publish(input: &[&[u8]], json: bool, hook: Hook) -> i32 {
    let options = match crate::publish_cli::parse(input) {
        Ok(o) => o,
        Err(message) => return usage(json, &message),
    };
    if options.verbose && !options.json && errln!("spam: publisher command").is_err() {
        return 1;
    }
    match crate::publish_cli::execute(&options, hook) {
        Ok((value, human, failure)) => {
            if let Err(e) = crate::publish_cli::print(options.json, &value, &human) {
                return fail(options.json, &e);
            }
            failure.map_or(0, |e| fail(options.json, &e))
        }
        Err(e) => fail(options.json, &e),
    }
}
fn usage(json: bool, message: &str) -> i32 {
    if json {
        let _ = errln!(
            "{}",
            crate::json::to_string_terminal(&database::object(&[(
                "error",
                database::object(&[("code", text("usage")), ("message", text(message))])
            )]))
        );
    } else {
        let _ = errln!("spam: {}\n{}", crate::display::line(message), HELP);
    }
    2
}
/// Prints `e` (code and message; JSON with `--json`) and returns exit status 1.
fn fail(json_output: bool, e: &Error) -> i32 {
    {
        {
            let message=match e {Error::CommitUncertain(n)=>format!("generation switch may already be committed (errno {}); inspect spam check before retrying",n),Error::Invalid(message)=>(*message).to_string(),
                Error::Missing(name)=>format!("not installed or not owned: {}",name),
                Error::Dependency(message)|Error::Ambiguous(message)|Error::Repo(_,message)|Error::Pinned(message)|Error::Permission(message)|Error::Confirm(message)|Error::Links(message)|Error::LinkDirectory(message)=>message.clone(),
                Error::Exists(name)=>format!("profile already exists: {}",name),
                Error::OldLayout(path)=>format!("unsupported state layout: {} is from a SPAM development build before profiles; this version neither reads nor migrates it (move the state directory away and reinstall)",path),
                Error::LinksIncomplete(n)=>format!("the change is committed, but updating ~/.local/bin failed (errno {}); run spam check to repair the executable links",n),
                Error::Conflict(path)=>format!("file conflict at {}",path),
                Error::Dirty(path)=>format!("modified, missing or unmanaged files: {}; mutation refused",path),
                Error::Busy=>"another spam process holds the state lock".to_string(),
                Error::Package(package::Error::Signature)=>"package signature does not match the supplied trusted key".to_string(),
                Error::Io(n)=>format!("{} (errno {})",fs::errno_text(*n),n),
                Error::Package(p)=>p.text().to_string()};
            if json_output {
                let _ = errln!(
                    "{}",
                    json::to_string_terminal(&database::object(&[(
                        "error",
                        database::object(&[("code", text(code(e))), ("message", text(&message))])
                    )]))
                );
            } else {
                let _ = errln!("spam: {}", crate::display::lines(&message));
            }
            1
        }
    }
}
