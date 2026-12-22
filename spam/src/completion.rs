//! `spam completion WORD...` (Stage 8 #12 part 6, D-137): the completions of
//! the last WORD of the command line `spam WORD...`, one per line, for a shell's
//! Tab key (slopsh asks it, docs/slopsh/README.md). The last WORD is the prefix
//! being completed and may be empty; the earlier ones are taken verbatim.
//!
//! Candidates are the commands, subcommands and options below and, read from
//! the local state without its lock, the installed package names, the profile
//! names and the repository names of the scope the earlier words select
//! (`--user`, `--system`, `--root DIR`, `--profile NAME`). Nothing is created,
//! locked, repaired or downloaded; a state that cannot be read contributes no
//! names. An empty answer means "SPAM has nothing to offer here"; slopsh then
//! completes file names, which is what file and directory operands need.
//!
//! **Adding a command:** add one line to `COMMANDS` (and, if it has an option
//! that takes a value, that option to `VALUE_OPTIONS`). The unit test in
//! tests/spam/completion-cases.rs fails while a command the parser accepts is
//! missing here, or while an option here is unknown to the parser.
use crate::{
    fs, repos,
    scope::{self, Target},
    store,
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::outln;

/// What SPAM can name for an operand or an option's value.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Names {
    /// Nothing: a file, directory, URL, text or new name.
    Nothing,
    /// The installed packages of the selected scope and profile.
    Installed,
    /// The profiles of the selected scope.
    Profiles,
    /// The configured repositories of the selected scope.
    Repositories,
}

/// One command (or `repo`, `profile` or `key` subcommand) for completion.
pub struct Command {
    /// `install`, or `repo add` for a subcommand.
    pub words: &'static str,
    /// The options every command of its kind accepts (`STATE`, `PUBLISHER`).
    pub common: &'static [&'static str],
    /// Its own options.
    pub options: &'static [&'static str],
    /// What its first operand names.
    pub operand: Names,
}

/// Options of every command that uses SPAM's state.
pub const STATE: &[&str] = &["--user", "--system", "--root", "--json", "--verbose"];
/// Options of `build`, which writes and so refuses the system scope (D-112).
pub const BUILD_STATE: &[&str] = &["--user", "--root", "--json", "--verbose"];
/// Options of every publisher command (D-116: no scope, profile or state).
pub const PUBLISHER: &[&str] = &["--json", "--verbose"];
/// Options offered before the command word.
pub const FIRST: &[&str] = &["--help", "--version", "--user", "--system", "--root", "--profile", "--json", "--verbose"];
/// Options whose value is the next word.
pub const VALUE_OPTIONS: &[&str] = &[
    "--root", "--key", "--profile", "--with", "--root-sha256", "--mirror", "--ca", "--name", "--role-key",
    "--threshold", "--expires", "--signing-key", "--publisher-key", "--role", "--old", "--new", "--reason",
    "--sign-key", "--output", "--option", "--time-limit",
];
/// The state options without `--root`, for `config set` (a state chosen with
/// `--root` reads no configuration file, D-132).
pub const SCOPE: &[&str] = &["--user", "--system", "--json", "--verbose"];

const fn command(words: &'static str, common: &'static [&'static str], options: &'static [&'static str], operand: Names) -> Command {
    Command { words, common, options, operand }
}
const P: &[&str] = &["--profile"];
const PD: &[&str] = &["--profile", "--dry-run"];
use Names::{Installed, Nothing, Profiles, Repositories};

/// Every command of `spam`, in the order `spam completion` offers them.
pub const COMMANDS: &[Command] = &[
    command("install", STATE, &["--profile", "--dry-run", "--key", "--with", "--with-optional"], Nothing),
    command("remove", STATE, PD, Installed),
    command("autoremove", STATE, PD, Nothing),
    command("list", STATE, &["--profile", "--explicit", "--dependencies"], Installed),
    command("info", STATE, P, Installed),
    command("fetch-recipe", STATE, &["--output"], Nothing),
    command("files", STATE, P, Installed),
    command("owns", STATE, P, Nothing),
    command("verify", STATE, P, Installed),
    command("check", STATE, P, Nothing),
    command("mark-explicit", STATE, PD, Installed),
    command("mark-dependency", STATE, PD, Installed),
    command("protect", STATE, PD, Installed),
    command("unprotect", STATE, PD, Installed),
    command("deps", STATE, P, Installed),
    command("rdeps", STATE, P, Installed),
    command("graph", STATE, P, Installed),
    command("versions", STATE, P, Installed),
    command("current", STATE, P, Installed),
    command("use", STATE, PD, Installed),
    command("pin", STATE, PD, Installed),
    command("unpin", STATE, PD, Installed),
    command("profile list", STATE, &[], Nothing),
    command("profile create", STATE, &["--dry-run"], Nothing),
    command("profile remove", STATE, &["--dry-run", "--yes"], Profiles),
    command("repo list", STATE, &[], Nothing),
    command("repo add", STATE, &["--root-sha256", "--mirror", "--ca"], Nothing),
    command("repo remove", STATE, &["--forget"], Repositories),
    command("repo set-mirrors", STATE, &["--mirror"], Repositories),
    command("repo set-ca", STATE, &[], Repositories),
    command("repo update", STATE, &[], Repositories),
    command("update", STATE, &[], Repositories),
    command("search", STATE, &[], Nothing),
    // Stage 8 #12 parts 1–5 and 7 (D-131, D-134, D-135, D-132, D-136, D-138).
    command("history", STATE, P, Nothing),
    command("transaction list", STATE, P, Nothing),
    command("rollback", STATE, PD, Nothing),
    command("clean", STATE, &["--profile", "--dry-run", "--yes"], Nothing),
    command("outdated", STATE, P, Nothing),
    command("upgrade", STATE, PD, Installed),
    command("lock", STATE, PD, Nothing),
    command("unlock", STATE, PD, Nothing),
    command("export", STATE, P, Nothing),
    command("import", STATE, PD, Nothing),
    command("config", STATE, &[], Nothing),
    command("config set", SCOPE, &[], Nothing),
    command("doctor", STATE, &["--fix", "--yes"], Nothing),
    command("env shell", STATE, &["--dry-run"], Profiles),
    command("cache clean", STATE, &["--dry-run", "--yes"], Nothing),
    // Stage 8 #11 (D-133): DIR is a directory; `package` takes no state options.
    command(
        "build",
        BUILD_STATE,
        &["--sign-key", "--ca", "--output", "--option", "--no-cache", "--time-limit", "--install", "--profile"],
        Nothing,
    ),
    command("package", PUBLISHER, &["--sign-key", "--output", "--recipe"], Nothing),
    command("key generate", PUBLISHER, &[], Nothing),
    command("repo create", PUBLISHER, &["--name", "--role-key", "--threshold", "--expires", "--signing-key"], Nothing),
    command("repo publish", PUBLISHER, &["--root-sha256", "--publisher-key", "--expires", "--signing-key"], Nothing),
    command("repo sign", PUBLISHER, &["--root-sha256", "--expires", "--signing-key"], Nothing),
    command("repo rotate-key", PUBLISHER, &["--root-sha256", "--role", "--old", "--new", "--expires", "--signing-key"], Nothing),
    command(
        "repo unpublish",
        PUBLISHER,
        &["--root-sha256", "--reason", "--all-versions", "--ignore-dependents", "--expires", "--signing-key"],
        Nothing,
    ),
    command("repo clean", PUBLISHER, &["--root-sha256"], Nothing),
    command("completion", &[], &[], Nothing),
];

/// What the words before the cursor select.
#[derive(Default)]
struct Line<'a> {
    /// Words that are not options or option values, in order.
    positional: Vec<&'a str>,
    /// The option whose value the current word is.
    value_of: Option<&'a str>,
    dashdash: bool,
    user: bool,
    system: bool,
    /// `--install` (not as another option's value): `build` takes `--profile`
    /// only with it.
    install: bool,
    source: bool,
    binary: bool,
    local: bool,
    root: Option<&'a str>,
    profile: Option<&'a str>,
}

fn walk<'a>(words: &[&'a str]) -> Line<'a> {
    let mut line = Line::default();
    for &word in words {
        if let Some(option) = line.value_of.take() {
            match option {
                "--root" => line.root = Some(word),
                "--profile" => line.profile = Some(word),
                _ => {}
            }
        } else if line.dashdash || !word.starts_with('-') {
            line.positional.push(word);
        } else if word == "--" {
            line.dashdash = true;
        } else if VALUE_OPTIONS.contains(&word) {
            line.value_of = Some(word);
            line.local |= matches!(word, "--key" | "--with");
        } else if word == "--build" {
            line.source = true;
        } else if word == "--binary" {
            line.binary = true;
        } else if word == "--user" {
            line.user = true;
        } else if word == "--system" {
            line.system = true;
        } else if word == "--install" {
            line.install = true;
        }
    }
    line
}

/// The table entry the positional words name and how many words it has. A
/// subcommand wins over its group word as a command of its own (`config set`
/// over `config`).
fn find(positional: &[&str]) -> Option<(&'static Command, usize)> {
    let first = *positional.first()?;
    if let Some(&second) = positional.get(1) {
        if let Some(c) = COMMANDS.iter().find(|c| c.words.split_once(' ') == Some((first, second))) {
            return Some((c, 2));
        }
    }
    COMMANDS.iter().find(|c| c.words == first).map(|c| (c, 1))
}

/// Whether `first` has subcommands (`repo`, `profile`, `key`, …; `config` is
/// also a command of its own).
fn group(first: &str) -> bool {
    COMMANDS.iter().any(|c| c.words.split_once(' ').is_some_and(|(g, _)| g == first))
}

/// The subcommands of the group word `first`.
fn subcommands(first: &str) -> impl Iterator<Item = String> + '_ {
    COMMANDS
        .iter()
        .filter_map(|c| c.words.split_once(' '))
        .filter(move |(g, _)| *g == first)
        .map(|(_, sub)| sub.to_string())
}

/// The words offered for `current` after `before`, sorted, without repeats;
/// `names` reads the local state's names of one kind.
pub fn candidates(before: &[&str], current: &str, names: &dyn Fn(Names, &Scope) -> Vec<String>) -> Vec<String> {
    let line = walk(before);
    let scope = Scope {
        user: line.user,
        system: line.system,
        root: line.root.map(str::to_string),
        profile: line.profile.map(str::to_string),
    };
    let found = find(&line.positional);
    let mut out: Vec<String> = match line.value_of {
        Some("--profile") => names(Names::Profiles, &scope),
        Some(_) => Vec::new(),
        None if current.starts_with('-') && !line.dashdash => match (found, line.positional.is_empty()) {
            (_, true) => FIRST.iter().map(|s| s.to_string()).collect(),
            (Some((c, _)), false) if c.words == "install" && line.source => {
                ["--root", "--user", "--profile", "--json", "--verbose", "--sign-key", "--output",
                 "--ca", "--option", "--time-limit", "--no-cache", "--with-optional"]
                    .iter().map(|s| s.to_string()).collect()
            }
            (Some((c, _)), false) => c
                .common
                .iter()
                .chain(c.options)
                // The parser refuses `build --profile` without `--install`.
                .filter(|o| !(c.words == "build" && **o == "--profile" && !line.install))
                .filter(|o| !(c.words == "install" && line.binary && matches!(**o, "--with" | "--key")))
                .chain(["--binary", "--build"].iter().filter(|_| c.words == "install" && !line.binary && !line.local
                    && !line.positional.get(1).is_some_and(|p| p.contains('/') || p.ends_with(".slpkg"))))
                .map(|s| s.to_string())
                .collect(),
            (None, false) => Vec::new(),
        },
        None => match (line.positional.len(), found) {
            (0, _) => {
                let mut first: Vec<String> = Vec::new();
                for c in COMMANDS {
                    let word = c.words.split(' ').next().unwrap_or(c.words);
                    if !first.iter().any(|w| w == word) {
                        first.push(word.to_string());
                    }
                }
                first
            }
            (1, None) if group(line.positional[0]) => subcommands(line.positional[0]).collect(),
            (n, Some((c, words))) if n == words => {
                let mut offered = names(c.operand, &scope);
                if matches!(c.words, "profile remove" | "env shell") {
                    // Always refused (profile::remove, D-136), so never offered.
                    offered.retain(|name| name != scope::DEFAULT);
                }
                if words == 1 && group(c.words) {
                    offered.extend(subcommands(c.words));
                }
                offered
            }
            _ => Vec::new(),
        },
    };
    out.retain(|w| w.starts_with(current) && offerable(w));
    out.sort();
    out.dedup();
    out
}

/// A candidate is printable ASCII without spaces: one line, one shell word.
fn offerable(word: &str) -> bool {
    !word.is_empty() && word.len() <= 255 && word.bytes().all(|b| (0x21..0x7f).contains(&b))
}

/// The scope options of the words before the cursor.
#[derive(Debug, Default, PartialEq, Eq)]
pub struct Scope {
    pub user: bool,
    pub system: bool,
    pub root: Option<String>,
    pub profile: Option<String>,
}

/// The names of the local state, read without the state lock. Every failure
/// (no HOME, no state, an unsafe or damaged file) gives no names.
pub fn local_names(kind: Names, scope: &Scope) -> Vec<String> {
    let Ok(kind_of_scope) = scope::select(fs::uid(), scope.user, scope.system, true) else {
        return Vec::new();
    };
    let profile = scope.profile.as_deref().unwrap_or(scope::DEFAULT);
    let home = fs::environment("HOME");
    let Ok(target) = Target::new(kind_of_scope, scope.root.as_deref(), profile, home.as_deref()) else {
        return Vec::new();
    };
    match kind {
        Names::Nothing => Vec::new(),
        Names::Installed => installed(&target).unwrap_or_default(),
        Names::Profiles => profiles(&target).unwrap_or_default(),
        Names::Repositories => repositories(&target).unwrap_or_default(),
    }
}

/// The installed package names of the target's profile: its `current`
/// generation's database, read once like the system scope's lockless reader
/// (D-093 answer I; a published generation never changes).
fn installed(target: &Target) -> fs::Result<Vec<String>> {
    let policy = target.policy();
    let Some(root) = store::open_root(&target.state, policy, false, target.public)? else {
        return Ok(Vec::new());
    };
    let profiles = root.managed_dir("profiles", false, policy)?;
    let home = profiles.managed_dir(&target.profile, false, policy)?;
    let generations = home.managed_dir("generations", false, policy)?;
    let db = store::load(&home, &generations, policy)?;
    Ok(db.packages.into_iter().map(|r| r.name).collect())
}

/// The profile names of the target's scope (`default` always exists).
fn profiles(target: &Target) -> fs::Result<Vec<String>> {
    let mut names = alloc::vec![scope::DEFAULT.to_string()];
    let policy = target.policy();
    let Some(root) = store::open_root(&target.state, policy, false, target.public)? else {
        return Ok(names);
    };
    let profiles = match root.managed_dir("profiles", false, policy) {
        Err(fs::Error::Io(sloplibc::ffi::ENOENT)) => return Ok(names),
        other => other?,
    };
    let shown = format!("{}/profiles", target.shown_state());
    names.extend(profiles.children(&shown)?.into_iter().filter(|n| scope::valid_profile(n)));
    Ok(names)
}

/// The configured repository names of the target's scope.
fn repositories(target: &Target) -> fs::Result<Vec<String>> {
    let policy = target.policy();
    let Some(root) = store::open_root(&target.state, policy, false, target.public)? else {
        return Ok(Vec::new());
    };
    let list = repos::Repos::open(&root, &target.shown_state(), policy, false)?.list;
    Ok(list.entries.into_iter().map(|e| e.name).collect())
}

pub const USAGE: &str = "usage: spam completion WORD... (the words after spam; the last one, possibly empty, is completed)";

/// `spam completion WORD...`: `args` are the words after `completion`. Exit
/// status 0 (also with no candidates), 2 without a word or with a word that
/// is not UTF-8 or too long, 1 if the output cannot be written.
pub fn run(args: &[&[u8]]) -> i32 {
    if args.is_empty() || args.len() > 126 {
        let _ = sloplibc::errln!("spam: {}", USAGE);
        return 2;
    }
    let mut words = Vec::new();
    for raw in args {
        match core::str::from_utf8(raw) {
            Ok(w) if w.len() <= 4095 => words.push(w),
            _ => {
                let _ = sloplibc::errln!("spam: completion words must be UTF-8 and at most 4095 bytes");
                return 2;
            }
        }
    }
    let (current, before) = words.split_last().map(|(c, b)| (*c, b)).unwrap_or(("", &[]));
    for word in candidates(before, current, &local_names) {
        if outln!("{}", word).is_err() {
            return 1;
        }
    }
    0
}
