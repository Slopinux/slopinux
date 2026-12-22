//! The publisher commands' command line (Stage 8 #9 part 3, D-116):
//!
//! ```text
//! spam key generate FILE
//! spam repo create DIR --name NAME --role-key ROLE=FILE.pub … [--threshold ROLE=M …]
//!                      --expires ROLE=DATE … --signing-key FILE …
//! spam repo publish DIR FILE.slpkg … --root-sha256 HEX --publisher-key FILE.pub …
//!                      --expires targets=DATE [--expires snapshot=DATE --expires timestamp=DATE]
//!                      --signing-key FILE …
//! spam repo sign DIR --root-sha256 HEX [--expires ROLE=DATE …] [--signing-key FILE …]
//! spam repo rotate-key DIR --root-sha256 HEX --role ROLE --old OLD.pub --new NEW.pub
//!                      --expires root=DATE [--expires ROLE=DATE …] --signing-key FILE …
//! spam repo unpublish DIR NAME[@VERSION] … --root-sha256 HEX --reason TEXT
//!                      [--all-versions] [--ignore-dependents]
//!                      --expires targets=DATE [--expires snapshot=DATE --expires timestamp=DATE]
//!                      --signing-key FILE …
//! spam repo clean DIR --root-sha256 HEX
//! ```
//!
//! `clean` (D-130) deletes the archives of removed entries; `unpublish` (Stage 8 #9 part 4, D-130) removes one version (`NAME@VERSION`)
//! or, with `--all-versions`, every version (`NAME`) of each package named.
//!
//! ROLE is `root`, `timestamp`, `snapshot` or `targets`; DATE is
//! `YYYY-MM-DDTHH:MM:SSZ` (date.rs); `--json` and `--verbose` as everywhere.
//! These commands act on a directory and key files the caller names, never on
//! SPAM's state: no scope, profile or state lock applies, and `--user`,
//! `--system`, `--root`, `--profile` and `--dry-run` are refused.
use crate::{
    database::object,
    date,
    fs::{self, Error, Result},
    json::{self, Json},
    keyfile::{self, Seed, Seeds},
    package,
    publish::{self, Status},
    publish_repo::{self, KeyChange, NewRoles, Report, Signing},
    repo_config,
    repo_metadata::{hex, valid_name, Key, Role},
    store::Hook,
};
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
    vec::Vec,
};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Command {
    KeyGenerate,
    Create,
    Publish,
    Sign,
    Rotate,
    Unpublish,
    Clean,
}

/// The parsed command line of a publisher command.
#[derive(Debug, PartialEq, Eq)]
pub struct Options {
    pub command: Command,
    pub operands: Vec<String>,
    pub name: Option<String>,
    pub role_keys: Vec<(Role, String)>,
    pub thresholds: BTreeMap<Role, u64>,
    pub expires: BTreeMap<Role, u64>,
    pub signing: Vec<String>,
    pub anchor: Option<[u8; 32]>,
    pub publishers: Vec<String>,
    pub role: Option<Role>,
    pub old: Option<String>,
    pub new: Option<String>,
    /// `unpublish`: the reason stored with each removal (D-130).
    pub reason: Option<String>,
    /// `unpublish`: a bare NAME removes every version.
    pub all_versions: bool,
    /// `unpublish`: removing what other entries depend on is allowed.
    pub dependents: bool,
    pub json: bool,
    pub verbose: bool,
}

/// Bounds of one command line.
pub const MAX_SIGNING_KEYS: usize = 64;
pub const MAX_ARCHIVES: usize = 64;
/// The most packages one `unpublish` names (as many as `publish` takes archives).
pub const MAX_UNPUBLISH: usize = 64;

fn command_of(words: (&[u8], &[u8])) -> Option<Command> {
    match words {
        (b"key", b"generate") => Some(Command::KeyGenerate),
        (b"repo", b"create") => Some(Command::Create),
        (b"repo", b"publish") => Some(Command::Publish),
        (b"repo", b"sign") => Some(Command::Sign),
        (b"repo", b"rotate-key") => Some(Command::Rotate),
        (b"repo", b"unpublish") => Some(Command::Unpublish),
        (b"repo", b"clean") => Some(Command::Clean),
        _ => None,
    }
}

/// Whether `args` (with the program name first) is a publisher command: its first
/// two words other than `--json` and `--verbose` are `key generate` or `repo
/// create|publish|sign|rotate-key|unpublish|clean`, or its first word is `key`.
pub fn wants(args: &[&[u8]]) -> bool {
    let mut words = args.iter().skip(1).filter(|a| !matches!(**a, b"--json" | b"--verbose"));
    match (words.next(), words.next()) {
        (Some(&b"key"), _) => true,
        (Some(a), Some(b)) => command_of((a, b)).is_some(),
        _ => false,
    }
}

fn role_value<'a>(option: &str, value: &'a str) -> core::result::Result<(Role, &'a str), String> {
    let (role, rest) = value.split_once('=').ok_or_else(|| format!("{} needs ROLE=VALUE", option))?;
    let role = publish::role_named(role).ok_or_else(|| format!("{}: unknown role {} (root, timestamp, snapshot or targets)", option, role))?;
    Ok((role, rest))
}

fn digest(value: &str) -> Option<[u8; 32]> {
    repo_config::digest(value)
}

/// Parses a publisher command line (program name first). Errors are usage
/// errors (exit 2).
pub fn parse(args: &[&[u8]]) -> core::result::Result<Options, String> {
    if args.len() > 128 {
        return Err("too many arguments".to_string());
    }
    let mut o = Options {
        command: Command::Sign,
        operands: Vec::new(),
        name: None,
        role_keys: Vec::new(),
        thresholds: BTreeMap::new(),
        expires: BTreeMap::new(),
        signing: Vec::new(),
        anchor: None,
        publishers: Vec::new(),
        role: None,
        old: None,
        new: None,
        reason: None,
        all_versions: false,
        dependents: false,
        json: false,
        verbose: false,
    };
    let mut words: Vec<String> = Vec::new();
    let mut positional = false;
    let mut it = args.iter().skip(1);
    while let Some(raw) = it.next() {
        if raw.len() > 4095 {
            return Err("argument too long".to_string());
        }
        let text = core::str::from_utf8(raw).map_err(|_| "arguments must be UTF-8".to_string())?;
        if !positional && text == "--" {
            positional = true;
            continue;
        }
        if positional || !text.starts_with('-') {
            words.push(text.to_string());
            continue;
        }
        match text {
            "--json" => o.json = true,
            "--verbose" => o.verbose = true,
            "--all-versions" => {
                if core::mem::replace(&mut o.all_versions, true) {
                    return Err("duplicate --all-versions".to_string());
                }
            }
            "--ignore-dependents" => {
                if core::mem::replace(&mut o.dependents, true) {
                    return Err("duplicate --ignore-dependents".to_string());
                }
            }
            "--name" | "--role-key" | "--threshold" | "--expires" | "--signing-key" | "--root-sha256" | "--publisher-key" | "--role" | "--old"
            | "--new" | "--reason" => {
                let value = it.next().ok_or_else(|| format!("{} requires a value", text))?;
                if value.len() > 4095 {
                    return Err("argument too long".to_string());
                }
                let value = core::str::from_utf8(value).map_err(|_| "arguments must be UTF-8".to_string())?;
                if value.starts_with("--") || value.is_empty() {
                    return Err(format!("{} requires a value before the next option", text));
                }
                let once = |slot: &mut Option<String>| {
                    if slot.replace(value.to_string()).is_some() {
                        Err(format!("duplicate {}", text))
                    } else {
                        Ok(())
                    }
                };
                match text {
                    "--name" => once(&mut o.name)?,
                    "--old" => once(&mut o.old)?,
                    "--new" => once(&mut o.new)?,
                    "--reason" => once(&mut o.reason)?,
                    "--role" => {
                        let role = publish::role_named(value).ok_or_else(|| format!("--role: unknown role {}", value))?;
                        if o.role.replace(role).is_some() {
                            return Err("duplicate --role".to_string());
                        }
                    }
                    "--root-sha256" => {
                        let d = digest(value).ok_or("--root-sha256 must be 64 lowercase hex digits")?;
                        if o.anchor.replace(d).is_some() {
                            return Err("duplicate --root-sha256".to_string());
                        }
                    }
                    "--signing-key" => o.signing.push(value.to_string()),
                    "--publisher-key" => o.publishers.push(value.to_string()),
                    "--role-key" => {
                        let (role, file) = role_value(text, value)?;
                        if file.is_empty() {
                            return Err("--role-key needs ROLE=FILE".to_string());
                        }
                        o.role_keys.push((role, file.to_string()));
                    }
                    "--threshold" => {
                        let (role, m) = role_value(text, value)?;
                        let m: u64 = Some(m)
                            .filter(|m| !m.starts_with('0'))
                            .and_then(|m| m.parse::<u64>().ok())
                            .filter(|m| (1..=32).contains(m))
                            .ok_or("--threshold needs ROLE=M with M from 1 to 32")?;
                        if o.thresholds.insert(role, m).is_some() {
                            return Err(format!("duplicate --threshold {}", role.name()));
                        }
                    }
                    _ => {
                        let (role, when) = role_value(text, value)?;
                        let at = date::parse(when).ok_or("--expires needs ROLE=YYYY-MM-DDTHH:MM:SSZ (UTC)")?;
                        if o.expires.insert(role, at).is_some() {
                            return Err(format!("duplicate --expires {}", role.name()));
                        }
                    }
                }
            }
            "--user" | "--system" | "--root" | "--profile" | "--dry-run" | "--key" | "--with" | "--yes" => {
                return Err(format!("{} does not apply to repository publishing (it acts on the directory and key files given, never on SPAM's state)", text));
            }
            _ => return Err(format!("unknown option {}", text)),
        }
    }
    let (first, second) = match (words.first(), words.get(1)) {
        (Some(a), Some(b)) => (a.clone(), b.clone()),
        (Some(a), None) if a == "key" => return Err("key needs generate FILE".to_string()),
        _ => return Err("missing or unknown command".to_string()),
    };
    o.command = command_of((first.as_bytes(), second.as_bytes())).ok_or_else(|| {
        if first == "key" {
            "key needs generate FILE".to_string()
        } else {
            "missing or unknown command".to_string()
        }
    })?;
    o.operands = words.into_iter().skip(2).collect();
    check(&o)?;
    Ok(o)
}

/// The per-command rules (usage errors).
fn check(o: &Options) -> core::result::Result<(), String> {
    let none = |present: bool, what: &str| if present { Err(format!("{} does not apply to this command", what)) } else { Ok(()) };
    let usage = match o.command {
        Command::KeyGenerate => "key generate FILE",
        Command::Create => "repo create DIR --name NAME --role-key ROLE=FILE.pub … --expires root=DATE --expires targets=DATE --signing-key FILE …",
        Command::Publish => "repo publish DIR FILE.slpkg|FILE.slrecipe … --root-sha256 HEX --publisher-key FILE.pub --expires targets=DATE --signing-key FILE …",
        Command::Sign => "repo sign DIR --root-sha256 HEX [--expires ROLE=DATE …] [--signing-key FILE …]",
        Command::Rotate => "repo rotate-key DIR --root-sha256 HEX --role ROLE --old FILE.pub --new FILE.pub --expires root=DATE --signing-key FILE …",
        Command::Unpublish => "repo unpublish DIR NAME[@VERSION] … --root-sha256 HEX --reason TEXT [--all-versions] [--ignore-dependents] --expires targets=DATE --signing-key FILE …",
        Command::Clean => "repo clean DIR --root-sha256 HEX",
    };
    let operands_ok = match o.command {
        Command::Publish => (2..=MAX_ARCHIVES + 1).contains(&o.operands.len()),
        Command::Unpublish => (2..=MAX_UNPUBLISH + 1).contains(&o.operands.len()),
        _ => o.operands.len() == 1,
    };
    if !operands_ok {
        return Err(format!("usage: spam {}", usage));
    }
    if o.signing.len() > MAX_SIGNING_KEYS {
        return Err(format!("at most {} --signing-key options", MAX_SIGNING_KEYS));
    }
    if o.command == Command::KeyGenerate {
        let options = o.name.is_some()
            || !o.role_keys.is_empty()
            || !o.thresholds.is_empty()
            || !o.expires.is_empty()
            || !o.signing.is_empty()
            || o.anchor.is_some()
            || !o.publishers.is_empty()
            || o.role.is_some()
            || o.old.is_some()
            || o.new.is_some()
            || o.reason.is_some()
            || o.all_versions
            || o.dependents;
        return none(options, "only --json and --verbose apply to key generate; that option");
    }
    let dir = o.operands.first().map(String::as_str).unwrap_or("");
    repo_config::directory(dir).map_err(|r| match r {
        repo_config::Refused::Unavailable(_) => "publisher commands write a local directory (an absolute path)".to_string(),
        r => r.message().to_string(),
    })?;
    let rotate = o.role.is_some() || o.old.is_some() || o.new.is_some();
    none(rotate && o.command != Command::Rotate, "--role, --old and --new (rotate-key only)")?;
    none(o.name.is_some() && o.command != Command::Create, "--name (create only)")?;
    none(!o.role_keys.is_empty() && o.command != Command::Create, "--role-key (create only)")?;
    none(!o.thresholds.is_empty() && o.command != Command::Create, "--threshold (create only)")?;
    none(!o.publishers.is_empty() && o.command != Command::Publish, "--publisher-key (publish only)")?;
    none(o.anchor.is_some() && o.command == Command::Create, "--root-sha256 (create makes the repository and prints it)")?;
    let removal = o.reason.is_some() || o.all_versions || o.dependents;
    none(removal && o.command != Command::Unpublish, "--reason, --all-versions and --ignore-dependents (unpublish only)")?;
    if o.command != Command::Create && o.anchor.is_none() {
        return Err(format!(
            "--root-sha256 HEX is required: the SHA-256 of a root metadata file of this repository from a trusted place (the fingerprint spam repo create printed); usage: spam {}",
            usage
        ));
    }
    if o.command == Command::Clean {
        none(!o.signing.is_empty(), "--signing-key (clean signs nothing)")?;
        return none(!o.expires.is_empty(), "--expires (clean signs nothing)");
    }
    if o.command != Command::Sign && o.signing.is_empty() {
        return Err(format!("at least one --signing-key FILE is required; usage: spam {}", usage));
    }
    let need = |role: Role| {
        if o.expires.contains_key(&role) {
            Ok(())
        } else {
            Err(format!(
                "--expires {}=DATE is required: expiry dates are always given explicitly (no defaults); usage: spam {}",
                role.name(),
                usage
            ))
        }
    };
    match o.command {
        Command::Create => {
            let name = o.name.as_deref().ok_or_else(|| format!("--name NAME is required; usage: spam {}", usage))?;
            if !valid_name(name) {
                return Err(format!("invalid repository name: {}", name));
            }
            need(Role::Root)?;
            need(Role::Targets)?;
            for role in publish::ORDER {
                let count = o.role_keys.iter().filter(|(r, _)| *r == role).count();
                if count == 0 {
                    return Err(format!("--role-key {}=FILE.pub is required for every role", role.name()));
                }
                if count > 32 {
                    return Err(format!("at most 32 keys per role ({})", role.name()));
                }
                match o.thresholds.get(&role) {
                    None if count > 1 => {
                        return Err(format!("--threshold {}=M is required when the role has several keys", role.name()))
                    }
                    Some(&m) if m as usize > count => {
                        return Err(format!("--threshold {}={} is larger than its {} key(s)", role.name(), m, count))
                    }
                    _ => {}
                }
            }
        }
        Command::Publish => {
            need(Role::Targets)?;
            none(o.expires.contains_key(&Role::Root), "--expires root (publish changes no root metadata)")?;
            if o.publishers.is_empty() || o.publishers.len() > 8 {
                return Err(format!("one to eight --publisher-key FILE.pub are required; usage: spam {}", usage));
            }
        }
        Command::Rotate => {
            let role = o.role.ok_or_else(|| format!("--role ROLE is required; usage: spam {}", usage))?;
            if o.old.is_none() || o.new.is_none() {
                return Err(format!("--old FILE.pub and --new FILE.pub are required; usage: spam {}", usage));
            }
            need(Role::Root)?;
            need(role)?;
            let roles = publish::closure(&[Role::Root, role]);
            if let Some(extra) = o.expires.keys().find(|r| !roles.contains(r)) {
                return Err(format!("--expires {} does not apply: rotating {} changes {}", extra.name(), role.name(), publish_repo::role_list(&roles)));
            }
        }
        Command::Unpublish => {
            need(Role::Targets)?;
            none(o.expires.contains_key(&Role::Root), "--expires root (unpublish changes no root metadata)")?;
            let reason = o.reason.as_deref().ok_or_else(|| {
                format!("--reason TEXT is required: it is stored with the removal and shown to clients; usage: spam {}", usage)
            })?;
            if !crate::repo_metadata::valid_description(reason) {
                // 4,095: the command line's bound on any argument (the metadata
                // format allows 4,096; review finding P3-5).
                return Err("--reason must be 1 to 4,095 bytes of text without control characters".to_string());
            }
            let mut seen: Vec<publish::Unpublish> = Vec::new();
            for word in o.operands.iter().skip(1) {
                let operand = publish::Unpublish::parse(word)
                    .ok_or_else(|| format!("{}: not NAME or NAME@VERSION (a package name and an exact version)", word))?;
                if operand.version.is_none() && !o.all_versions {
                    return Err(format!(
                        "{} names every version of the package: removing all versions needs --all-versions (or give NAME@VERSION)",
                        word
                    ));
                }
                if seen.contains(&operand) {
                    return Err(format!("{} is given twice", word));
                }
                seen.push(operand);
            }
            if o.all_versions && seen.iter().all(|u| u.version.is_some()) {
                return Err("--all-versions applies to a bare NAME, and every package is given as NAME@VERSION".to_string());
            }
        }
        Command::Sign | Command::KeyGenerate | Command::Clean => {}
    }
    Ok(())
}

fn text(s: &str) -> Json {
    Json::String(s.to_string())
}

fn status_json(s: &Status) -> Json {
    object(&[
        ("role", text(s.role.name())),
        ("version", Json::from_u64(s.version)),
        ("created", Json::Bool(s.header.is_some())),
        ("issued", s.header.as_ref().map_or(Json::Null, |h| text(&date::format(h.issued)))),
        ("expires", s.header.as_ref().map_or(Json::Null, |h| text(&date::format(h.expires)))),
        ("complete", Json::Bool(s.complete())),
        (
            "thresholds",
            Json::Array(
                s.thresholds
                    .iter()
                    .map(|t| {
                        object(&[
                            ("threshold", Json::from_u64(t.keys.threshold)),
                            ("signatures", Json::from_u64(t.signed.len() as u64)),
                            ("keys", Json::Array(t.keys.keys.iter().map(|k| text(&hex(k))).collect())),
                            ("signed", Json::Array(t.signed.iter().map(|k| text(&hex(k))).collect())),
                        ])
                    })
                    .collect(),
            ),
        ),
    ])
}

fn status_line(s: &Status) -> String {
    let Some(h) = &s.header else {
        return format!("  {} version {}: still to be created (spam repo sign … --expires {}=DATE)", s.role.name(), s.version, s.role.name());
    };
    let counts: Vec<String> = s
        .thresholds
        .iter()
        .map(|t| format!("{} of {} required signatures", t.signed.len().min(t.keys.threshold as usize), t.keys.threshold))
        .collect();
    format!(
        "  {} version {}: {} ({}), expires {}",
        s.role.name(),
        s.version,
        if s.complete() { "complete" } else { "NEEDS SIGNATURES" },
        counts.join("; under the previous keys: "),
        date::format(h.expires)
    )
}

fn add_command(r: &Report) -> String {
    format!("spam repo add {} {} --root-sha256 {}", r.repository, r.directory, hex(&r.root_sha256))
}

fn report_output(r: &Report) -> (Json, String) {
    let value = object(&[
        ("repository", text(&r.repository)),
        ("directory", text(&r.directory)),
        ("committed", Json::Bool(r.committed)),
        ("pending", Json::Bool(!r.committed)),
        ("root_sha256", text(&hex(&r.root_sha256))),
        ("root_version", Json::from_u64(r.root_version)),
        ("add_command", text(&add_command(r))),
        ("roles", Json::Array(r.status.iter().map(status_json).collect())),
        ("recipes", Json::Array(r.recipes.iter().map(|t| t.to_json()).collect())),
        (
            "added",
            Json::Array(
                r.added
                    .iter()
                    .map(|t| {
                        object(&[
                            ("name", text(&t.name)),
                            ("version", text(&t.version)),
                            ("architecture", Json::Array(t.architecture.iter().map(|a| text(a)).collect())),
                            ("url", text(&t.url)),
                            ("length", Json::from_u64(t.length)),
                            ("sha256", text(&hex(&t.sha256))),
                            ("keys", Json::Array(t.keys.iter().map(|k| text(&hex(k))).collect())),
                        ])
                    })
                    .collect(),
            ),
        ),
        ("removed", Json::Array(r.removed.iter().map(|n| text(n)).collect())),
        (
            "unpublished",
            Json::Array(
                r.unpublished
                    .iter()
                    .map(|g| {
                        object(&[
                            ("name", text(&g.name)),
                            ("version", text(&g.version)),
                            ("architecture", Json::Array(g.architecture.iter().map(|a| text(a)).collect())),
                            ("sha256", text(&hex(&g.sha256))),
                            ("reason", text(&g.reason)),
                        ])
                    })
                    .collect(),
            ),
        ),
    ]);
    let mut lines = alloc::vec![if r.committed {
        format!("repository {} in {}: the release is in place", r.repository, r.directory)
    } else {
        format!(
            "repository {} in {}: the release is PENDING in {}/pending (clients do not see it yet)",
            r.repository, r.directory, r.directory
        )
    }];
    lines.extend(r.status.iter().map(status_line));
    for t in &r.added {
        lines.push(format!("added {} {} ({}) as {}", t.name, t.version, t.architecture.join(", "), t.url));
    }
    for t in &r.recipes {
        lines.push(format!("added recipe {} {} ({}) as {}", t.name, t.version, t.architecture, t.path()));
    }
    for g in &r.unpublished {
        lines.push(format!(
            "removed {} {} ({}); its archive packages/{}.slpkg stays until spam repo clean; reason: {}",
            g.name,
            g.version,
            g.architecture.join(", "),
            hex(&g.sha256),
            g.reason
        ));
    }
    if !r.removed.is_empty() {
        lines.push(format!("removed leftovers of an interrupted run: {}", r.removed.join(", ")));
    }
    lines.push(format!("root metadata version {}, SHA-256 {}", r.root_version, hex(&r.root_sha256)));
    lines.push(format!("clients add the repository with: {}", add_command(r)));
    let human = lines
        .iter()
        .map(|line| crate::display::line(line))
        .collect::<Vec<_>>()
        .join("\n");
    (value, human)
}

/// The error of a release left pending: which documents still need what.
fn incomplete(r: &Report) -> Error {
    let mut needs = Vec::new();
    for s in &r.status {
        match &s.header {
            None => needs.push(format!("{} is still to be created", s.role.name())),
            Some(_) => {
                for t in s.thresholds.iter().filter(|t| !t.met()) {
                    needs.push(format!("{} has {} of {} signatures", s.role.name(), t.signed.len(), t.keys.threshold));
                }
            }
        }
    }
    Error::Repo(
        "incomplete",
        format!(
            "the release is not complete ({}); it is kept in {}/pending, clients still see the previous release; other key holders complete it with spam repo sign {} --root-sha256 HEX --signing-key FILE (and --expires ROLE=DATE for each document still to be created)",
            needs.join("; "),
            r.directory,
            r.directory
        ),
    )
}

/// Reads every `--signing-key` (keyfile::read_private: safety checks first,
/// never inside `forbidden`); the same key twice is refused.
fn seeds(paths: &[String], forbidden: (u64, u64)) -> Result<Seeds> {
    // Capacity for the most a command line may give, fixed before any seed is
    // read, so the container never reallocates (keyfile::Seeds).
    let mut out = Seeds::with_capacity(MAX_SIGNING_KEYS);
    for path in paths {
        let seed = keyfile::read_private(path, Some(forbidden))?;
        if out.contains_key(&seed.public()) {
            return Err(Error::Repo("usage", format!("{} is the same key as another --signing-key", path)));
        }
        out.push(seed)?;
    }
    Ok(out)
}

fn public(path: &str) -> Result<Key> {
    keyfile::read_public(path)
}

/// Runs a parsed publisher command; returns the JSON value, the human text and
/// the error to report after printing them (a release left incomplete).
pub fn execute(o: &Options, hook: Hook) -> Result<(Json, String, Option<Error>)> {
    let dir = o.operands.first().map(String::as_str).unwrap_or("");
    let now = fs::now()?;
    let report = match o.command {
        Command::KeyGenerate => {
            let (key, public_file) = keyfile::generate(dir, hook)?;
            let value = object(&[
                ("private_key", text(dir)),
                ("public_key_file", text(&public_file)),
                ("public_key", text(&hex(&key))),
            ]);
            let first = crate::display::line(&format!(
                "wrote the private key {} (mode 0600; keep it secret, outside repositories) and the public key {}",
                dir, public_file
            ));
            let human = format!("{}:\n{}", first, hex(&key));
            return Ok((value, human, None));
        }
        Command::Create => {
            let mut keys: BTreeMap<Role, (Vec<Key>, u64)> = BTreeMap::new();
            for (role, path) in &o.role_keys {
                let key = public(path)?;
                let entry = keys.entry(*role).or_insert_with(|| (Vec::new(), 1));
                if entry.0.contains(&key) {
                    return Err(Error::Repo("usage", format!("{} is given twice for the {} role", path, role.name())));
                }
                entry.0.push(key);
            }
            for (role, m) in &o.thresholds {
                if let Some(entry) = keys.get_mut(role) {
                    entry.1 = *m;
                }
            }
            let repo = publish_repo::open(dir, true)?;
            let seeds = seeds(&o.signing, repo.id)?;
            let refs: Vec<&Seed> = seeds.refs();
            let name = o.name.as_deref().unwrap_or("");
            publish_repo::create(&repo, name, &NewRoles { keys }, &Signing { expires: &o.expires, seeds: &refs, now, hook })?
        }
        Command::Publish => {
            let anchor = o.anchor.ok_or(Error::Invalid("--root-sha256"))?;
            let mut publishers = Vec::new();
            for p in &o.publishers {
                let key = public(p)?;
                if !publishers.contains(&key) {
                    publishers.push(key);
                }
            }
            let repo = publish_repo::open(dir, false)?;
            let seeds = seeds(&o.signing, repo.id)?;
            let refs: Vec<&Seed> = seeds.refs();
            let mut archives = Vec::new();
            let mut recipes = Vec::new();
            for path in o.operands.iter().skip(1) {
                let bytes = fs::read_external(path, package::MAX_PACKAGE, false).map_err(|e| match e {
                    Error::Io(n) => Error::Repo("io", format!("{}: {} (errno {})", path, fs::errno_text(n), n)),
                    Error::Invalid(m) => Error::Repo("invalid", format!("{}: {}", path, m)),
                    other => other,
                })?;
                if path.ends_with(".slrecipe") {
                    recipes.push(publish_repo::recipe_for(bytes, &publishers).map_err(|e| match e {
                        Error::Repo(code, m) => Error::Repo(code, format!("{}: {}", path, m)),
                        other => other,
                    })?);
                    continue;
                }
                let entry = publish_repo::entry_for(&bytes, &publishers).map_err(|e| match e {
                    Error::Repo(code, m) => Error::Repo(code, format!("{}: {}", path, m)),
                    other => other,
                })?;
                if archives.iter().any(|(t, _): &(crate::repo_metadata::Target, Vec<u8>)| publish::clash(t, &entry)) {
                    return Err(Error::Repo(
                        "exists",
                        format!(
                            "{}: {} {} ({}) overlaps another archive of this command (one version, build metadata aside, once per architecture; any overlaps every architecture)",
                            path,
                            entry.name,
                            entry.version,
                            entry.architecture.join(", ")
                        ),
                    ));
                }
                archives.push((entry, bytes));
            }
            publish_repo::publish_with_recipes(&repo, &anchor, archives, recipes, &Signing { expires: &o.expires, seeds: &refs, now, hook })?
        }
        Command::Sign => {
            let anchor = o.anchor.ok_or(Error::Invalid("--root-sha256"))?;
            let repo = publish_repo::open(dir, false)?;
            let seeds = seeds(&o.signing, repo.id)?;
            let refs: Vec<&Seed> = seeds.refs();
            publish_repo::sign(&repo, &anchor, &Signing { expires: &o.expires, seeds: &refs, now, hook })?
        }
        Command::Rotate => {
            let anchor = o.anchor.ok_or(Error::Invalid("--root-sha256"))?;
            let old = public(o.old.as_deref().unwrap_or(""))?;
            let new = public(o.new.as_deref().unwrap_or(""))?;
            if old == new {
                return Err(Error::Repo("usage", "--old and --new are the same key".to_string()));
            }
            let role = o.role.ok_or(Error::Invalid("--role"))?;
            let repo = publish_repo::open(dir, false)?;
            let seeds = seeds(&o.signing, repo.id)?;
            let refs: Vec<&Seed> = seeds.refs();
            publish_repo::rotate(&repo, &anchor, &KeyChange { role, old, new }, &Signing { expires: &o.expires, seeds: &refs, now, hook })?
        }
        Command::Unpublish => {
            let anchor = o.anchor.ok_or(Error::Invalid("--root-sha256"))?;
            let operands: Vec<publish::Unpublish> = o.operands.iter().skip(1).filter_map(|w| publish::Unpublish::parse(w)).collect();
            let repo = publish_repo::open(dir, false)?;
            let seeds = seeds(&o.signing, repo.id)?;
            let refs: Vec<&Seed> = seeds.refs();
            let removal = publish_repo::Removal { operands: &operands, reason: o.reason.as_deref().unwrap_or(""), dependents: o.dependents };
            publish_repo::unpublish(&repo, &anchor, &removal, &Signing { expires: &o.expires, seeds: &refs, now, hook })?
        }
        Command::Clean => {
            let anchor = o.anchor.ok_or(Error::Invalid("--root-sha256"))?;
            let repo = publish_repo::open(dir, false)?;
            let done = publish_repo::clean(&repo, &anchor, now, hook)?;
            let list = |items: &[String]| Json::Array(items.iter().map(|n| text(n)).collect());
            let value = object(&[
                ("repository", text(&done.repository)),
                ("directory", text(&done.directory)),
                ("deleted", list(&done.deleted)),
                ("left", list(&done.left)),
                ("removed", list(&done.removed)),
            ]);
            let mut lines = alloc::vec![format!(
                "repository {} in {}: deleted {} archive(s) of removed packages",
                done.repository,
                done.directory,
                done.deleted.len()
            )];
            lines.extend(done.deleted.iter().map(|d| format!("deleted {}", d)));
            lines.extend(done.left.iter().map(|d| format!("left alone (unsafe file or digest mismatch): {}", d)));
            if !done.removed.is_empty() {
                lines.push(format!("removed leftovers of an interrupted run: {}", done.removed.join(", ")));
            }
            let human = lines
                .iter()
                .map(|line| crate::display::line(line))
                .collect::<Vec<_>>()
                .join("\n");
            return Ok((value, human, None));
        }
    };
    let (value, human) = report_output(&report);
    let failure = (!report.committed).then(|| incomplete(&report));
    Ok((value, human, failure))
}

/// The terminal-safe output of a value (`--json`) or human text.
pub fn print(json_output: bool, value: &Json, human: &str) -> Result<()> {
    let result = if json_output {
        sloplibc::outln!("{}", json::to_string_terminal(value))
    } else {
        sloplibc::outln!("{}", crate::display::lines(human))
    };
    result.map_err(|e| Error::Io(e.0))
}
