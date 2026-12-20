//! Stage 8 #12 part 6 (D-137): `spam completion`. The completion table must
//! agree with the command-line parser (a command the parser knows is in the
//! table; every command and option in the table is accepted by the parser),
//! and the candidates for each position, with hostile names filtered out.
use super::Checks;
use alloc::{
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    cli,
    completion::{self, Names, Scope, COMMANDS},
};

const HEX: &str = "0000000000000000000000000000000000000000000000000000000000000000";

/// Words that may become commands (spec §14 and §15), probed besides the help text.
const PROBES: &[&str] = &[
    "build", "rollback", "history", "outdated", "upgrade", "clean", "cache", "export", "import", "lock",
    "unlock", "doctor", "config", "env", "completion", "help", "version",
];

/// A command line the parser accepts, per command of the table. A new
/// command needs a line here (the check below says which one is missing).
fn sample(words: &str) -> Option<Vec<&'static str>> {
    let date_root = "root=2030-01-01T00:00:00Z";
    let date_targets = "targets=2030-01-01T00:00:00Z";
    Some(match words {
        "install" => vec!["install", "./a.slpkg", "--key", "/k"],
        "remove" | "info" | "fetch-recipe" | "files" | "verify" | "mark-explicit" | "mark-dependency" | "protect"
        | "unprotect" | "deps" | "rdeps" | "graph" | "versions" | "current" | "pin" | "unpin" => {
            vec![static_word(words), "pkg"]
        }
        "use" => vec!["use", "pkg@1"],
        "list" | "autoremove" | "check" | "update" => vec![static_word(words)],
        "owns" => vec!["owns", "bin/x"],
        "search" => vec!["search", "text"],
        "profile list" => vec!["profile", "list"],
        "profile create" => vec!["profile", "create", "p"],
        "profile remove" => vec!["profile", "remove", "p"],
        "repo list" => vec!["repo", "list"],
        // https:// with its CA file, so `--ca` (D-120) is accepted with it.
        "repo add" => vec!["repo", "add", "name", "https://example.test/r", "--root-sha256", HEX, "--ca", "/c.pem"],
        "repo set-ca" => vec!["repo", "set-ca", "name", "/c.pem"],
        // Stage 8 #12 parts 1–5 and 7, and main's D-130 publisher commands.
        "history" | "outdated" | "lock" | "unlock" | "clean" | "doctor" | "config" => vec![static_word(words)],
        "transaction list" => vec!["transaction", "list"],
        "rollback" => vec!["rollback", "g-0123456789abcdef0123456789abcdef"],
        "upgrade" => vec!["upgrade", "pkg"],
        "export" => vec!["export", "/e"],
        "import" => vec!["import", "/e"],
        "cache clean" => vec!["cache", "clean"],
        "config set" => vec!["config", "set", "download.connect_timeout_ms", "1000"],
        // `--json` needs `--dry-run` here (D-136).
        "env shell" => vec!["env", "shell", "work", "--dry-run"],
        "repo unpublish" => vec![
            "repo", "unpublish", "/d", "pkg", "--all-versions", "--root-sha256", HEX, "--reason", "r", "--expires",
            date_targets, "--signing-key", "/k",
        ],
        "repo clean" => vec!["repo", "clean", "/d", "--root-sha256", HEX],
        // Stage 8 #11 (D-133): `--profile` with build needs `--install`.
        "build" => vec!["build", "/r", "--sign-key", "/k", "--install"],
        "package" => vec!["package", "/r", "--sign-key", "/k"],
        "repo remove" => vec!["repo", "remove", "name"],
        "repo set-mirrors" => vec!["repo", "set-mirrors", "name"],
        "repo update" => vec!["repo", "update"],
        "key generate" => vec!["key", "generate", "/k"],
        "repo create" => vec![
            "repo", "create", "/d", "--name", "n", "--role-key", "root=/r.pub", "--role-key", "timestamp=/t.pub",
            "--role-key", "snapshot=/s.pub", "--role-key", "targets=/g.pub", "--expires", date_root,
            "--expires", date_targets, "--signing-key", "/k",
        ],
        "repo publish" => vec![
            "repo", "publish", "/d", "/a.slpkg", "--root-sha256", HEX, "--publisher-key", "/p.pub",
            "--expires", date_targets, "--signing-key", "/k",
        ],
        "repo sign" => vec!["repo", "sign", "/d", "--root-sha256", HEX],
        "repo rotate-key" => vec![
            "repo", "rotate-key", "/d", "--root-sha256", HEX, "--role", "root", "--old", "/o.pub", "--new",
            "/n.pub", "--expires", date_root, "--signing-key", "/k",
        ],
        _ => return None,
    })
}

fn static_word(word: &str) -> &'static str {
    COMMANDS.iter().map(|c| c.words).find(|w| *w == word).unwrap_or("")
}

/// A value the parser accepts for a value option.
fn value(option: &str) -> &'static str {
    match option {
        "--root-sha256" => HEX,
        "--mirror" => "https://mirror.test/r",
        "--profile" | "--name" => "p",
        "--with" => "/w.slpkg",
        "--role-key" => "root=/x.pub",
        "--threshold" => "root=1",
        "--expires" => "snapshot=2030-01-01T00:00:00Z",
        "--role" => "root",
        "--reason" => "r",
        "--option" => "OPT=1",
        "--time-limit" => "60",
        _ => "/v",
    }
}

fn validate(words: &[&str]) -> Result<(), String> {
    let mut args: Vec<&[u8]> = vec![b"spam"];
    args.extend(words.iter().map(|w| w.as_bytes()));
    cli::validate_arguments(&args)
}

/// Words that take a subcommand. `config` is also a command of its own.
const GROUPS: &[&str] = &["repo", "profile", "key", "transaction", "cache", "env", "config"];

/// Whether the parser knows `words` as a command (any error but "unknown" or
/// a group word's "needs SUBCOMMAND").
fn known(words: &[&str]) -> bool {
    match validate(words) {
        Ok(()) => true,
        Err(m) => {
            m != "missing or unknown command"
                && !GROUPS.iter().any(|g| m.starts_with(&format!("{} needs", g)))
                && !m.starts_with("config takes no argument")
        }
    }
}

fn tokens() -> Vec<String> {
    let mut out: Vec<String> = PROBES.iter().map(|s| s.to_string()).collect();
    for t in cli::HELP.split(|c: char| !(c.is_ascii_lowercase() || c == '-')) {
        if t.len() >= 2 && !t.starts_with('-') && !t.ends_with('-') && !out.iter().any(|o| o == t) {
            out.push(t.to_string());
        }
    }
    out
}

fn table(c: &mut Checks) {
    let in_table = |words: &str| COMMANDS.iter().any(|e| e.words == words);
    let words = tokens();
    for t in &words {
        if known(&[t]) && !matches!(t.as_str(), "repo" | "profile" | "key") {
            c.check(in_table(t), &format!("completion: the parser knows `{}` but COMMANDS lacks it", t));
        }
        for &group in GROUPS {
            if known(&[group, t]) {
                c.check(
                    in_table(&format!("{} {}", group, t)),
                    &format!("completion: the parser knows `{} {}` but COMMANDS lacks it", group, t),
                );
            }
        }
    }
    for entry in COMMANDS {
        if entry.words == "completion" {
            // Only directly after `spam`; the parser names it in its refusal.
            c.check(
                validate(&["completion"]).is_err_and(|m| m.contains("completion must come directly after spam")),
                "completion: the parser knows completion",
            );
            continue;
        }
        let Some(base) = sample(entry.words) else {
            c.check(false, &format!("completion: no sample command line for `{}`", entry.words));
            continue;
        };
        let parsed = validate(&base);
        c.check(parsed.is_ok(), &format!("completion: sample `{}` is valid: {:?}", base.join(" "), parsed));
        for option in entry.common.iter().chain(entry.options) {
            if base.contains(option) {
                continue;
            }
            let mut line = base.clone();
            line.push(option);
            let takes_value = completion::VALUE_OPTIONS.contains(option);
            if takes_value {
                line.push(value(option));
            }
            let parsed = validate(&line);
            c.check(
                parsed.is_ok(),
                &format!("completion: `{}` accepts {}: {:?}", entry.words, option, parsed),
            );
            // A value option without its value is refused for that reason.
            if takes_value {
                let mut bare = base.clone();
                bare.push(option);
                c.check(
                    validate(&bare).is_err_and(|m| m.contains("requires a value")),
                    &format!("completion: {} takes a value", option),
                );
            }
        }
    }
    for option in completion::FIRST {
        let mut line = vec![*option];
        if completion::VALUE_OPTIONS.contains(option) {
            line.push(value(option));
        }
        line.push("list");
        let parsed = validate(&line);
        c.check(parsed.is_ok(), &format!("completion: {} before the command: {:?}", option, parsed));
    }
}

/// Fake local names: what each kind would read, and the scope it was asked for.
fn fake(kind: Names, scope: &Scope) -> Vec<String> {
    let tag = format!(
        "scope-{}-{}-{}",
        if scope.user { "u" } else if scope.system { "s" } else { "d" },
        scope.root.as_deref().map_or("none", |r| if r == "/state" { "state" } else { "other" }),
        scope.profile.as_deref().unwrap_or("none"),
    );
    let names: &[&str] = match kind {
        Names::Nothing => &[],
        Names::Installed => &["alpha", "alpine", "beta", "beta"],
        Names::Profiles => &["default", "work"],
        Names::Repositories => &["main", "mirror"],
    };
    let mut out: Vec<String> = names.iter().map(|s| s.to_string()).collect();
    if kind != Names::Nothing {
        out.push(tag);
    }
    out
}

fn hostile(_kind: Names, _scope: &Scope) -> Vec<String> {
    ["ok", "bad\nname", "has space", "", "tab\there", "del\u{7f}", "\u{e9}t\u{e9}", "nul\0x", "esc\u{1b}[2J"]
        .iter()
        .map(|s| s.to_string())
        .chain(core::iter::once("x".repeat(256)))
        .collect()
}

fn offered(before: &[&str], current: &str) -> Vec<String> {
    completion::candidates(before, current, &fake)
}

fn list(words: &[&str]) -> Vec<String> {
    words.iter().map(|s| s.to_string()).collect()
}

fn positions(c: &mut Checks) {
    let first = offered(&[], "");
    c.check(
        ["install", "repo", "profile", "key", "completion", "update"].iter().all(|w| first.iter().any(|f| f == w))
            && !first.iter().any(|f| f.contains(' ') || f.starts_with("scope")),
        "completion: the first word offers the commands",
    );
    c.check(offered(&[], "in") == list(&["info", "install"]), "completion: a command prefix");
    c.check(
        offered(&["repo"], "")
            == list(&[
                "add", "clean", "create", "list", "publish", "remove", "rotate-key", "set-ca", "set-mirrors", "sign",
                "unpublish", "update",
            ]),
        "completion: repo subcommands",
    );
    c.check(offered(&["key"], "") == list(&["generate"]), "completion: key subcommand");
    c.check(offered(&["profile"], "c") == list(&["create"]), "completion: profile subcommand");
    c.check(
        offered(&["remove"], "al") == list(&["alpha", "alpine"]),
        "completion: installed names for remove",
    );
    c.check(
        offered(&["remove"], "") == list(&["alpha", "alpine", "beta", "scope-d-none-none"]),
        "completion: installed names once each, sorted",
    );
    c.check(offered(&["remove", "alpha"], "") == list(&[]), "completion: no second operand");
    c.check(offered(&["install"], "") == list(&[]), "completion: install names files (nothing from SPAM)");
    c.check(offered(&["owns"], "") == list(&[]), "completion: owns names a path");
    c.check(offered(&["--profile"], "") == list(&["default", "scope-d-none-none", "work"]), "completion: --profile value");
    c.check(offered(&["list", "--profile"], "w") == list(&["work"]), "completion: --profile value after the command");
    c.check(offered(&["install", "--key"], "") == list(&[]), "completion: --key names a file");
    c.check(offered(&["install", "--key", "/k"], "") == list(&[]), "completion: after an option value");
    c.check(offered(&["repo", "remove"], "") == list(&["main", "mirror", "scope-d-none-none"]), "completion: repository names");
    c.check(offered(&["update"], "m") == list(&["main", "mirror"]), "completion: update NAME");
    c.check(offered(&["repo", "update"], "ma") == list(&["main"]), "completion: repo update NAME");
    c.check(offered(&["repo", "add"], "") == list(&[]), "completion: repo add names a new repository");
    // `default` cannot be removed, so `profile remove` never offers it.
    c.check(offered(&["profile", "remove"], "") == list(&["scope-d-none-none", "work"]), "completion: profile remove");
    c.check(offered(&["profile", "remove"], "d") == list(&[]), "completion: profile remove never offers default");
    c.check(offered(&["completion"], "") == list(&[]), "completion: nothing after completion");
    c.check(offered(&["frobnicate"], "") == list(&[]), "completion: unknown command");
    c.check(offered(&["repo", "frobnicate"], "") == list(&[]), "completion: unknown subcommand");
    // The scope options before the cursor select where names are read.
    c.check(
        offered(&["--root", "/state", "remove"], "scope") == list(&["scope-d-state-none"]),
        "completion: --root before the command",
    );
    c.check(
        offered(&["remove", "--system", "--profile", "work"], "scope") == list(&["scope-s-none-work"]),
        "completion: --system and --profile",
    );
    c.check(offered(&["--user", "info"], "scope") == list(&["scope-u-none-none"]), "completion: --user");
    // Options.
    c.check(offered(&[], "--h") == list(&["--help"]), "completion: options before the command");
    c.check(offered(&["install"], "--w") == list(&["--with", "--with-optional"]), "completion: install options");
    c.check(offered(&["install"], "--b") == list(&["--binary", "--build"]), "completion: install modes");
    c.check(offered(&["install", "--build"], "--s") == list(&["--sign-key"]), "completion: sign local build");
    c.check(offered(&["install", "--binary"], "--b").is_empty(), "completion: one install mode");
    c.check(offered(&["list"], "--e") == list(&["--explicit"]), "completion: list options");
    c.check(
        offered(&["repo", "remove"], "--") == list(&["--forget", "--json", "--root", "--system", "--user", "--verbose"]),
        "completion: repo remove options",
    );
    c.check(offered(&["repo", "sign", "/d"], "--r") == list(&["--root-sha256"]), "completion: publisher options");
    c.check(offered(&["repo", "sign"], "--u") == list(&[]), "completion: no scope options for publishers");
    c.check(offered(&["repo"], "--") == list(&[]), "completion: no options before the subcommand");
    // After `--` every word is an operand.
    c.check(offered(&["remove", "--"], "-") == list(&[]), "completion: `--` ends the options");
    c.check(offered(&["--", "remove"], "al") == list(&["alpha", "alpine"]), "completion: the command after `--`");
    combined(c);
    building(c);
    // Hostile names from the state are never offered.
    c.check(
        completion::candidates(&["remove"], "", &hostile) == list(&["ok"]),
        "completion: names with controls, spaces, non-ASCII, NUL or over 255 bytes are dropped",
    );
}

/// The commands of Stage 8 #12 parts 1–5 and 7 and of main's HTTPS (D-120) and
/// removal (D-130) commands, completed by the rules above: package operands offer
/// installed names, repository operands repository names, a profile operand the
/// profile names (never `default` where the command refuses it), and files, new
/// names, state IDs and settings nothing.
fn combined(c: &mut Checks) {
    let first = offered(&[], "");
    for word in [
        "history", "transaction", "rollback", "clean", "upgrade", "outdated", "lock", "unlock", "export", "import",
        "config", "doctor", "env", "cache",
    ] {
        c.check(first.iter().any(|f| f == word), &format!("completion: the first word offers {}", word));
    }
    c.check(offered(&["transaction"], "") == list(&["list"]), "completion: transaction subcommand");
    c.check(offered(&["cache"], "") == list(&["clean"]), "completion: cache subcommand");
    c.check(offered(&["env"], "") == list(&["shell"]), "completion: env subcommand");
    c.check(offered(&["config"], "") == list(&["set"]), "completion: config subcommand");
    c.check(offered(&["upgrade"], "al") == list(&["alpha", "alpine"]), "completion: installed names for upgrade");
    c.check(offered(&["upgrade", "alpha"], "") == list(&[]), "completion: upgrade takes one NAME");
    c.check(offered(&["rollback"], "") == list(&[]), "completion: rollback offers no state IDs");
    c.check(offered(&["export"], "") == list(&[]), "completion: export names a file");
    c.check(offered(&["import"], "") == list(&[]), "completion: import names a file");
    c.check(offered(&["history"], "") == list(&[]), "completion: history takes no operand");
    c.check(offered(&["config", "set"], "") == list(&[]), "completion: config set offers no keys");
    // `env shell default` is refused (D-136), so `default` is not offered.
    c.check(offered(&["env", "shell"], "") == list(&["scope-d-none-none", "work"]), "completion: env shell profiles");
    c.check(offered(&["env", "shell"], "d") == list(&[]), "completion: env shell never offers default");
    c.check(offered(&["repo", "set-ca"], "m") == list(&["main", "mirror"]), "completion: repo set-ca NAME");
    c.check(offered(&["repo", "set-ca", "main"], "") == list(&[]), "completion: repo set-ca FILE is a file");
    c.check(
        offered(&["clean"], "--") == list(&["--dry-run", "--json", "--profile", "--root", "--system", "--user", "--verbose", "--yes"]),
        "completion: clean options",
    );
    c.check(
        offered(&["cache", "clean"], "--") == list(&["--dry-run", "--json", "--root", "--system", "--user", "--verbose", "--yes"]),
        "completion: cache clean options (no --profile)",
    );
    c.check(
        offered(&["upgrade"], "--") == list(&["--dry-run", "--json", "--profile", "--root", "--system", "--user", "--verbose"]),
        "completion: upgrade options",
    );
    c.check(
        offered(&["doctor"], "--") == list(&["--fix", "--json", "--root", "--system", "--user", "--verbose", "--yes"]),
        "completion: doctor options (no --profile or --dry-run)",
    );
    c.check(
        offered(&["config"], "--") == list(&["--json", "--root", "--system", "--user", "--verbose"]),
        "completion: config options",
    );
    c.check(
        offered(&["config", "set"], "--") == list(&["--json", "--system", "--user", "--verbose"]),
        "completion: config set options (no --root)",
    );
    c.check(
        offered(&["env", "shell"], "--") == list(&["--dry-run", "--json", "--root", "--system", "--user", "--verbose"]),
        "completion: env shell options (no --profile)",
    );
    c.check(offered(&["repo", "add"], "--c") == list(&["--ca"]), "completion: repo add --ca");
    c.check(offered(&["repo", "add", "--ca"], "") == list(&[]), "completion: --ca names a file");
    c.check(
        offered(&["repo", "unpublish", "/d"], "--")
            == list(&[
                "--all-versions", "--expires", "--ignore-dependents", "--json", "--reason", "--root-sha256",
                "--signing-key", "--verbose",
            ]),
        "completion: repo unpublish options",
    );
    c.check(offered(&["repo", "unpublish", "/d", "--reason"], "") == list(&[]), "completion: --reason takes text");
    c.check(offered(&["repo", "clean", "/d"], "--") == list(&["--json", "--root-sha256", "--verbose"]), "completion: repo clean options");
}

/// Stage 8 #11 meets #12 part 6: `spam build` and `spam package` (D-133).
fn building(c: &mut Checks) {
    let first = offered(&[], "");
    for word in ["build", "package"] {
        c.check(first.iter().any(|f| f == word), &format!("completion: the first word offers {}", word));
    }
    c.check(offered(&["build"], "") == list(&[]), "completion: build DIR is a directory");
    c.check(offered(&["package"], "") == list(&[]), "completion: package DIR is a directory");
    c.check(
        offered(&["build", "/r"], "--")
            == list(&[
                "--ca", "--install", "--json", "--no-cache", "--option", "--output", "--root", "--sign-key", "--time-limit",
                "--user", "--verbose",
            ]),
        "completion: build options (no --system or --dry-run; --profile only with --install, which the parser requires)",
    );
    c.check(
        !offered(&["build", "/r"], "--").iter().any(|o| o == "--system"),
        "completion: build never offers --system, which it always refuses",
    );
    c.check(
        offered(&["build", "/r", "--install"], "--p") == list(&["--profile"]),
        "completion: build --install offers --profile",
    );
    c.check(
        offered(&["build", "/r", "--output", "--install"], "--p") == list(&[]),
        "completion: --install as --output's value does not offer --profile",
    );
    c.check(
        offered(&["package", "/r"], "--") == list(&["--json", "--output", "--recipe", "--sign-key", "--verbose"]),
        "completion: package options (no scope, root or profile)",
    );
    for option in ["--sign-key", "--ca", "--output", "--option", "--time-limit"] {
        c.check(
            offered(&["build", "/r", option], "") == list(&[]),
            &format!("completion: build {} takes a value", option),
        );
    }
    c.check(offered(&["build", "/r", "--install", "--profile"], "w") == list(&["work"]), "completion: build --profile NAME");
}

fn usage(c: &mut Checks) {
    c.check(completion::run(&[]) == 2, "completion: no word is a usage error");
    c.check(completion::run(&[b"\xff"]) == 2, "completion: a word that is not UTF-8");
    let long = "x".repeat(4096);
    c.check(completion::run(&[long.as_bytes()]) == 2, "completion: a word over 4095 bytes");
    let many: Vec<&[u8]> = (0..127).map(|_| &b"x"[..]).collect();
    c.check(completion::run(&many) == 2, "completion: more than 126 words");
    c.check(completion::run(&[b"zzz-no-such-command"]) == 0, "completion: no candidates is success");
}

pub fn run(c: &mut Checks) {
    table(c);
    positions(c);
    usage(c);
}
