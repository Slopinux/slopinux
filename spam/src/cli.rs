//! The Stage 8 core command interface. Filesystem policy and transactions are in
//! store.rs, scopes in scope.rs, profiles in profile.rs and ~/.local/bin in
//! links.rs; this module handles byte arguments, plans, output and exit statuses.
use crate::{
    build::{self, Runner},
    database::{self, Database, Reason},
    fs::{self, Error, Result},
    install::{Prepared, Request},
    json::{self, Json},
    cache_clean, config, doctor, env_shell, package, profile, query, recipe, repo_cli, repo_config, repos,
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
pub const HELP: &str = "usage: spam COMMAND [ARG] [--user|--system] [--profile NAME] [--root DIR] [--key FILE] [--json] [--dry-run]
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
Health: doctor checks every profile, ~/.local/bin and the repositories and cache;
          doctor --fix --yes also makes the safe repairs spam check makes.
Environments: env shell NAME starts $SHELL (default /bin/slopsh) with profile NAME's
          programs first in PATH and SPAM_ENV=NAME; env shell NAME --dry-run shows it.
Recipes: fetch-recipe NAME[@VERSION] [--output DIR] saves a verified .slrecipe without running it.
Repositories (per scope, in the order added; the first that has a name wins):
          repo add NAME DIRECTORY|http://URL --root-sha256 HEX [--mirror http://URL ...],
          repo add NAME https://URL --root-sha256 HEX --ca FILE [--mirror https://URL ...],
          repo list, repo remove NAME, repo set-mirrors NAME [--mirror URL ...],
          repo set-ca NAME FILE (replaces an https:// repository's CA file),
          repo update [NAME] (also: update [NAME]), search TEXT; info NAME shows a
          repository's entry for a package that is not installed. install NAME
          (without --with) takes NAME and its dependencies from the repositories.
          repo remove --forget NAME also forgets its kept trusted state.
History: history (also: transaction list), rollback [ID], clean [--yes].
rollback publishes a new state equal to the state before the current one, or to state ID
from spam history; clean removes the states older than the current one and the 3 before it.
Cache (per scope): cache clean [--dry-run] --yes removes downloads and cached user builds.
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
Install mode: install --binary NAME[@VERSION] or install --build NAME[@VERSION] --sign-key FILE [build options].
Build: build NAME[@VERSION]|./DIR --sign-key FILE [--ca FILE] [--output DIR] [--option NAME=VALUE]... [--no-cache]
       [--time-limit SECONDS] [--install [--profile NAME]]; package DIR [--recipe] --sign-key FILE [--output DIR].
build runs a signed repository recipe or ./DIR/package.toml in the sandbox and writes NAME-VERSION-ARCH.slpkg;
package signs DIR/payload/ with DIR/package.toml. Neither runs as root. --sign-key FILE is a
private Ed25519 seed (32 raw bytes, 64 lowercase hex digits, or a 97-byte key file from
spam key generate; mode 0600).
Publishing (a repository directory and key files; no scope, profile or state):
          key generate FILE (FILE mode 0600 and FILE.pub),
          repo create DIR --name NAME --role-key ROLE=FILE.pub ... [--threshold ROLE=M]
            --expires ROLE=DATE ... --signing-key FILE ...,
          repo publish DIR FILE.slpkg|FILE.slrecipe ... --root-sha256 HEX --publisher-key FILE.pub
            --expires targets=DATE [--expires snapshot=DATE --expires timestamp=DATE] --signing-key FILE ...,
          repo sign DIR --root-sha256 HEX [--expires ROLE=DATE ...] [--signing-key FILE ...],
          repo rotate-key DIR --root-sha256 HEX --role ROLE --old FILE.pub --new FILE.pub
            --expires root=DATE [--expires ROLE=DATE ...] --signing-key FILE ...,
          repo unpublish DIR NAME[@VERSION] ... --root-sha256 HEX --reason TEXT [--all-versions]
            [--ignore-dependents] --expires targets=DATE [--expires snapshot=DATE
            --expires timestamp=DATE] --signing-key FILE ...,
          repo clean DIR --root-sha256 HEX (deletes the archives of removed packages)
          ROLE: root, timestamp, snapshot, targets; DATE: YYYY-MM-DDTHH:MM:SSZ (UTC).
Completion: completion WORD... prints the completions of the last WORD of spam WORD...,
          one per line (for shells; reads local state only, without its lock).
Configuration (/etc/spam/config.toml, then ~/.config/spam/config.toml for the user scope;
          none with --root): config shows the settings in effect and where each comes from;
          config set KEY VALUE changes the file of the scope (--user or --system).
          KEY: download.connect_timeout_ms, download.idle_timeout_ms,
          download.attempt_timeout_ms; VALUE: milliseconds, 1 to 86400000.";
struct Options {
    command: String,
    /// `profile`, `repo` or `cache` subcommand.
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
    sign_key: Option<String>,
    output: Option<String>,
    /// `--option NAME=VALUE`, checked, in the order given.
    build_options: Vec<(String, String)>,
    no_cache: bool,
    recipe: bool,
    install_after: bool,
    source_install: bool,
    binary: bool,
    time_limit: Option<u32>,
    /// The second operand of `repo add NAME DIRECTORY`.
    extra: Option<String>,
    root_sha256: Option<String>,
    /// `repo add … --mirror URL` (repeatable, in order; D-118).
    mirrors: Vec<String>,
    /// `repo add` (D-120) or `build` (D-133) with `--ca FILE`.
    ca: Option<String>,
    /// `repo remove --forget NAME`.
    forget: bool,
    /// `doctor --fix`.
    fix: bool,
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
        sign_key: None,
        output: None,
        build_options: Vec::new(),
        no_cache: false,
        recipe: false,
        install_after: false,
        source_install: false,
        binary: false,
        time_limit: None,
        extra: None,
        root_sha256: None,
        mirrors: Vec::new(),
        ca: None,
        forget: false,
        fix: false,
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
                "--root" | "--key" | "--profile" | "--with" | "--sign-key" | "--output" | "--option"
                | "--time-limit" | "--root-sha256" | "--mirror" | "--ca" => {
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
                    let once = |slot: &mut Option<String>| {
                        if slot.replace(value.to_string()).is_some() {
                            Err(format!("duplicate {}", text))
                        } else {
                            Ok(())
                        }
                    };
                    match text {
                        "--with" => o.candidates.push(value.to_string()),
                        "--sign-key" => once(&mut o.sign_key)?,
                        "--output" => once(&mut o.output)?,
                        "--option" => {
                            if o.build_options.len() >= recipe::MAX_OPTIONS {
                                return Err("too many --option settings".to_string());
                            }
                            o.build_options.push(recipe::parse_option(value).map_err(|e| e.message())?);
                        }
                        "--time-limit" => {
                            let seconds = (!value.is_empty() && value.len() <= 6 && value.bytes().all(|b| b.is_ascii_digit()))
                                .then(|| value.parse::<u32>().ok())
                                .flatten()
                                .filter(|s| (1..=crate::sandbox_spec::MAX_SECONDS).contains(s))
                                .ok_or_else(|| "--time-limit takes whole seconds from 1 to 604800".to_string())?;
                            if o.time_limit.replace(seconds).is_some() {
                                return Err("duplicate --time-limit".to_string());
                            }
                        }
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
                        "--ca" => {
                            if o.ca.replace(value.to_string()).is_some() {
                                return Err("duplicate --ca".to_string());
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
                "--no-cache" => o.no_cache = true,
                "--recipe" => o.recipe = true,
                "--install" => o.install_after = true,
                "--build" if !o.source_install => o.source_install = true,
                "--binary" if !o.binary => o.binary = true,
                "--build" | "--binary" => return Err(format!("duplicate {}", text)),
                "--json" => o.json = true,
                "--dry-run" => o.dry = true,
                "--verbose" => o.verbose = true,
                "--user" => o.user = true,
                "--system" => o.system = true,
                "--yes" => o.yes = true,
                "--forget" => o.forget = true,
                "--fix" => o.fix = true,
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
        } else if matches!(o.command.as_str(), "profile" | "repo" | "transaction" | "env" | "cache" | "config")
            && o.sub.is_none()
        {
            o.sub = Some(text.to_string());
        } else if o.argument.is_none() {
            o.argument = Some(text.to_string());
        } else if matches!(
            (o.command.as_str(), o.sub.as_deref()),
            ("repo", Some("add" | "set-ca")) | ("config", Some("set"))
        ) && o.extra.is_none()
        {
            o.extra = Some(text.to_string());
        } else {
            return Err("too many arguments".to_string());
        }
    }
    // Some(true): argument required, Some(false): none, None: optional.
    let wants = match o.command.as_str() {
        "install" | "remove" | "info" | "fetch-recipe" | "owns" | "files" | "verify" | "mark-explicit"
        | "mark-dependency" | "protect" | "unprotect" | "deps" | "rdeps" | "graph"
        | "versions" | "current" | "use" | "pin" | "unpin" | "build" | "package" => Some(true),
        "check" | "autoremove" | "history" | "clean" | "outdated" | "lock" | "unlock" | "doctor" => Some(false),
        "export" | "import" => Some(true),
        "list" | "update" | "rollback" | "upgrade" => None,
        "search" => Some(true),
        "repo" => match o.sub.as_deref() {
            Some("list") => Some(false),
            Some("add" | "remove" | "set-mirrors" | "set-ca") => Some(true),
            Some("update") => None,
            _ => {
                return Err(
                    "repo needs list, add NAME URL --root-sha256 HEX, remove NAME, set-mirrors NAME [--mirror URL ...], set-ca NAME FILE or update [NAME]"
                        .to_string(),
                )
            }
        },
        "transaction" => match o.sub.as_deref() {
            Some("list") => Some(false),
            _ => return Err("transaction needs list".to_string()),
        },
        "cache" => match o.sub.as_deref() {
            Some("clean") => Some(false),
            _ => return Err("cache needs clean".to_string()),
        },
        "profile" => match o.sub.as_deref() {
            Some("list") => Some(false),
            Some("create" | "remove") => Some(true),
            _ => return Err("profile needs list, create NAME or remove NAME".to_string()),
        },
        "env" => match o.sub.as_deref() {
            Some("shell") => Some(true),
            _ => {
                return Err(
                    "env needs shell NAME (an environment is a named profile: spam profile create NAME, spam install ... --profile NAME)"
                        .to_string(),
                )
            }
        },
        "config" => match o.sub.as_deref() {
            None => Some(false),
            Some("set") => Some(true),
            _ => return Err("config takes no argument (show the settings) or set KEY VALUE".to_string()),
        },
        "completion" => {
            return Err("completion must come directly after spam: spam completion WORD...".to_string())
        }
        _ => return Err("missing or unknown command".to_string()),
    };
    if o.user && o.system {
        return Err("--user and --system cannot be combined".to_string());
    }
    if wants.is_some_and(|w| w != o.argument.is_some()) {
        return Err("wrong number of arguments".to_string());
    }
    let argument = o.argument.as_deref().unwrap_or("");
    if o.fix && o.command != "doctor" {
        return Err("--fix is only valid for doctor".to_string());
    }
    if o.command == "doctor" && o.profile.is_some() {
        return Err("spam doctor checks every profile of the scope: --profile does not apply".to_string());
    }
    if o.command == "env" {
        if o.profile.is_some() {
            return Err("spam env shell NAME names the profile: --profile does not apply".to_string());
        }
        if !scope::valid_profile(argument) {
            return Err("invalid profile name".to_string());
        }
        if o.json && !o.dry {
            return Err("--json requires --dry-run for env shell (the shell's own output follows)".to_string());
        }
    }
    if o.command == "profile" {
        if o.profile.is_some() {
            return Err("--profile cannot be combined with spam profile".to_string());
        }
        if o.argument.is_some() && !scope::valid_profile(argument) {
            return Err("invalid profile name".to_string());
        }
    }
    if o.command == "cache" && o.profile.is_some() {
        return Err("the cache belongs to the scope, not a profile: --profile does not apply".to_string());
    }
    repository_arguments(&o)?;
    if o.command == "rollback" && o.argument.is_some() && !database::generation(argument) {
        return Err("rollback takes a state ID from spam history (g- and 32 lowercase hex digits)".to_string());
    }
    config_arguments(&o)?;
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
    if o.source_install || o.binary {
        if o.command != "install" || (o.source_install && o.binary) {
            return Err("choose one of --build or --binary with install".to_string());
        }
        if archive_path(argument) || !o.candidates.is_empty() || o.key.is_some() {
            return Err("--build and --binary require a repository package name without --key or --with".to_string());
        }
        if o.source_install && (o.dry || o.install_after || o.system) {
            return Err("install --build does not accept --dry-run, --install or --system".to_string());
        }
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
    let building = o.command == "build" || o.source_install;
    if o.recipe && o.command != "package" {
        return Err("--recipe requires package".to_string());
    }
    if o.command == "fetch-recipe" && o.profile.is_some() {
        return Err("--profile does not apply to fetch-recipe".to_string());
    }
    if !building && o.command != "package" && (o.sign_key.is_some() || (o.output.is_some() && o.command != "fetch-recipe")) {
        return Err("--sign-key requires build or package; --output requires build, package or fetch-recipe".to_string());
    }
    if !building && (!o.build_options.is_empty() || o.no_cache || o.install_after || o.time_limit.is_some()) {
        return Err("--option, --no-cache, --install and --time-limit require build".to_string());
    }
    if (building || o.command == "package") && o.sign_key.is_none() {
        let command = if o.source_install { "install --build" } else { &o.command };
        return Err(format!("{} needs --sign-key FILE (owners' decision, D-112)", command));
    }
    if o.command == "build" && o.profile.is_some() && !o.install_after {
        return Err("--profile with build requires --install".to_string());
    }
    if o.command == "package" && (o.root.is_some() || o.profile.is_some() || o.user || o.system) {
        return Err("--root, --profile, --user and --system do not apply to package".to_string());
    }
    if o.command != "list" && o.filter.is_some() {
        return Err("list filters require list".to_string());
    }
    if o.dry
        && !is_mutation(&o.command)
        && o.command != "env"
        && !matches!(o.sub.as_deref(), Some("create" | "remove" | "clean"))
    {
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
            let m = repo_config::mirror(m, repo_config::is_https(m)).map_err(|r| r.message().to_string())?;
            if seen.contains(&m) {
                return Err("a mirror is given twice".to_string());
            }
            seen.push(m);
        }
        if seen.len() > repo_config::MAX_MIRRORS {
            return Err("at most 8 mirrors per repository".to_string());
        }
        // D-120: one scheme per repository (checked against its URL when the
        // command runs).
        if seen.iter().any(|m| repo_config::is_https(m)) && seen.iter().any(|m| repo_config::is_http(m)) {
            return Err("mirrors may not mix http:// and https://".to_string());
        }
    }
    if o.ca.is_some() && !add && o.command != "build" && !o.source_install {
        return Err("--ca is only valid for repo add or build (to change a repository's CA file: repo set-ca NAME FILE)".to_string());
    }
    if o.command == "repo" && o.sub.as_deref() == Some("set-ca") && o.extra.is_none() {
        return Err("repo set-ca needs NAME FILE: the repository and its new CA file (PEM)".to_string());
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
        let refused = |r: repo_config::Refused| r.message().to_string();
        let url = repo_config::location(url).map_err(refused)?;
        repo_config::mirrors(&url, &o.mirrors).map_err(refused)?;
        // D-120: no CA certificates are shipped and there is no default, so an
        // https:// repository needs its own CA file, and nothing else takes one.
        match (repo_config::is_https(&url), o.ca.is_some()) {
            (true, false) => {
                return Err("an https:// repository needs --ca FILE: the CA certificates (PEM) its servers are verified against; no CA certificates are shipped and there is no default".to_string())
            }
            (false, true) => {
                return Err("--ca is only for an https:// repository URL (an http:// or local repository is not reached over TLS)".to_string())
            }
            _ => {}
        }
        let hex = o.root_sha256.as_deref().ok_or(
            "repo add requires --root-sha256 HEX: the SHA-256 of a root metadata file obtained from a trusted place",
        )?;
        if repo_config::digest(hex).is_none() {
            return Err("--root-sha256 must be 64 lowercase hex digits".to_string());
        }
    }
    Ok(())
}
/// The rules of `spam config [set KEY VALUE]` (D-132).
fn config_arguments(o: &Options) -> core::result::Result<(), String> {
    if o.command != "config" {
        return Ok(());
    }
    if o.profile.is_some() {
        return Err("settings belong to the configuration files, not a profile: --profile does not apply".to_string());
    }
    if o.dry {
        return Err("--dry-run is not available for spam config".to_string());
    }
    if o.sub.as_deref() != Some("set") {
        return Ok(());
    }
    if o.root.is_some() {
        return Err(
            "spam config set does not apply with --root: a state chosen with --root reads no configuration file"
                .to_string(),
        );
    }
    let key = o.argument.as_deref().unwrap_or("");
    if config::index(key).is_none() {
        return Err(format!(
            "unknown setting {} (spam config knows {})",
            crate::display::line(key),
            config::known()
        ));
    }
    let value = o.extra.as_deref().ok_or("config set needs KEY VALUE")?;
    config::value(value).map(|_| ())
}
/// Commands that may download (D-132): they read the configuration files first.
fn downloads(o: &Options) -> bool {
    match o.command.as_str() {
        "repo" => matches!(o.sub.as_deref(), Some("add" | "update")),
        // upgrade and import fetch archives from the repositories as install NAME
        // does; build fetches its sources and its build dependencies (D-133, D-139).
        "update" | "upgrade" | "import" | "build" | "fetch-recipe" => true,
        "install" => !archive_path(o.argument.as_deref().unwrap_or("")) && o.candidates.is_empty(),
        _ => false,
    }
}
/// An install argument naming a local archive rather than NAME[@VERSION].
fn archive_path(argument: &str) -> bool {
    argument.contains('/') || argument.ends_with(".slpkg")
}
/// Whether the command line `args` (with the program name) reads the
/// configuration files and applies their limits before it runs: exactly the
/// commands that may download ([`downloads`], D-132). A command line that does
/// not parse is an error; publishing commands never download.
pub fn reads_configuration(args: &[&[u8]]) -> core::result::Result<bool, String> {
    validate_arguments(args)?;
    if crate::publish_cli::wants(args) {
        return Ok(false);
    }
    parse(args.iter().copied()).map(|o| downloads(&o))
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
            | "rollback"
            | "clean"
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
    } else if human.is_empty() {
        Ok(())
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
        "config" => o.sub.is_none(),
        // `build` writes the scope's build cache (and installs with --install).
        "update" | "cache" | "build" => false,
        "doctor" => !o.fix,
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
/// The CA file of `repo add` or `build --ca FILE`: read under the rules of a
/// trusted `--key` file (no symbolic link in the path, every ancestor and the
/// file owned by root or the caller and not writable by group or others, a
/// single-link regular file), at most sloptls's 4 MiB, and parsed as PEM
/// certificates (D-115: a malformed file is refused with its line; a
/// certificate sloptls cannot use is skipped and named in a warning; a file
/// with no usable certificate is refused).
fn read_ca(path: &str) -> Result<repo_cli::CaFile> {
    let refused = |why: String| repos::error("ca", format!("the CA file {} cannot be used: {}", path, why));
    let bytes = fs::read_external(path, repos::MAX_CA, true).map_err(|e| {
        refused(match e {
            Error::Io(n) => fs::errno_text(n).to_string(),
            Error::Invalid("file exceeds limit" | "expected a bounded single-link regular file") => {
                "it must be a single-link regular file of at most 4 MiB".to_string()
            }
            Error::Invalid(m) => m.replace("key", "CA").to_string(),
            _ => "it cannot be read safely".to_string(),
        })
    })?;
    let (anchors, skipped) = sloptls::TrustAnchors::from_pem(&bytes).map_err(|e| refused(repos::ca_error(&e)))?.into_parts();
    // D-115 fix round 2: a certificate the parser refuses is skipped, never
    // dropped silently: each is a warning of `repo add`.
    let skipped = skipped
        .iter()
        .map(|s| format!("{}:{}: certificate skipped: {}", path, s.line, s.kind.message()))
        .collect();
    Ok(repo_cli::CaFile { bytes, anchors: alloc::rc::Rc::new(anchors), skipped })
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
/// `tls_warnings`: an install's refused-certificate warnings (D-120, owners'
/// answer 184.b), a member of its JSON document only; the text output has
/// shown them on standard error already. `None` for the other commands.
fn transaction_output(
    o: &Options,
    db: &Database,
    target: &Target,
    changed: bool,
    plan: Json,
    tls_warnings: Option<&[String]>,
) -> Result<()> {
    let (value, human) = transaction_answer(o, db, target, changed, plan, None);
    output(o, with_tls_warnings(value, tls_warnings), &human)
}
/// The result of a transaction: the JSON object and the human summary line;
/// `operation` replaces the summary's default text `COMMAND ARGUMENT`.
fn transaction_answer(
    o: &Options,
    db: &Database,
    target: &Target,
    changed: bool,
    plan: Json,
    operation: Option<String>,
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
    let operation = operation.unwrap_or_else(|| {
        if o.command == "build" {
            "install".to_string()
        } else {
            format!("{} {}", o.command, o.argument.as_deref().unwrap_or(""))
        }
    });
    let summary = if o.dry {
        format!("would {}", operation)
    } else if changed {
        format!("{} complete", operation)
    } else {
        "no change".to_string()
    };
    (value, crate::display::line(&format!("{}; active files: {}", summary, path)))
}
/// Add `tls_warnings` (see `transaction_output`) when there are some to add.
fn with_tls_warnings(value: Json, tls_warnings: Option<&[String]>) -> Json {
    match tls_warnings {
        Some(warnings) => with_field(value, "tls_warnings", Json::Array(warnings.iter().map(|w| text(w)).collect())),
        None => value,
    }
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
        let line = crate::display::line(&format!(
            "recommended by {}: {} ({})",
            r.package,
            r.requirement,
            if r.installed { "installed" } else { "not installed" }
        ));
        human.push_str(&format!("\n{}", line));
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
        warnings: !o.json,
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
    let (value, mut human) = transaction_answer(o, &db, target, changed, plan, None);
    let held: Vec<&crate::upgrade::Row> = up
        .rows
        .iter()
        .filter(|r| r.status.held() && name.is_none_or(|n| n == r.name))
        .collect();
    let mut lines = up.repositories.1.clone();
    for s in &up.steps {
        lines.push(crate::display::line(&format!(
            "upgrade {} {} -> {} (repository {})",
            s.name, s.from, s.to, s.repository
        )));
    }
    for k in &up.kept {
        lines.push(crate::display::line(&format!("keep {}", k.message)));
    }
    for r in &held {
        lines.push(crate::display::line(&format!(
            "held {}: {}",
            r.name,
            r.message.as_deref().unwrap_or("")
        )));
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
fn apply(o: &Options, target: &Target, planned: Prepared, hook: Hook, extra: Option<(&str, Json, String)>) -> Result<()> {
    let (value, human) = answer(o, target, planned, hook, extra)?;
    output(o, value, &human)
}
/// `apply` without the printing: the answer as JSON and as text.
fn answer(
    o: &Options,
    target: &Target,
    mut planned: Prepared,
    hook: Hook,
    extra: Option<(&str, Json, String)>,
) -> Result<(Json, String)> {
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
    let (mut value, mut human) = transaction_answer(o, &planned.db, target, changed, plan, None);
    // install's TLS warnings (184.b), also in build --install's `install` member.
    if matches!(o.command.as_str(), "install" | "build") {
        value = with_tls_warnings(value, Some(&planned.tls_warnings));
    }
    if let Some((key, field, line)) = extra {
        value = with_field(value, key, field);
        human = format!("{}\n{}", crate::display::line(&line), human);
    }
    Ok(with_recommendations(value, human, &recommended))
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
        let (value, human) = transaction_answer(o, &db, target, false, Json::Array(Vec::new()), None);
        let value = with_field(value, "imported", names);
        return output(
            o,
            value,
            &format!("{} lists no package; nothing to import\n{}", crate::display::line(path), human),
        );
    }
    let downloads = crate::repo_install::Downloads {
        progress: if o.json { None } else { crate::progress::stderr_terminal() },
        warnings: !o.json,
        hook,
    };
    let planned = crate::import::plan(target, &wanted, o.dry, downloads)?;
    let line = crate::display::line(&format!("import of {} package(s) listed in {}", wanted.len(), path));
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
    let human = crate::display::line(&format!(
        "exported {} explicitly installed package version(s) of profile {} to {}{}",
        names.len(),
        target.profile,
        path,
        if names.is_empty() { String::new() } else { format!(": {}", names.join(", ")) }
    ));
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
    let human = crate::display::line(&if o.dry {
        format!("would {}", what)
    } else {
        format!("{} (done)", what)
    });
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
            let rows = profile::list(target).map_err(|e| match e {
                Error::TooManyEntries(_) => crate::repos::error("invalid", format!("{}; nothing was changed", message(&e))),
                other => other,
            })?;
            let human = rows
                .iter()
                .map(|r| {
                    crate::display::line(&format!(
                        "{} {} package(s){}",
                        r.name,
                        r.packages,
                        if r.name == scope::DEFAULT { " active" } else { "" }
                    ))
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
    output(o, value, &crate::display::line(&summary))
}
/// `spam config` and `spam config set KEY VALUE` (config.rs, D-132).
fn configuration(o: &Options, target: &Target, home: Option<&str>, hook: Hook) -> Result<()> {
    if o.sub.as_deref() == Some("set") {
        let key = o.argument.as_deref().unwrap_or("");
        let index = config::index(key).ok_or(Error::Invalid("unknown setting"))?;
        let value = config::value(o.extra.as_deref().unwrap_or("")).map_err(|m| Error::Repo("invalid", m))?;
        let done = config::set(target.kind, home, index, value, hook)?;
        let previous = done.previous.map_or(Json::Null, |v| Json::from_u64(u64::from(v)));
        let value_json = Json::from_u64(u64::from(value));
        let json = database::object(&[
            ("ok", Json::Bool(true)),
            ("changed", Json::Bool(done.changed)),
            ("file", text(&done.path)),
            ("key", text(key)),
            ("value", value_json),
            ("previous", previous),
            ("removed", Json::Array(done.removed.iter().map(|r| text(r)).collect())),
            ("scope", text(target.kind.text())),
        ]);
        // Each line escaped whole (a path may hold a line break, D-132).
        let mut human = crate::display::line(&if done.changed {
            format!(
                "{} = {} in {}{}",
                key,
                value,
                done.path,
                match done.previous {
                    Some(v) => format!(" (was {})", v),
                    None => " (the file did not set it before)".to_string(),
                }
            )
        } else {
            format!("no change: {} is already {} in {}", key, value, done.path)
        });
        if !done.removed.is_empty() {
            let removed = format!("removed interrupted writes: {}", done.removed.join(", "));
            human = format!("{}\n{}", human, crate::display::line(&removed));
        }
        return output(o, json, &human);
    }
    let report = config::load(target.kind, o.root.is_some(), home);
    let path_of = |source: config::Source| {
        report.files.iter().find(|(p, _)| p.source == source).map(|(p, _)| p.path.as_str()).unwrap_or("")
    };
    let mut rows = Vec::new();
    let mut lines = Vec::new();
    for (i, setting) in config::SETTINGS.iter().enumerate() {
        let (value, source) = (report.effective.values[i], report.effective.sources[i]);
        rows.push(database::object(&[
            ("key", text(setting.key)),
            ("value", Json::from_u64(u64::from(value))),
            ("source", text(source.text())),
            ("default", Json::from_u64(u64::from(setting.default))),
        ]));
        // Each line escaped whole: a path may hold a line break (D-132).
        lines.push(crate::display::line(&match source {
            config::Source::Default => format!("{} = {} (default; {})", setting.key, value, setting.about),
            s => format!("{} = {} ({} file {}; {})", setting.key, value, s.text(), path_of(s), setting.about),
        }));
    }
    let mut files = Vec::new();
    for (place, read) in &report.files {
        let (status, error) = match read {
            config::Read::Missing => ("missing", None),
            config::Read::Values(_) => ("read", None),
            config::Read::Broken(m) => ("invalid", Some(m.as_str())),
        };
        files.push(database::object(&[
            ("path", text(&place.path)),
            ("source", text(place.source.text())),
            ("status", text(status)),
            ("error", error.map_or(Json::Null, text)),
        ]));
        lines.push(crate::display::line(&match error {
            None => format!("{} file {}: {}", place.source.text(), place.path, status),
            Some(m) => format!("{} file {}: cannot be used: {}", place.source.text(), place.path, m),
        }));
    }
    if o.root.is_some() {
        lines.push("with --root DIR no configuration file is read: every setting has its default".to_string());
    }
    let broken = report.broken().map(str::to_string);
    let json = database::object(&[
        ("ok", Json::Bool(broken.is_none())),
        ("files", Json::Array(files)),
        ("settings", Json::Array(rows)),
        ("scope", text(target.kind.text())),
    ]);
    output(o, json, &lines.join("\n"))?;
    broken.map_or(Ok(()), |m| Err(config::refusal(&m)))
}
/// What `spam build` and `spam package` print about the package.
fn built_answer(b: &build::Built, verb: &str, kind: Option<&'static str>) -> (Vec<(&'static str, Json)>, String) {
    let mut fields = alloc::vec![
        ("ok", Json::Bool(true)),
        ("name", text(&b.name)),
        ("version", text(&b.version)),
        ("architecture", text(&b.architecture)),
        ("sha256", text(&b.sha256)),
        ("cached", Json::Bool(b.cached)),
        ("public_key", text(&database::hex(&b.public_key))),
    ];
    let shown = if let Some(kind) = kind {
        fields.push((kind, text(&b.path)));
        b.path.clone()
    } else {
        format!("{} {}", b.name, b.version)
    };
    let first = crate::display::line(&format!(
        "{} {}{}",
        verb,
        shown,
        if b.cached { " (reused from the build cache)" } else { "" }
    ));
    let human = format!(
        "{}\nsha256: {}\nverify with public key: {}",
        first,
        b.sha256,
        database::hex(&b.public_key)
    );
    if verb != "built" {
        return (fields, human);
    }
    // The build dependencies shown at /deps/NAME (D-139); names and versions
    // passed the signed metadata's checks.
    let list = b
        .dependencies
        .iter()
        .map(|d| {
            database::object(&[
                ("name", text(&d.name)),
                ("version", text(&d.version)),
                ("repository", text(&d.repository)),
                ("sha256", text(&database::hex(&d.sha256))),
            ])
        })
        .collect();
    fields.push(("build_dependencies", Json::Array(list)));
    let mut human = human;
    for d in &b.dependencies {
        let line = crate::display::line(&format!(
            "build dependency: {}@{} from repository {} at {}/{}",
            d.name,
            d.version,
            d.repository,
            build::DEPS_INSIDE,
            d.name
        ));
        human.push_str(&format!("\n{}", line));
    }
    (fields, human)
}
/// `spam build` and `spam package` (D-133).
fn build_command(o: &Options, hook: Hook, runner: Runner) -> Result<()> {
    if fs::uid() == 0 {
        return Err(Error::Permission(format!(
            "spam {} refuses to run as root (owners' decision, D-112): run it as an ordinary user",
            o.command
        )));
    }
    let argument = o.argument.as_deref().unwrap_or("");
    let sign_key = o.sign_key.as_deref().unwrap_or("");
    let output_dir = o.output.as_deref().unwrap_or(".");
    if o.command == "package" {
        let (built, kind) = if o.recipe {
            (build::package_recipe(argument, output_dir, sign_key, hook)?, "recipe")
        } else {
            (build::package_tree(argument, output_dir, sign_key, hook)?, "package")
        };
        let (fields, human) = built_answer(&built, "packaged", Some(kind));
        return output(o, database::object(&fields), &human);
    }
    let target = target(o)?;
    // As in `execute`: the configuration files before anything is opened.
    if downloads(o) {
        config::apply(target.kind, o.root.is_some(), fs::environment("HOME").as_deref())?;
    }
    let ca = o.ca.as_deref().map(read_ca).transpose()?;
    let request = build::Request {
        source_anchors: ca.as_ref().map(|file| file.anchors.clone()),
        recipe: argument,
        state: &target.state,
        output: output_dir,
        options: &o.build_options,
        sign_key,
        no_cache: o.no_cache,
        seconds: o.time_limit.unwrap_or(build::DEFAULT_SECONDS),
        progress: if o.json { None } else { crate::progress::stderr_terminal() },
        warnings: !o.json,
    };
    let named = o.source_install || (!argument.contains('/') && !matches!(argument, "." | ".."));
    let temporary = o.source_install && o.output.is_none();
    let staged;
    let local;
    let mut origin = None;
    let built = if named {
        build::check_identity()?;
        staged = repo_cli::with_recipe(&target, &Spec::parse(argument)?, |repository, recipe, _, verified, warnings| {
            origin = Some((repository.to_string(), recipe.to_json(), warnings.to_vec()));
            build::from_repository(&request, verified, runner, hook, temporary)
        })?;
        &staged.built
    } else {
        local = build::build(&request, runner, hook)?;
        &local
    };
    let (mut fields, mut human) = built_answer(built, "built", (!temporary).then_some("package"));
    if let Some((repository, recipe, warnings)) = origin {
        fields.push(("recipe_repository", text(&repository)));
        fields.push(("recipe", recipe));
        fields.push(("recipe_warnings", Json::Array(warnings.iter().map(|w| text(w)).collect())));
        human.push_str(&format!("\nrecipe repository: {}", repository));
        for warning in warnings {
            human.push_str(&format!("\nwarning: {}", crate::display::line(&warning)));
        }
    }
    if let Some(file) = ca {
        for warning in &file.skipped {
            human.push_str(&format!("\nwarning: {}", crate::display::line(warning)));
        }
        fields.push(("source_ca_warnings", Json::Array(file.skipped.iter().map(|w| text(w)).collect())));
    }
    if o.install_after || o.source_install {
        let request = if named {
            Request::Built(built.path.clone(), built.sha256.clone())
        } else {
            Request::File(built.path.clone())
        };
        let (value, text) = install(o, &target, &request, Some(&built.public_key), hook)?;
        fields.push(("install", value));
        human = format!("{}\n{}", human, text);
    }
    output(o, database::object(&fields), &human)
}
/// Plan and commit an install; its answer as JSON and as text (`apply`'s,
/// with the lock rule, recommendations and TLS warnings).
fn install(o: &Options, target: &Target, request: &Request, key: Option<&[u8; 32]>, hook: Hook) -> Result<(Json, String)> {
    let planned = Prepared::prepare(
        target,
        request,
        &o.candidates,
        key,
        o.optional,
        o.dry,
        crate::repo_install::Downloads {
            progress: if o.json { None } else { crate::progress::stderr_terminal() },
            warnings: !o.json,
            hook,
        },
    )?;
    answer(o, target, planned, hook, None)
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
            let ca = o.ca.as_deref().map(read_ca).transpose()?;
            (repo_cli::add(target, argument.unwrap_or(""), &url, &mirrors, ca.as_ref(), &digest, hook)?, None)
        }
        ("repo", Some("remove")) => (repo_cli::remove(target, argument.unwrap_or(""), o.forget, hook)?, None),
        ("repo", Some("set-mirrors")) => (repo_cli::set_mirrors(target, argument.unwrap_or(""), &o.mirrors, hook)?, None),
        ("repo", Some("set-ca")) => {
            let ca = read_ca(o.extra.as_deref().unwrap_or(""))?;
            (repo_cli::set_ca(target, argument.unwrap_or(""), &ca, hook)?, None)
        }
        _ => repo_cli::update(target, argument, hook)?,
    };
    output(o, answer.0, &answer.1)?;
    failure.map_or(Ok(()), Err)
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
            if changed {
                // The lock rule (D-135) that publish applies, also for
                // --dry-run, so the dry run refuses what the rollback would.
                crate::lockfile::guard(s.home(), target.policy(), &s.lock_path(), &s.db, &planned)?;
            }
            let links = if changed { s.link_plan(&planned)? } else { None };
            let plan = full_plan(&s.db, &planned, links.as_ref());
            show_plan(o, &plan)?;
            if changed && !o.dry {
                s.publish(planned.clone(), hook)?;
            }
            let (value, human) = transaction_answer(
                o,
                if o.dry { &planned } else { &s.db },
                target,
                changed,
                plan,
                Some(format!("rollback to {}", restored)),
            );
            output(o, with_field(value, "restored", text(&restored)), &human)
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
                let line = crate::display::line(&format!(
                    "not removed (not states listed by spam history): {}",
                    cleanup.unlisted.join(", ")
                ));
                human = format!("{}\n{}", human, line);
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
                lines.push(crate::display::line(&format!(
                    "{}{} {} package(s): {}{}",
                    state.id,
                    if state.id == current { " (current)" } else { "" },
                    packages,
                    listed,
                    note
                )));
            }
            if lines.is_empty() {
                lines.push(crate::display::line(&format!(
                    "no package states in profile {}",
                    target.profile
                )));
            }
            output(o, value, &lines.join("\n"))
        }
    }
}
/// `spam doctor [--fix [--yes]]` (D-136): print the report, then fail when
/// problems remain (code `problems`) or when `--fix` lacks `--yes` (`confirm`,
/// nothing changed).
fn doctor(o: &Options, target: &Target, hook: Hook) -> Result<()> {
    let apply = o.fix && o.yes;
    let report = doctor::run(target, apply, hook)?;
    let finding = |f: &doctor::Finding| {
        database::object(&[
            ("area", text(f.area)),
            ("name", text(&f.name)),
            ("code", text(&f.code)),
            ("message", text(&f.message)),
            ("fix", f.fix.as_deref().map_or(Json::Null, text)),
            ("remedy", f.remedy.as_deref().map_or(Json::Null, text)),
            ("fixed", Json::Bool(f.fixed)),
        ])
    };
    let remaining = report.remaining();
    let repairable = report.repairable();
    let value = database::object(&[
        ("ok", Json::Bool(remaining == 0)),
        ("fix", Json::Bool(apply)),
        ("problems", Json::Array(report.findings.iter().map(finding).collect())),
        ("remaining", Json::from_u64(remaining as u64)),
        ("repairable", Json::from_u64(repairable as u64)),
        ("notes", Json::Array(report.notes.iter().map(|n| text(n)).collect())),
        (
            "profiles",
            Json::Array(
                report
                    .profiles
                    .iter()
                    .map(|(n, p)| database::object(&[("name", text(n)), ("packages", Json::from_u64(*p as u64))]))
                    .collect(),
            ),
        ),
        ("repositories", Json::Array(report.repositories.iter().map(|n| text(n)).collect())),
        ("read_only", Json::Bool(report.read_only)),
        ("scope", text(target.kind.text())),
        ("state", text(&target.shown_state())),
    ]);
    // Every interpolated text is one escaped line, so a line break in a state
    // name can never start a forged line of the report.
    let one = crate::display::line;
    let mut human = format!(
        "doctor: {} scope at {}: {} profile(s), {} repositor{} checked",
        target.kind.text(),
        one(&target.shown_state()),
        report.profiles.len(),
        report.repositories.len(),
        if report.repositories.len() == 1 { "y" } else { "ies" }
    );
    for f in &report.findings {
        let what = if f.name.is_empty() { f.area.to_string() } else { format!("{} {}", f.area, f.name) };
        human.push_str(&format!(
            "\n{}: {}: {}: {}",
            if f.fixed { "fixed" } else { "problem" },
            one(&what),
            one(&f.code),
            one(&f.message)
        ));
        match (&f.fix, &f.remedy) {
            (Some(fix), _) if f.fixed => human.push_str(&format!("\n  repaired: {}", one(fix))),
            (Some(fix), Some(remedy)) => {
                human.push_str(&format!("\n  spam doctor --fix --yes would: {}; {}", one(fix), one(remedy)))
            }
            (Some(fix), None) => human.push_str(&format!("\n  spam doctor --fix --yes would: {}", one(fix))),
            (None, Some(remedy)) => human.push_str(&format!("\n  not repaired by spam doctor --fix; {}", one(remedy))),
            (None, None) => human.push_str("\n  not repaired by spam doctor --fix"),
        }
    }
    for n in &report.notes {
        human.push_str(&format!("\nnote: {}", one(n)));
    }
    if report.read_only {
        human.push_str("\nread-only check of the system scope: nothing can be repaired (only root can repair it)");
    }
    human.push_str(&if remaining == 0 {
        "\ndoctor: PASS".to_string()
    } else {
        format!("\ndoctor: {} problem(s), {} repairable by spam doctor --fix --yes", remaining, repairable)
    });
    output(o, value, &human)?;
    if o.fix && !o.yes && repairable > 0 {
        return Err(Error::Confirm(format!(
            "spam doctor --fix repairs the {} problem(s) shown only with --yes; nothing was changed",
            repairable
        )));
    }
    if remaining > 0 {
        return Err(Error::Repo(
            "problems",
            format!(
                "{} problem(s) remain ({} repairable by spam doctor --fix --yes); see the report",
                remaining, repairable
            ),
        ));
    }
    Ok(())
}
/// `spam env shell NAME [--dry-run]` (D-136): replace this process with the
/// shell (checkpoint `exec` just before), or show what it would run.
fn env_shell(o: &Options, target: &Target, hook: Hook) -> Result<()> {
    let name = o.argument.as_deref().unwrap_or("");
    let current = env_shell::current();
    let launch = env_shell::plan(target, name, &current)?;
    if o.dry {
        let value = database::object(&[
            ("ok", Json::Bool(true)),
            ("dry_run", Json::Bool(true)),
            ("profile", text(&launch.profile)),
            ("scope", text(target.kind.text())),
            ("shell", text(&launch.shell)),
            ("argv", Json::Array(launch.argv.iter().map(|a| text(a)).collect())),
            ("path", text(&launch.bin)),
            (
                "environment",
                database::object(&[
                    ("PATH", text(&launch.path)),
                    (env_shell::MARKER, text(&launch.profile)),
                ]),
            ),
        ]);
        let human = crate::display::line(&format!(
            "would start {} with PATH={} and {}={}",
            launch.shell,
            launch.path,
            env_shell::MARKER,
            launch.profile
        ));
        return output(o, value, &human);
    }
    errln!(
        "spam: starting {} with profile {}'s programs first in PATH ({}); exit the shell to leave",
        crate::display::line(&launch.shell),
        crate::display::line(&launch.profile),
        crate::display::line(&launch.bin)
    )
    .map_err(|e| Error::Io(e.0))?;
    hook("exec")?;
    Err(env_shell::exec(&launch))
}
/// `spam cache clean` (cache_clean.rs, D-138). With something to remove it
/// needs `--yes`, also for a dry run, as `profile remove` does on this version.
fn cache_clean(o: &Options, target: &Target, hook: Hook) -> Result<()> {
    let cleaning = cache_clean::prepare(target, o.dry, hook)?;
    let count = cleaning.entries.len();
    let bytes = cleaning.bytes();
    if count > 0 && !o.yes {
        return Err(Error::Confirm(format!(
            "spam cache clean would remove {} file(s) ({} bytes) from {}; cached builds must be rebuilt; an install fetches a removed archive again from its repository, which may no longer serve it; pass --yes to remove them (spam cache clean --dry-run --yes lists them)",
            count, bytes, cleaning.path
        )));
    }
    let plan = cleaning.changes();
    show_plan(o, &plan)?;
    let changed = count > 0;
    if changed && !o.dry {
        cleaning.apply(hook)?;
    }
    let value = database::object(&[
        ("plan", plan),
        ("ok", Json::Bool(true)),
        ("changed", Json::Bool(changed && !o.dry)),
        ("dry_run", Json::Bool(o.dry)),
        ("would_change", Json::Bool(changed)),
        ("files", Json::from_u64(count as u64)),
        ("bytes", Json::from_u64(bytes)),
        ("path", text(&cleaning.path)),
        ("scope", text(target.kind.text())),
    ]);
    let summary = crate::display::line(&if !changed {
        format!("no change: {} holds nothing to remove", cleaning.path)
    } else if o.dry {
        format!("would remove {} file(s) ({} bytes) from {}", count, bytes, cleaning.path)
    } else {
        format!("cache clean complete: removed {} file(s) ({} bytes) from {}", count, bytes, cleaning.path)
    });
    output(o, value, &summary)
}
fn execute(o: &Options, hook: Hook, runner: Runner) -> Result<()> {
    if o.command == "help" {
        return output(o, text(HELP), HELP);
    }
    if o.command == "version" {
        return output(o, text("spam 0.1.0"), "spam 0.1.0");
    }
    if o.command == "build" || o.command == "package" || o.source_install {
        return build_command(o, hook, runner);
    }
    let target = target(o)?;
    if o.command == "profile" {
        return profiles(o, &target, hook);
    }
    let home = fs::environment("HOME");
    if o.command == "config" {
        return configuration(o, &target, home.as_deref(), hook);
    }
    // Before anything is opened or locked: a file that cannot be used refuses
    // the command, and the configured time limits are in place for it.
    if downloads(o) {
        config::apply(target.kind, o.root.is_some(), home.as_deref())?;
    }
    if matches!(o.command.as_str(), "repo" | "update" | "search") {
        return repositories(o, &target, hook);
    }
    if matches!(o.command.as_str(), "history" | "transaction" | "rollback" | "clean") {
        return history(o, &target, hook);
    }
    if o.command == "doctor" {
        return doctor(o, &target, hook);
    }
    if o.command == "env" {
        return env_shell(o, &target, hook);
    }
    if o.command == "cache" {
        return cache_clean(o, &target, hook);
    }
    let argument = o.argument.as_deref().unwrap_or("");
    if o.command == "fetch-recipe" {
        let (value, human) = repo_cli::fetch_recipe(&target, &Spec::parse(argument)?, o.output.as_deref().unwrap_or("."))?;
        return output(o, value, &human);
    }
    if o.command == "install" {
        let key = match &o.key {
            Some(path) => Some(trusted_key(path)?),
            None => None,
        };
        let request = if o.binary {
            Request::Binary(Spec::parse(argument)?)
        } else if archive_path(argument) {
            Request::File(argument.to_string())
        } else {
            Request::Package(Spec::parse(argument)?)
        };
        let (value, human) = install(o, &target, &request, key.as_ref(), hook)?;
        return output(o, value, &human);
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
            return transaction_output(o, &db, &target, false, Json::Array(Vec::new()), None);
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
            None,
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
                // D-130: whether its repository still offers it, and why not.
                Ok(answer) if o.command == "info" => repo_cli::annotate(&target, answer)?,
                other => other?,
            }
        }
        "check" => {
            let mut report = links::Report::default();
            let mut pending = false;
            if let Some(s) = &store {
                s.audit()?;
                s.audit_store()?;
                if reader {
                    pending = s.pending_pointer()?;
                } else {
                    report = s.repair_links()?;
                }
            } else {
                store::audit_scope_store(&target, _held.0.as_ref())?;
            }
            // The scope's repositories and cache: a writer removes interrupted
            // `.tmp-` writes; damaged entries fail the check (D-114).
            let found = repo_cli::check(&target, !reader, store::no_fault)?;
            let mut removed = if reader { Vec::new() } else { found };
            // Owners' answer 155.b of D-130: installed packages their repository
            // no longer offers are reported (they stay installed; check passes).
            let gone = repo_cli::gone(&target, &db)?;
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
                let line = crate::display::line(&format!(
                    "removed interrupted writes: {}",
                    removed.join(", ")
                ));
                human = format!("{}\n{}", human, line);
            }
            if !report.repaired.is_empty() {
                let line = crate::display::line(&format!(
                    "repaired executable links: {}",
                    report.repaired.join(", ")
                ));
                human = format!("{}\n{}", human, line);
            }
            if !report.released.is_empty() {
                let names: Vec<String> =
                    report.released.iter().map(|(_, p, why)| format!("{} ({})", p, why)).collect();
                let line = crate::display::line(&format!(
                    "released executable links (another entry has the name; spam leaves it alone): {}",
                    names.join(", ")
                ));
                human = format!("{}\n{}", human, line);
            }
            if !report.occupied.is_empty() {
                let line = crate::display::line(&format!(
                    "not linked (another entry has the name): {}",
                    report.occupied.join(", ")
                ));
                human = format!("{}\n{}", human, line);
            }
            for w in &report.warnings {
                let line = crate::display::line(&format!("warning: {}", w));
                human = format!("{}\n{}", human, line);
            }
            for g in &gone {
                let line = crate::display::line(&format!("warning: {}", g.text()));
                human = format!("{}\n{}", human, line);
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
                    (
                        "warnings",
                        Json::Array(report.warnings.iter().cloned().chain(gone.iter().map(|g| g.text())).map(|w| text(&w)).collect()),
                    ),
                    ("unpublished", Json::Array(gone.iter().map(repo_cli::Gone::json).collect())),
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
/// The error code of `e` (`error.code` in JSON).
pub fn code(e: &Error) -> &'static str {
    match e {
        Error::Io(_) => "io",
        Error::Invalid(_) => "invalid",
        Error::Dirty(_) | Error::Store(_) => "modified",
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
        Error::TooManyEntries(_) => "invalid",
        Error::Links(_) | Error::LinkDirectory(_) => "invalid",
        Error::Build(_) => "build",
        Error::Repo(code, _) => code,
    }
}
pub fn run(args: sloplibc::args::Args, hook: Hook) -> i32 {
    run_with(args, hook, build::sandbox_runner)
}
/// `run` with another way to run build scripts: test programs only (D-133).
pub fn run_with(args: sloplibc::args::Args, hook: Hook, runner: Runner) -> i32 {
    // Before any argument or environment variable is looked at.
    if !fs::ids_match() {
        let _ = errln!(
            "spam: refusing to run with different real and effective user or group ids; \
             spam must never be setuid or setgid (it never gains privileges: run it as the user whose packages it manages, or as root for the system scope)"
        );
        return 1;
    }
    let input: Vec<_> = args.take(129).collect();
    // Stage 8 #12 part 6 (D-137): every word after `completion` is verbatim.
    if input.get(1) == Some(&&b"completion"[..]) {
        return crate::completion::run(&input[2..]);
    }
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
    match execute(&options, hook, runner) {
        Ok(()) => 0,
        Err(e) => fail(
            options.json,
            options.command == "build" || options.command == "package" || options.source_install,
            !read_only(&options),
            &e,
        ),
    }
}
/// `spam key generate` and `spam repo create|publish|sign|rotate-key|unpublish`
/// (D-116, D-130).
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
                return fail(options.json, false, true, &e);
            }
            failure.map_or(0, |e| fail(options.json, false, true, &e))
        }
        Err(e) => fail(options.json, false, true, &e),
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
/// The message of `e` as `fail` prints it.
pub fn message(e: &Error) -> String {
    match e {
        Error::CommitUncertain(n) => format!(
            "generation switch may already be committed (errno {}); inspect spam check before retrying",
            n
        ),
        Error::Invalid(message) => (*message).to_string(),
        Error::Missing(name) => format!("not installed or not owned: {}", name),
        Error::TooManyEntries(path) => format!(
            "{} holds more than 32,768 entries, the most spam reads from one directory; move only entries spam did not create before retrying",
            path
        ),
        Error::Dependency(message)
        | Error::NoState(message)
        | Error::History(message)
        | Error::Ambiguous(message)
        | Error::Repo(_, message)
        | Error::Pinned(message)
        | Error::Permission(message)
        | Error::Confirm(message)
        | Error::Links(message)
        | Error::LinkDirectory(message)
        | Error::Build(message)
        | Error::Store(message) => message.clone(),
        Error::Exists(name) => format!("profile already exists: {}", name),
        Error::OldLayout(path) => format!(
            "unsupported state layout: {} is from a SPAM development build before profiles; this version neither reads nor migrates it (move the state directory away and reinstall)",
            path
        ),
        Error::LinksIncomplete(n) => format!(
            "the change is committed, but updating ~/.local/bin failed (errno {}); run spam check to repair the executable links",
            n
        ),
        Error::Conflict(path) => format!("file conflict at {}", path),
        Error::Dirty(path) => format!("modified, missing or unmanaged files: {}", path),
        Error::Busy => "another spam process holds the state lock".to_string(),
        Error::Package(package::Error::Signature) => {
            "package signature does not match the supplied trusted key".to_string()
        }
        Error::Io(n) => format!("{} (errno {})", fs::errno_text(*n), n),
        Error::Package(p) => p.text().to_string(),
    }
}
/// Prints `e` (code and message; JSON with `--json`) and returns exit status 1.
/// `writes_package`: the command was `build` or `package`, whose `Exists` is the
/// output file appearing while it was written.
fn fail(json_output: bool, writes_package: bool, mutation: bool, e: &Error) -> i32 {
    let message = match e {
        Error::Exists(name) if writes_package => {
            format!("{} appeared while the package was written; nothing was replaced", name)
        }
        Error::Dirty(path) if mutation => {
            format!("modified, missing or unmanaged files: {}; mutation refused", path)
        }
        _ => message(e),
    };
    if json_output {
        let _ = errln!(
            "{}",
            json::to_string_terminal(&database::object(&[(
                "error",
                database::object(&[("code", text(code(e))), ("message", text(&message))])
            )]))
        );
    } else {
        let _ = errln!("spam: {}", crate::display::line(&message));
    }
    1
}
