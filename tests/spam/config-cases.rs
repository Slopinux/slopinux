//! Stage 8 #12 part 4 (D-132): the configuration files. The TOML subset's
//! statement lines, the file parser and validator (every refusal with its line),
//! command-line values, precedence, which files a command reads, the faithful
//! rewrite of `spam config set`, reading files on disk (missing, symbolic links,
//! modes, size) and `config::set` in a scratch home (modes, no change, leftovers,
//! the lock, an injected failure at every checkpoint, refusals).
use super::publish_fixture::{self as pf};
use super::Checks;
use alloc::{
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use core::sync::atomic::{AtomicUsize, Ordering};
use sloplibc::ffi;
use spam::{
    config::{self, Effective, Place, Read, Source, Values},
    fs::{self, Error, Fd},
    http::Limits,
    repo_http,
    scope::Kind,
    toml,
};

pub(super) fn run(c: &mut Checks) {
    located(c);
    parsing(c);
    values(c);
    precedence(c);
    places(c);
    rewriting(c);
    on_disk(c);
    setting(c);
    applying(c);
    commands(c);
}

fn strings(parts: &[&str]) -> Vec<String> {
    parts.iter().map(|s| s.to_string()).collect()
}

/// `toml::parse_located`: the full path and line of every statement.
fn located(c: &mut Checks) {
    let text = b"# c\na = 1\n[t]\nb.c = 2\n\n[u . v]\nw = { x = 1 }\r\n[[arr]]\ny = 'z'\n";
    match toml::parse_located(text) {
        Ok((table, lines)) => {
            c.check(Ok(table) == toml::parse(text), "toml located: the same table as parse");
            c.check(
                lines
                    == vec![
                        (strings(&["a"]), 2),
                        (strings(&["t"]), 3),
                        (strings(&["t", "b", "c"]), 4),
                        (strings(&["u", "v"]), 6),
                        (strings(&["u", "v", "w"]), 7),
                        (strings(&["arr"]), 8),
                        (strings(&["arr", "y"]), 9),
                    ],
                "toml located: paths and lines of keys, dotted keys, headers and inline tables",
            );
        }
        Err(_) => c.check(false, "toml located: a valid document"),
    }
    c.check(
        toml::parse_located(b"a = 1\na = 2\n").map(|_| ()) == toml::parse(b"a = 1\na = 2\n").map(|_| ()),
        "toml located: the same errors as parse",
    );
    if let Err(e) = toml::parse(b"a = 1\nb = \n") {
        c.check(format!("{}", e) == "line 2, column 5: unexpected '\\n'".replace("'\\n'", "character U+000A"), "toml: error text unchanged by the ErrorKind display");
    }
}

fn problem(text: &str) -> Option<(u32, u32, String)> {
    config::parse(text.as_bytes()).err().map(|p| (p.line, p.column, p.message))
}

fn parsing(c: &mut Checks) {
    let all = |a, b, d| -> Values { [a, b, d] };
    for (text, expected) in [
        ("", all(None, None, None)),
        ("# nothing\n\n", all(None, None, None)),
        ("[download]\n", all(None, None, None)),
        ("[download]\nconnect_timeout_ms = 1\nidle_timeout_ms = 2\nattempt_timeout_ms = 86400000\n", all(Some(1), Some(2), Some(86_400_000))),
        ("[download]\r\nidle_timeout_ms = 5_000 # five s\r\n", all(None, Some(5000), None)),
        ("download.idle_timeout_ms = 7\n", all(None, Some(7), None)),
        ("download = { attempt_timeout_ms = 9, connect_timeout_ms = 8 }\n", all(Some(8), None, Some(9))),
        ("[download]\n\"idle_timeout_ms\" = +3\n", all(None, Some(3), None)),
        ("  [ download ]  # t\n\tconnect_timeout_ms=4", all(Some(4), None, None)),
    ] {
        c.check(config::parse(text.as_bytes()) == Ok(expected), &format!("config parse: {:?}", text));
    }
    // Every refusal names its line (and the column for syntax errors).
    for (text, line, column, contains) in [
        ("[other]\nx = 1\n", 1, 0, "unknown key other"),
        ("x = 1\n", 1, 0, "unknown key x"),
        ("\n\n[download]\nfoo = 1\n", 4, 0, "unknown key download.foo"),
        ("[download]\nidle_timeout_ms = \"5\"\n", 2, 0, "download.idle_timeout_ms must be an integer"),
        ("[download]\nidle_timeout_ms = true\n", 2, 0, "must be an integer"),
        ("[download]\nidle_timeout_ms = [1]\n", 2, 0, "must be an integer"),
        ("[download.idle_timeout_ms]\n", 1, 0, "must be an integer"),
        ("[download]\nidle_timeout_ms = 0\n", 2, 0, "between 1 and 86400000 milliseconds (24 hours), not 0"),
        ("[download]\nidle_timeout_ms = -1\n", 2, 0, "not -1"),
        ("[download]\nattempt_timeout_ms = 86400001\n", 2, 0, "not 86400001"),
        ("[download]\nattempt_timeout_ms = 9223372036854775807\n", 2, 0, "not 9223372036854775807"),
        ("[download]\nattempt_timeout_ms = 4294967296\n", 2, 0, "not 4294967296"),
        ("download = 5\n", 1, 0, "download must be a table"),
        ("[[download]]\n", 1, 0, "download must be a table"),
        ("download = { idle_timeout_ms = 1, x = 2 }\n", 1, 0, "unknown key download.x"),
        ("[download]\nidle_timeout_ms = 1.5\n", 2, 19, "floating-point"),
        ("[download]\nidle_timeout_ms = 1\nidle_timeout_ms = 2\n", 3, 1, "key defined twice"),
        ("[download\n", 1, 10, "unexpected"),
        ("[download]\n[download]\n", 2, 1, "table defined twice"),
        ("\u{0}", 1, 1, "unexpected"),
        // The first problem in document order wins.
        ("[download]\nidle_timeout_ms = 0\nfoo = 1\n[zzz]\n", 2, 0, "idle_timeout_ms"),
        ("[aaa]\n[download]\nfoo = 1\n", 1, 0, "unknown key aaa"),
        ("[download]\nfoo = 1\n[aaa]\n", 2, 0, "unknown key download.foo"),
    ] {
        let got = problem(text);
        c.check(
            got.as_ref().is_some_and(|(l, col, m)| *l == line && *col == column && m.contains(contains)),
            &format!("config parse refuses {:?} at {}:{} ({:?})", text, line, column, got),
        );
    }
    // Large files: the line of the first problem in document order (not in the
    // table's key order), also at the very end of the file.
    let mut big = vec![
        (format!("[download]\nidle_timeout_ms = 1\n{}foo = 1\n", "# c\r\n\n".repeat(3000)), 6003, "download.foo"),
        (format!("[download]\n{}", (0..3000).rev().map(|i| format!("k{:04} = 1\n", i)).collect::<String>()), 2, "download.k2999"),
        ((0..3000).rev().map(|i| format!("[t{:04}]\n", i)).collect::<String>(), 1, "unknown key t2999"),
        (format!("download.idle_timeout_ms = 1\n{}", (0..3000).rev().map(|i| format!("a.k{:04}=1\n", i)).collect::<String>()), 2, "unknown key a"),
        (format!("{}\n[download.foo]\nbar = 1\n", "\n".repeat(2000)), 2002, "unknown key download.foo"),
        (format!("download.idle_timeout_ms = 1\n# c\ndownload.x = 1\n{}download.y = 1\n", "\n".repeat(500)), 3, "download.x"),
    ];
    big.push((format!("{}{}", big[0].0, "[zz]\n"), 6003, "download.foo"));
    for (text, line, contains) in &big {
        let got = problem(text);
        c.check(
            got.as_ref().is_some_and(|(l, col, m)| l == line && *col == 0 && m.contains(contains)),
            &format!("config parse refuses a large file at line {} ({:?}): got {:?}", line, contains, got),
        );
    }
    c.check(config::parse(b"[download]\nx = 1\xff\n").is_err_and(|p| p.message.contains("UTF-8")), "config parse: not UTF-8");
    let long = format!("{} = 1\n", "k".repeat(200));
    c.check(
        problem(&long).is_some_and(|(_, _, m)| m.contains(&format!("{}...", "k".repeat(64))) && !m.contains(&"k".repeat(65))),
        "config parse: a long unknown key is shortened in the message",
    );
    c.check(
        problem("\"a\\u0007b\" = 1\n").is_some_and(|(_, _, m)| !m.contains('\u{7}')),
        "config parse: control characters in a key are not printed",
    );
    let p = config::Problem { line: 3, column: 0, message: "m".to_string() };
    c.check(p.at("/f") == "/f:3: m", "config problem: FILE:LINE: message");
    let p = config::Problem { line: 3, column: 7, message: "m".to_string() };
    c.check(p.at("/f") == "/f:3:7: m", "config problem: FILE:LINE:COLUMN: message");
    let p = config::Problem { line: 0, column: 0, message: "m".to_string() };
    c.check(p.at("/f") == "/f: m", "config problem: FILE: message");
}

fn values(c: &mut Checks) {
    for (text, expected) in [("1", Some(1)), ("500", Some(500)), ("86400000", Some(86_400_000)), ("15000", Some(15000))] {
        c.check(config::value(text).ok() == expected, &format!("config value: {}", text));
    }
    for text in [
        "", "0", "-1", "+1", "01", "1_000", "1s", "1.5", " 1", "1 ", "86400001", "4294967296",
        "99999999999999999999", "١", "0x10",
    ] {
        c.check(config::value(text).is_err(), &format!("config value refused: {:?}", text));
    }
    for (i, s) in config::SETTINGS.iter().enumerate() {
        c.check(config::index(s.key) == Some(i), "config index: every key");
        c.check(config::known().contains(s.key), "config known: names every key");
    }
    for key in ["", "download", "idle_timeout_ms", "download.idle_timeout_ms ", "Download.idle_timeout_ms", "download.total_ms"] {
        c.check(config::index(key).is_none(), &format!("config index refuses {:?}", key));
    }
    c.check(
        [config::SETTINGS[0].default, config::SETTINGS[1].default, config::SETTINGS[2].default]
            == [spam::http::DEFAULT_CONNECT_MS, spam::http::DEFAULT_IDLE_MS, spam::http::DEFAULT_TOTAL_MS],
        "config defaults: the download library's defaults",
    );
}

fn precedence(c: &mut Checks) {
    let defaults = config::combine(&[]);
    c.check(
        defaults == Effective { values: [15_000, 30_000, 3_600_000], sources: [Source::Default; 3] },
        "config combine: no file gives the defaults",
    );
    c.check(defaults.limits() == Limits::DEFAULT, "config combine: default limits");
    let e = config::combine(&[
        (Source::System, [Some(1), Some(2), None]),
        (Source::User, [None, Some(20), None]),
    ]);
    c.check(
        e == Effective { values: [1, 20, 3_600_000], sources: [Source::System, Source::User, Source::Default] },
        "config combine: the user file wins for a key both set; others keep their source",
    );
    c.check(e.limits() == Limits { connect_ms: 1, idle_ms: 20, total_ms: 3_600_000 }, "config combine: limits");
    c.check(
        Source::Default.text() == "default" && Source::System.text() == "system" && Source::User.text() == "user",
        "config source: names",
    );
}

fn places(c: &mut Checks) {
    let place = |source, path: &str| Place { source, path: path.to_string() };
    c.check(
        config::places(Kind::User, false, Some("/home/u/"), "/etc/spam/config.toml")
            == vec![
                place(Source::System, "/etc/spam/config.toml"),
                place(Source::User, "/home/u/.config/spam/config.toml"),
            ],
        "config places: a user-scope command reads the system file, then the user file",
    );
    c.check(
        config::places(Kind::System, false, Some("/root"), "/etc/spam/config.toml")
            == vec![place(Source::System, "/etc/spam/config.toml")],
        "config places: a system-scope command reads the system file only",
    );
    for kind in [Kind::User, Kind::System] {
        c.check(config::places(kind, true, Some("/home/u"), "/etc/spam/config.toml").is_empty(), "config places: --root reads none");
    }
    for home in [None, Some("/"), Some("//"), Some("relative"), Some("")] {
        c.check(
            config::places(Kind::User, false, home, "/s") == vec![place(Source::System, "/s")],
            "config places: no usable HOME, no user file",
        );
    }
    c.check(config::user_file("//home//u/") == "/home/u/.config/spam/config.toml", "config user file: normalised");
    c.check(config::SYSTEM_FILE == "/etc/spam/config.toml", "config system file: answer 12");
}

/// `set_text`: (old text, key index, value, the expected new text or None).
fn rewriting(c: &mut Checks) {
    let cases: &[(&str, usize, u32, Option<&str>)] = &[
        ("", 1, 500, Some("[download]\nidle_timeout_ms = 500\n")),
        ("# mine\n", 1, 500, Some("# mine\n\n[download]\nidle_timeout_ms = 500\n")),
        ("# mine", 1, 500, Some("# mine\n\n[download]\nidle_timeout_ms = 500\n")),
        (
            "# a\n[download]  # t\nidle_timeout_ms = 1_000 # one\n# z\n",
            1,
            2000,
            Some("# a\n[download]  # t\nidle_timeout_ms = 2000 # one\n# z\n"),
        ),
        (
            "[download]\nidle_timeout_ms = 1\n",
            0,
            3,
            Some("[download]\nconnect_timeout_ms = 3\nidle_timeout_ms = 1\n"),
        ),
        ("[download]", 0, 3, Some("[download]\nconnect_timeout_ms = 3\n")),
        ("[download]\r\n# x\r\n", 2, 9, Some("[download]\r\nattempt_timeout_ms = 9\r\n# x\r\n")),
        ("# x\r\n", 2, 9, Some("# x\r\n\r\n[download]\r\nattempt_timeout_ms = 9\r\n")),
        ("download.idle_timeout_ms = 1\n", 1, 2, Some("download.idle_timeout_ms = 2\n")),
        ("download . idle_timeout_ms=1#c\n", 1, 2, Some("download . idle_timeout_ms=2#c\n")),
        ("\t[ download ]\n\tidle_timeout_ms\t=\t+1\t\n", 1, 2, Some("\t[ download ]\n\tidle_timeout_ms\t=\t2\t\n")),
        // Forms set does not change without touching other content: refused.
        ("download.idle_timeout_ms = 1\n", 0, 2, None),
        ("download = { idle_timeout_ms = 1 }\n", 1, 2, None),
        ("download = { idle_timeout_ms = 1 }\n", 0, 2, None),
        ("[download]\n\"idle_timeout_ms\" = 1\n", 1, 2, None),
        ("[\"download\"]\nidle_timeout_ms = 1\n", 1, 2, None),
        ("[\"download\"]\n", 0, 2, None),
        // An invalid file is never rewritten.
        ("[download]\nfoo = 1\n", 1, 2, None),
        ("[download\n", 1, 2, None),
    ];
    for (old, index, value, expected) in cases {
        let got = config::set_text(old.as_bytes(), *index, *value).map(|(_, new)| new);
        c.check(
            got.as_deref().ok() == *expected,
            &format!("config set_text: {:?} {} = {} gives {:?}, got {:?}", old, index, value, expected, got),
        );
    }
    match config::set_text(b"[download]\nidle_timeout_ms = 1\n", 1, 2) {
        Ok((before, _)) => c.check(before == [None, Some(1), None], "config set_text: returns the old values"),
        Err(_) => c.check(false, "config set_text: returns the old values"),
    }
    c.check(
        config::set_text(b"[download]\nidle_timeout_ms = 1\n", 3, 2).is_err(),
        "config set_text: an unknown index is refused",
    );
    // The result must still be a file spam reads: at most MAX_BYTES.
    let padded = |size: usize| {
        let body = "[download]\nidle_timeout_ms = 1\n";
        format!("{}\n{}", "#".repeat(size - body.len() - 1), body)
    };
    let full = padded(config::MAX_BYTES);
    c.check(full.len() == 65_536 && config::parse(full.as_bytes()).is_ok(), "config set_text: a full file is valid");
    let same = config::set_text(full.as_bytes(), 1, 2).map(|(_, new)| new.len());
    c.check(same == Ok(65_536), &format!("config set_text: a result of 65,536 bytes is written, got {:?}", same));
    let grown = config::set_text(padded(config::MAX_BYTES - 1).as_bytes(), 1, 10).map(|(_, new)| new.len());
    c.check(grown == Ok(65_536), &format!("config set_text: growing to 65,536 bytes is written, got {:?}", grown));
    match config::set_text(full.as_bytes(), 1, 10) {
        Err(why) => c.check(
            why.contains("larger than 65536 bytes"),
            &format!("config set_text: a result of 65,537 bytes is refused with the limit, got {:?}", why),
        ),
        Ok((_, new)) => c.check(false, &format!("config set_text: a result of {} bytes is refused", new.len())),
    }
}

static FAIL_AT: AtomicUsize = AtomicUsize::new(0);
static STEPS: AtomicUsize = AtomicUsize::new(0);
fn hook(_label: &str) -> fs::Result<()> {
    let n = STEPS.fetch_add(1, Ordering::Relaxed) + 1;
    if FAIL_AT.load(Ordering::Relaxed) == n {
        return Err(Error::Invalid("injected"));
    }
    Ok(())
}

fn write(dir: &Fd, name: &str, bytes: &[u8], mode: u32) -> bool {
    let _ = dir.unlink(name);
    dir.write_new_mode(name, bytes, mode).is_ok()
}

fn mode_of(dir: &Fd, name: &str) -> Option<u32> {
    fs::lstat(dir, name).ok().map(|s| s.st_mode & 0o7777)
}

fn broken_with(r: &Read, text: &str) -> bool {
    matches!(r, Read::Broken(m) if m.contains(text))
}

fn on_disk(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("config-read") else {
        c.check(false, "config read: scratch directory");
        return;
    };
    let user = |p: &str| Place { source: Source::User, path: p.to_string() };
    let file = format!("{}/spam/config.toml", path);
    c.check(config::read(&user(&file)) == Read::Missing, "config read: a missing directory is a missing file");
    let Ok(dir) = top.mkdir_mode("spam", 0o700) else {
        c.check(false, "config read: directory");
        return;
    };
    c.check(config::read(&user(&file)) == Read::Missing, "config read: a missing file sets nothing");
    c.check(write(&dir, "config.toml", b"[download]\nidle_timeout_ms = 5\n", 0o600), "config read: write");
    c.check(config::read(&user(&file)) == Read::Values([None, Some(5), None]), "config read: a valid file");
    c.check(write(&dir, "config.toml", b"[download]\nidle_timeout_ms = 5\n", 0o644), "config read: write 0644");
    c.check(config::read(&user(&file)) == Read::Values([None, Some(5), None]), "config read: 0644 is fine");
    for mode in [0o620, 0o602, 0o666] {
        c.check(write(&dir, "config.toml", b"", mode), "config read: write");
        c.check(
            broken_with(&config::read(&user(&file)), "not writable by group or others"),
            "config read: a file writable by group or others is refused",
        );
    }
    c.check(write(&dir, "config.toml", b"\n[download]\nfoo = 1\n", 0o600), "config read: write");
    c.check(
        config::read(&user(&file)) == Read::Broken(format!("{}:3: unknown key download.foo (spam config knows {})", file, config::known())),
        "config read: an invalid file is refused with FILE:LINE",
    );
    let big = vec![b'#'; config::MAX_BYTES + 1];
    c.check(write(&dir, "config.toml", &big, 0o600), "config read: write large");
    c.check(broken_with(&config::read(&user(&file)), "larger than 65536 bytes"), "config read: too large");
    let mut fits = vec![b'#'; config::MAX_BYTES - 1];
    fits.push(b'\n');
    c.check(write(&dir, "config.toml", &fits, 0o600), "config read: write the largest");
    c.check(config::read(&user(&file)) == Read::Values([None; 3]), "config read: the largest file is read");
    let _ = dir.unlink("config.toml");
    c.check(dir.mkdir_mode("config.toml", 0o700).is_ok(), "config read: a directory in its place");
    c.check(broken_with(&config::read(&user(&file)), "not a regular file"), "config read: a directory is refused");
    pf::remove_tree(&dir, "config.toml");
    c.check(write(&dir, "real.toml", b"[download]\nidle_timeout_ms = 5\n", 0o600), "config read: write");
    c.check(dir.link("config.toml", "real.toml").is_ok(), "config read: a symbolic link");
    c.check(broken_with(&config::read(&user(&file)), "symbolic link"), "config read: a link to a file is refused");
    let _ = dir.unlink("config.toml");
    // A symbolic link in the directory path.
    c.check(top.link("linked", "spam").is_ok(), "config read: a linked directory");
    c.check(write(&dir, "config.toml", b"", 0o600), "config read: write");
    c.check(
        broken_with(&config::read(&user(&format!("{}/linked/config.toml", path))), "symbolic link"),
        "config read: a symbolic link in the directory path is refused",
    );
    // The directory must not be writable by group or others.
    c.check(dir.mode(0o770).is_ok(), "config read: chmod");
    c.check(
        broken_with(&config::read(&user(&file)), "is writable by group or others"),
        "config read: a group-writable directory",
    );
    c.check(dir.mode(0o755).is_ok(), "config read: chmod");
    c.check(config::read(&user(&file)) == Read::Values([None; 3]), "config read: a 0755 directory is fine");
    // The system file must belong to its owner (root; here the test override).
    let system = Place { source: Source::System, path: file.clone() };
    config::set_system_file("/nonexistent", u32::MAX);
    c.check(broken_with(&config::read(&system), "owned by uid 4294967295"), "config read: a system file of another owner is refused");
    config::set_system_file("/nonexistent", fs::uid());
    c.check(config::read(&system) == Read::Values([None; 3]), "config read: the system file of its owner");
    c.check(
        config::read(&user("relative/config.toml")) != Read::Missing && config::read(&user("/")) != Read::Missing,
        "config read: not an absolute file path",
    );
    drop(dir);
    pf::remove_tree(&top, "spam");
    let _ = top.unlink("linked");
}

fn setting(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("config-set") else {
        c.check(false, "config set: scratch directory");
        return;
    };
    let Ok(home) = top.mkdir_mode("home", 0o700) else {
        c.check(false, "config set: home");
        return;
    };
    let home_path = format!("{}/home", path);
    let file = format!("{}/.config/spam/config.toml", home_path);
    let set = |i, v| config::set(Kind::User, Some(&home_path), i, v, hook);
    STEPS.store(0, Ordering::Relaxed);
    match set(1, 500) {
        Ok(done) => c.check(
            done.changed && done.previous.is_none() && done.path == file && done.source == Source::User,
            "config set: creates the file",
        ),
        Err(_) => c.check(false, "config set: creates the file"),
    }
    c.check(STEPS.load(Ordering::Relaxed) == 4, "config set: four checkpoints");
    let Ok(config_dir) = home.dir(".config") else {
        c.check(false, "config set: ~/.config created");
        return;
    };
    let Ok(dir) = config_dir.dir("spam") else {
        c.check(false, "config set: ~/.config/spam created");
        return;
    };
    c.check(mode_of(&home, ".config") == Some(0o700) && mode_of(&config_dir, "spam") == Some(0o700), "config set: directories 0700");
    c.check(mode_of(&dir, "config.toml") == Some(0o600), "config set: the user file is 0600");
    c.check(
        config::read(&Place { source: Source::User, path: file.clone() }) == Read::Values([None, Some(500), None]),
        "config set: the value is read back",
    );
    STEPS.store(0, Ordering::Relaxed);
    c.check(
        set(1, 500).is_ok_and(|d| !d.changed && d.previous == Some(500)) && STEPS.load(Ordering::Relaxed) == 1,
        "config set: the same value changes nothing",
    );
    // An existing 0644 file becomes 0600; comments stay.
    c.check(write(&dir, "config.toml", b"# keep\n[download]\nidle_timeout_ms = 1 # x\n", 0o644), "config set: write");
    c.check(set(1, 2).is_ok_and(|d| d.changed && d.previous == Some(1)), "config set: changes a value");
    let text = dir.read("config.toml", 4096, false).unwrap_or_default();
    c.check(text == b"# keep\n[download]\nidle_timeout_ms = 2 # x\n", "config set: every other byte kept");
    c.check(mode_of(&dir, "config.toml") == Some(0o600), "config set: the file gets mode 0600");
    // Leftover temporary files are removed; a foreign entry with such a name stays.
    let leftover = ".tmp-0123456789abcdef0123456789abcdef";
    let foreign = ".tmp-fedcba9876543210fedcba9876543210";
    c.check(write(&dir, leftover, b"x", 0o600), "config set: a leftover");
    c.check(dir.mkdir_mode(foreign, 0o700).is_ok(), "config set: a foreign leftover name");
    c.check(set(0, 7).is_ok_and(|d| d.removed == vec![leftover.to_string()]), "config set: removes leftovers");
    c.check(mode_of(&dir, leftover).is_none() && mode_of(&dir, foreign).is_some(), "config set: only plain files of the owner");
    pf::remove_tree(&dir, foreign);
    // An injected failure at each checkpoint: before the rename the file is
    // unchanged; from the rename on the change is uncertain but complete.
    for step in 1..=4 {
        c.check(write(&dir, "config.toml", b"[download]\nidle_timeout_ms = 1\n", 0o600), "config set: write");
        STEPS.store(0, Ordering::Relaxed);
        FAIL_AT.store(step, Ordering::Relaxed);
        let result = set(1, 9);
        FAIL_AT.store(0, Ordering::Relaxed);
        let now = config::read(&Place { source: Source::User, path: file.clone() });
        let expected = if step <= 2 { Some(1) } else { Some(9) };
        c.check(result.is_err(), &format!("config set: the failure at step {} is reported", step));
        c.check(now == Read::Values([None, expected, None]), &format!("config set: the file after a failure at step {}", step));
        if step >= 3 {
            c.check(
                matches!(&result, Err(Error::Repo("commit-uncertain", m)) if m.contains(&file)),
                "config set: a failure after the rename is commit-uncertain",
            );
        }
        let names = dir.children(".").unwrap_or_default();
        c.check(names.len() <= 2, "config set: at most one leftover");
        c.check(set(1, 9).is_ok() && dir.children(".").unwrap_or_default() == vec!["config.toml".to_string()], "config set: a retry cleans up");
    }
    // Refusals: an invalid file, a form it cannot rewrite, a symbolic link, the lock.
    c.check(write(&dir, "config.toml", b"[download]\nfoo = 1\n", 0o600), "config set: write");
    c.check(
        matches!(set(1, 3), Err(Error::Repo("invalid", m)) if m.contains(&format!("{}:2:", file)) && m.contains("correct it by hand")),
        "config set: an invalid file is refused with FILE:LINE",
    );
    c.check(dir.read("config.toml", 4096, false).unwrap_or_default() == b"[download]\nfoo = 1\n", "config set: the invalid file is left alone");
    c.check(write(&dir, "config.toml", b"download = { idle_timeout_ms = 1 }\n", 0o600), "config set: write");
    c.check(
        matches!(set(1, 3), Err(Error::Repo("invalid", m)) if m.contains("edit the file by hand")),
        "config set: a form it cannot rewrite is refused",
    );
    c.check(write(&dir, "config.toml", b"", 0o620), "config set: write group-writable");
    c.check(
        matches!(set(1, 3), Err(Error::Repo("invalid", m)) if m.contains("not writable by group or others")),
        "config set: an unsafe file is refused",
    );
    let _ = dir.unlink("config.toml");
    c.check(write(&dir, "other", b"", 0o600) && dir.link("config.toml", "other").is_ok(), "config set: link");
    c.check(matches!(set(1, 3), Err(Error::Repo("invalid", m)) if m.contains("symbolic link")), "config set: a symbolic link is refused");
    c.check(dir.unlink("config.toml").is_ok() && dir.unlink("other").is_ok(), "config set: unlink");
    // SAFETY: an open directory descriptor; LOCK_EX|LOCK_NB.
    let held = unsafe { ffi::flock(dir.0, 6) } == 0;
    let other = config_dir.dir("spam");
    c.check(held && other.is_ok(), "config set: hold the lock");
    c.check(matches!(set(1, 3), Err(Error::Repo("busy", _))), "config set: busy while another holds the lock");
    // SAFETY: unlocks the lock taken above.
    unsafe { ffi::flock(dir.0, 8) };
    c.check(set(1, 3).is_ok(), "config set: after the lock is released");
    drop(other);
    // A symbolic link or an unsafe directory on the way.
    pf::remove_tree(&home, ".config");
    c.check(top.mkdir_mode("elsewhere", 0o700).is_ok() && home.link(".config", "../elsewhere").is_ok(), "config set: link");
    c.check(matches!(set(1, 3), Err(Error::Repo("invalid", m)) if m.contains("symbolic link")), "config set: ~/.config as a link is refused");
    c.check(mode_of(&top, "elsewhere").is_some() && top.dir("elsewhere").is_ok_and(|d| d.children(".").unwrap_or_default().is_empty()), "config set: nothing created through the link");
    let _ = home.unlink(".config");
    c.check(home.mkdir_mode(".config", 0o777).is_ok(), "config set: an unsafe ~/.config");
    c.check(
        matches!(set(1, 3), Err(Error::Repo("invalid", m)) if m.contains("not writable by group or others")),
        "config set: a world-writable ~/.config is refused",
    );
    c.check(
        config::set(Kind::User, None, 1, 3, hook).is_err() && config::set(Kind::User, Some("/"), 1, 3, hook).is_err(),
        "config set: needs HOME",
    );
    c.check(config::set(Kind::User, Some(&home_path), 3, 3, hook).is_err(), "config set: an unknown index");
    // The system file (the test override, owned by the caller): 0644 in a 0755
    // directory created below an existing one.
    let system = format!("{}/etc/spam/config.toml", path);
    c.check(top.mkdir_mode("etc", 0o755).is_ok(), "config set: etc");
    config::set_system_file(&system, fs::uid());
    c.check(config::set(Kind::System, None, 2, 60_000, hook).is_ok_and(|d| d.changed && d.source == Source::System), "config set: the system file");
    let etc = top.dir("etc");
    c.check(etc.as_ref().is_ok_and(|e| mode_of(e, "spam") == Some(0o755)), "config set: the system directory is 0755");
    c.check(
        etc.and_then(|e| e.dir("spam")).is_ok_and(|d| mode_of(&d, "config.toml") == Some(0o644)),
        "config set: the system file is 0644",
    );
    config::set_system_file(&format!("{}/missing/spam/config.toml", path), fs::uid());
    c.check(config::set(Kind::System, None, 2, 60_000, hook).is_err(), "config set: the system file's parent must exist");
    config::set_system_file("/nonexistent/spam/config.toml", fs::uid());
    drop((dir, config_dir, home));
    pf::remove_tree(&top, "home");
    pf::remove_tree(&top, "elsewhere");
    pf::remove_tree(&top, "etc");
}

/// `apply` changes the limits in use for configured keys only and refuses a
/// file that cannot be used.
fn applying(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("config-apply") else {
        c.check(false, "config apply: scratch directory");
        return;
    };
    let Ok(dir) = top.mkdir_mode("etc", 0o755) else {
        c.check(false, "config apply: etc");
        return;
    };
    let system = format!("{}/etc/config.toml", path);
    config::set_system_file(&system, fs::uid());
    let custom = Limits { connect_ms: 11, idle_ms: 22, total_ms: 33 };
    repo_http::set_limits(custom);
    c.check(
        config::apply(Kind::System, false, None).is_ok() && repo_http::limits() == custom,
        "config apply: no file keeps the limits in use",
    );
    c.check(write(&dir, "config.toml", b"[download]\nidle_timeout_ms = 44\n", 0o644), "config apply: write");
    c.check(
        config::apply(Kind::System, false, None).is_ok()
            && repo_http::limits() == Limits { connect_ms: 11, idle_ms: 44, total_ms: 33 },
        "config apply: a configured key replaces only its limit",
    );
    repo_http::set_limits(custom);
    c.check(
        config::apply(Kind::System, true, None).is_ok() && repo_http::limits() == custom,
        "config apply: --root reads no file",
    );
    c.check(write(&dir, "config.toml", b"[download]\nidle_timeout_ms = 0\n", 0o644), "config apply: write");
    c.check(
        matches!(config::apply(Kind::System, false, None), Err(Error::Repo("invalid", m)) if m.contains(&format!("{}:2:", system)))
            && repo_http::limits() == custom,
        "config apply: an invalid file refuses and changes nothing",
    );
    c.check(
        config::load(Kind::System, false, None).broken().is_some_and(|m| m.contains("not 0")),
        "config load: the report names the problem",
    );
    repo_http::set_limits(Limits::DEFAULT);
    config::set_system_file("/nonexistent/spam/config.toml", fs::uid());
    drop(dir);
    pf::remove_tree(&top, "etc");
}

/// Which command lines read the configuration files before they run
/// (`cli::reads_configuration`, the same `downloads()` `execute` uses): every
/// command spam accepts, each classified here. This proves the classification of
/// these command lines, so a listed command added to `downloads()` or removed
/// from it is noticed (a new command must be added to this list by hand); it does
/// not prove which commands open a transport (that is read in the code:
/// `repo_cli::transport` and `install::prepare`), nor that the limits `apply`
/// sets stay in effect until the download starts (the HTTP host suite's
/// `configured_limits()` measures that against slow servers).
fn commands(c: &mut Checks) {
    let root = "0".repeat(64);
    let downloading: &[&[&str]] = &[
        &["install", "hello"],
        &["install", "hello@1.2"],
        &["install", "--binary", "hello"],
        &["install", "--build", "hello", "--sign-key", "/key"],
        &["fetch-recipe", "hello@1.2", "--output", "/out"],
        &["install", "hello", "--dry-run", "--json"],
        &["install", "hello", "--user"],
        &["update"],
        &["update", "core"],
        &["repo", "update"],
        &["repo", "update", "core"],
        &["repo", "add", "core", "http://example.org/r", "--root-sha256", &root],
        &["repo", "add", "core", "/srv/repo", "--root-sha256", &root],
        // Stage 8 #12 parts 2 and 3: they fetch archives as `install NAME` does.
        &["upgrade"],
        &["upgrade", "hello"],
        &["upgrade", "hello", "--dry-run"],
        &["import", "/tmp/list"],
        &["import", "/tmp/list", "--dry-run", "--profile", "work"],
        // Stage 8 #11 (D-133, D-139): sources and build dependencies.
        &["build", "/tmp/r", "--sign-key", "/tmp/k"],
        &["build", "/tmp/r", "--sign-key", "/tmp/k", "--install", "--time-limit", "60"],
    ];
    let other: &[&[&str]] = &[
        &["install", "./hello.slpkg", "--key", "k"],
        &["install", "hello.slpkg", "--key", "k"],
        &["install", "hello", "--with", "./a.slpkg", "--key", "k"],
        &["remove", "hello"],
        &["list"],
        &["list", "hello"],
        &["info", "hello"],
        &["owns", "/bin/x"],
        &["files", "hello"],
        &["verify", "hello"],
        &["check"],
        &["mark-explicit", "hello"],
        &["mark-dependency", "hello"],
        &["protect", "hello"],
        &["unprotect", "hello"],
        &["versions", "hello"],
        &["current", "hello"],
        &["use", "hello@1"],
        &["pin", "hello"],
        &["unpin", "hello"],
        &["deps", "hello"],
        &["rdeps", "hello"],
        &["graph", "hello"],
        &["autoremove"],
        &["profile", "list"],
        &["profile", "create", "work"],
        &["profile", "remove", "work", "--yes"],
        &["repo", "list"],
        &["repo", "remove", "core"],
        &["repo", "remove", "--forget", "core"],
        &["repo", "set-mirrors", "core"],
        &["search", "text"],
        &["config"],
        &["config", "set", "download.idle_timeout_ms", "5"],
        &["key", "generate", "/tmp/k"],
        // Stage 8 #12 parts 1–3 and 5–7 (and main's D-120/D-130 commands):
        // nothing here contacts a server.
        &["outdated"],
        &["lock"],
        &["unlock"],
        &["export", "/tmp/list"],
        &["history"],
        &["transaction", "list"],
        &["rollback"],
        &["clean", "--yes"],
        &["cache", "clean", "--yes"],
        &["doctor"],
        &["doctor", "--fix", "--yes"],
        &["env", "shell", "work"],
        &["repo", "set-ca", "core", "/tmp/ca.pem"],
        &["repo", "clean", "/srv/repo", "--root-sha256", &root],
        // `spam package` signs a tree and downloads nothing (D-133).
        &["package", "/tmp/r", "--sign-key", "/tmp/k"],
        &["--help"],
        &["--version"],
    ];
    let line = |words: &[&str]| -> Vec<String> {
        let mut args = vec!["spam".to_string()];
        args.extend(words.iter().map(|w| w.to_string()));
        args
    };
    for (lines, expected) in [(downloading, true), (other, false)] {
        for words in lines {
            let args = line(words);
            let refs: Vec<&[u8]> = args.iter().map(|a| a.as_bytes()).collect();
            let got = spam::cli::reads_configuration(&refs);
            c.check(
                got == Ok(expected),
                &format!("config commands: {:?} reads the configuration: {}, got {:?}", words, expected, got),
            );
        }
    }
    c.check(spam::cli::reads_configuration(&[b"spam", b"install"]).is_err(), "config commands: a bad command line is an error");
}
