//! Stage 8 #12 part 5 (D-136): the pure parts of `spam env shell` (the shell and
//! the environment it receives) and the command lines of `doctor` and `env`.
use super::Checks;
use alloc::{string::String, vec, vec::Vec};
use spam::{cli, env_shell, fs::Error};

const BIN: &str = "/s/profiles/work/current/tree/bin";

fn env(entries: &[&str]) -> Vec<Vec<u8>> {
    entries.iter().map(|e| e.as_bytes().to_vec()).collect()
}

fn refs(entries: &[Vec<u8>]) -> Vec<&[u8]> {
    entries.iter().map(|e| e.as_slice()).collect()
}

fn built(entries: &[&str], bin: &str, name: &str) -> Result<(String, Vec<Vec<u8>>), Error> {
    let owned = env(entries);
    env_shell::environment(&refs(&owned), bin, name)
}

fn shell(entries: &[&str]) -> Result<String, Error> {
    let owned = env(entries);
    env_shell::shell(&refs(&owned))
}

fn args(line: &str) -> Result<(), String> {
    let words: Vec<&[u8]> = core::iter::once("spam")
        .chain(line.split(' ').filter(|w| !w.is_empty()))
        .map(str::as_bytes)
        .collect();
    cli::validate_arguments(&words)
}

pub fn run(c: &mut Checks) {
    // PATH: the profile's bin first, then the caller's; everything else kept in order.
    let got = built(&["HOME=/h", "PATH=/usr/bin:/bin", "TERM=x", "A=b=c"], BIN, "work");
    c.check(
        got.ok() == Some((
            "/s/profiles/work/current/tree/bin:/usr/bin:/bin".into(),
            env(&["HOME=/h", "TERM=x", "A=b=c", "PATH=/s/profiles/work/current/tree/bin:/usr/bin:/bin", "SPAM_ENV=work"]),
        )),
        "env shell: PATH first, SPAM_ENV set, the rest unchanged",
    );
    let got = built(&["HOME=/h"], BIN, "work");
    c.check(
        got.as_ref().map(|g| g.0.as_str()).ok() == Some("/s/profiles/work/current/tree/bin:/bin:/usr/bin"),
        "env shell: no PATH gives the profile's bin then /bin:/usr/bin",
    );
    let got = built(&["PATH="], BIN, "work");
    c.check(
        got.as_ref().map(|g| g.0.as_str()).ok() == Some("/s/profiles/work/current/tree/bin:/bin:/usr/bin"),
        "env shell: an empty PATH gives the profile's bin then /bin:/usr/bin",
    );
    // Every PATH entry is replaced by the one new PATH (the first was the one used).
    let got = built(&["PATH=/a", "PATH=/b"], BIN, "work").map(|g| g.1);
    c.check(
        got.ok() == Some(env(&["PATH=/s/profiles/work/current/tree/bin:/a", "SPAM_ENV=work"])),
        "env shell: duplicate PATH entries become one",
    );
    // PATHX= and the like are other variables.
    let got = built(&["PATHX=/x", "XPATH=/y"], BIN, "work").map(|g| g.1);
    c.check(
        got.ok() == Some(env(&["PATHX=/x", "XPATH=/y", "PATH=/s/profiles/work/current/tree/bin:/bin:/usr/bin", "SPAM_ENV=work"])),
        "env shell: only PATH itself is replaced",
    );
    // Nesting is refused, also with an empty value.
    for marker in ["SPAM_ENV=other", "SPAM_ENV="] {
        c.check(
            matches!(built(&[marker, "PATH=/bin"], BIN, "work"), Err(Error::Invalid(m)) if m.contains("do not nest")),
            "env shell: nesting is refused",
        );
    }
    c.check(built(&["SPAM_ENVX=1"], BIN, "work").is_ok(), "env shell: SPAM_ENVX is another variable");
    c.check(
        matches!(built(&[], BIN, "-bad"), Err(Error::Invalid(_)))
            && matches!(built(&[], BIN, "a=b"), Err(Error::Invalid(_)))
            && matches!(built(&[], BIN, "a\nb"), Err(Error::Invalid(_))),
        "env shell: hostile profile names never reach the environment",
    );
    c.check(
        matches!(built(&[], "/s:x/bin", "work"), Err(Error::Invalid(_)))
            && matches!(built(&[], "/s\x1b/bin", "work"), Err(Error::Invalid(_)))
            && matches!(built(&[], "relative/bin", "work"), Err(Error::Invalid(_))),
        "env shell: a directory PATH would misread is refused",
    );
    let owned = vec![b"PATH=/bin:\xff".to_vec()];
    c.check(
        matches!(env_shell::environment(&refs(&owned), BIN, "work"), Err(Error::Invalid(_))),
        "env shell: a PATH that is not UTF-8 is refused",
    );
    // The shell.
    c.check(shell(&[]).ok() == Some(env_shell::DEFAULT_SHELL.into()), "env shell: no SHELL starts /bin/slopsh");
    c.check(shell(&["SHELL="]).ok() == Some("/bin/slopsh".into()), "env shell: an empty SHELL starts /bin/slopsh");
    c.check(shell(&["SHELL=/usr/bin/zsh"]).ok() == Some("/usr/bin/zsh".into()), "env shell: SHELL is used");
    c.check(shell(&["SHELLX=/x", "SHELL=/y"]).ok() == Some("/y".into()), "env shell: SHELLX is another variable");
    for bad in ["SHELL=sh", "SHELL=./sh", "SHELL=/bin/sh\x1b[2J", "SHELL=/bin/\nsh"] {
        c.check(matches!(shell(&[bad]), Err(Error::Invalid(_))), "env shell: an unsafe SHELL is refused");
    }
    let long = alloc::format!("SHELL=/{}", "a".repeat(4095));
    c.check(matches!(shell(&[long.as_str()]), Err(Error::Invalid(_))), "env shell: an over-long SHELL is refused");
    let owned = vec![b"SHELL=/bin/\xff".to_vec()];
    c.check(matches!(env_shell::shell(&refs(&owned)), Err(Error::Invalid(_))), "env shell: a SHELL that is not UTF-8 is refused");
    // Command lines.
    for ok in ["doctor", "doctor --fix", "doctor --fix --yes --json", "doctor --user --root /s", "doctor --system",
               "env shell work", "env shell work --dry-run", "env shell work --dry-run --json", "env shell w.o_r-k --root /s"] {
        c.check(args(ok).is_ok(), &alloc::format!("arguments accepted: {}", ok));
    }
    for bad in ["doctor x", "doctor --profile work", "doctor --dry-run", "doctor --fix --dry-run", "check --fix",
                "install x --fix", "env", "env shell", "env create work", "env shell a b", "env shell -x",
                "env shell a:b", "env shell work --json", "env shell work --profile work", "env shell work --with x",
                "doctor --user --system"] {
        c.check(args(bad).is_err(), &alloc::format!("arguments refused: {}", bad));
    }
}
