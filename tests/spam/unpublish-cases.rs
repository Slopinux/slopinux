//! Stage 8 #9 part 4 (D-130): `spam repo unpublish`. The removal records of the
//! targets format, the removal model (operands, the dependents rule, the
//! never-again rule), the command line, the pending-release check of a removal,
//! and the command on a scratch repository read by the real client workflow,
//! with every checkpoint of an interrupted run.
use super::publish_fixture::{self as pf, Keys, FAR, NAME, T};
use super::Checks;
use alloc::{
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    fs::Error,
    package,
    publish::{self, Unpublish},
    publish_cli,
    repo_metadata::{Document, Header, Removed, Role, Target, Targets},
};

pub(super) fn run(c: &mut Checks) {
    format(c);
    model(c);
    lines(c);
    flows(c);
    interrupted(c);
    pending_checks(c);
    clean(c);
    cosigning(c);
    pending_recipes(c);
    root_plans(c);
    selection(c);
    clean_choice(c);
}

fn entry(name: &str, version: &str, architecture: &[&str], runtime: &[&str], provides: &[&str]) -> Target {
    let strings = |items: &[&str]| items.iter().map(|s| s.to_string()).collect::<Vec<_>>();
    let sha256 = package::sha256(format!("{} {} {:?}", name, version, architecture).as_bytes());
    Target {
        name: name.to_string(),
        version: version.to_string(),
        description: format!("{} package", name),
        architecture: strings(architecture),
        url: publish::archive_path(&sha256),
        length: 100,
        sha256,
        keys: vec![pf::key(7)],
        runtime: strings(runtime),
        build: Vec::new(),
        optional: Vec::new(),
        provides: strings(provides),
        conflicts: Vec::new(),
    }
}

fn doc(packages: Vec<Target>, removed: Vec<Removed>) -> Targets {
    Targets {
        header: Header { repository: NAME.to_string(), version: 1, issued: T, expires: FAR },
        packages,
        recipes: Vec::new(),
        unread: Vec::new(),
        removed,
    }
}

/// Parses `doc`'s JSON text after `edit` changed its value.
fn parses_edited(d: &Targets, edit: impl FnOnce(&mut spam::json::Json)) -> bool {
    let mut value = d.to_json();
    edit(&mut value);
    Targets::parse(&spam::json::to_string(&value)).is_ok()
}

fn removed_list(value: &mut spam::json::Json) -> Option<&mut Vec<spam::json::Json>> {
    match value {
        spam::json::Json::Object(m) => match m.get_mut("removed") {
            Some(spam::json::Json::Array(items)) => Some(items),
            _ => None,
        },
        _ => None,
    }
}

/// The `removed` member of the targets format.
fn format(c: &mut Checks) {
    let hello = entry("hello", "1.0.0", &["x86_64"], &[], &[]);
    let old = entry("hello", "0.9.0", &["x86_64"], &[], &[]);
    let plain = doc(vec![hello.clone()], Vec::new());
    let text = plain.document();
    c.check(text.as_ref().is_ok_and(|t| !t.contains("removed")), "format: a document without removals has no removed member (existing files unchanged)");
    let record = Removed::of(&old, "security issue CVE-1");
    let with = doc(vec![hello.clone()], vec![record.clone()]);
    let text = with.document();
    c.check(text.as_ref().is_ok_and(|t| t.contains("\"removed\"")), "format: removals are written as the removed member");
    c.check(text.as_ref().ok().and_then(|t| Targets::parse(t).ok()) == Some(with.clone()), "format: a document with removals reads back the same");
    c.check(with.removal("hello", "0.9.0").is_some_and(|r| r.reason == "security issue CVE-1"), "format: the record of a removed version is found with its reason");
    c.check(with.removal("hello", "0.9.0+build7").is_some(), "format: build metadata does not tell a removed version apart");
    c.check(with.removal("hello", "1.0.0").is_none() && with.removed_of("hello").len() == 1, "format: other versions have no record");
    c.check(!parses_edited(&with, |v| {
        if let Some(items) = removed_list(v) {
            items.clear();
        }
    }), "format: an empty removed member is refused (written only when there is a record)");
    c.check(!parses_edited(&with, |v| {
        if let Some(spam::json::Json::Object(r)) = removed_list(v).and_then(|i| i.first_mut()) {
            r.insert("when".to_string(), spam::json::Json::from_u64(1));
        }
    }), "format: an unknown field in a record is refused");
    c.check(!parses_edited(&with, |v| {
        if let Some(spam::json::Json::Object(r)) = removed_list(v).and_then(|i| i.first_mut()) {
            r.remove("sha256");
        }
    }), "format: a record without its archive SHA-256 is refused");
    c.check(!parses_edited(&with, |v| {
        if let spam::json::Json::Object(m) = v {
            m.insert("removed".to_string(), spam::json::Json::Object(Default::default()));
        }
    }), "format: removed must be an array");
    for (reason, what) in [("", "an empty reason"), ("line\nbreak", "a control character in the reason"), ("bell\u{7}", "a BEL in the reason")] {
        let mut r = record.clone();
        r.reason = reason.to_string();
        c.check(doc(vec![hello.clone()], vec![r]).document().is_err(), &format!("format: {} is refused", what));
    }
    let mut long = record.clone();
    long.reason = "x".repeat(4096);
    c.check(doc(vec![hello.clone()], vec![long.clone()]).document().is_ok(), "format: a 4,096-byte reason is accepted");
    long.reason.push('x');
    c.check(doc(vec![hello.clone()], vec![long]).document().is_err(), "format: a 4,097-byte reason is refused");
    let mut bidi = record.clone();
    bidi.reason = "safe \u{202e}txt.exe".to_string();
    c.check(doc(vec![hello.clone()], vec![bidi]).document().is_ok(), "format: format characters are allowed in the reason (escaped when printed, as descriptions)");
    for (bad, what) in [
        (Removed { name: "-x".to_string(), ..record.clone() }, "an invalid name"),
        (Removed { version: "not a version!".to_string(), ..record.clone() }, "an invalid version"),
        (Removed { architecture: Vec::new(), ..record.clone() }, "no architecture"),
        (Removed { architecture: vec!["x86_64".to_string(), "any".to_string()], ..record.clone() }, "any beside another architecture"),
    ] {
        c.check(doc(Vec::new(), vec![bad]).document().is_err(), &format!("format: a record with {} is refused", what));
    }
    // The never-again rule inside one signed document.
    c.check(doc(vec![old.clone()], vec![record.clone()]).document().is_err(), "format: a package entry with a removed name and version is refused");
    let twin = entry("hello", "0.9.0+rebuilt", &["aarch64"], &[], &[]);
    c.check(doc(vec![twin], vec![record.clone()]).document().is_err(), "format: a build-metadata twin of a removed version on another architecture is refused");
    let other = entry("hello", "0.9.1", &["x86_64"], &[], &[]);
    c.check(doc(vec![other], vec![record.clone()]).document().is_ok(), "format: another version of a removed name is fine");
    let arm = Removed { architecture: vec!["aarch64".to_string()], sha256: [9; 32], ..record.clone() };
    c.check(doc(Vec::new(), vec![record.clone(), arm]).document().is_ok(), "format: records of disjoint architectures of one version (removed together)");
    c.check(doc(Vec::new(), vec![record.clone(), Removed { sha256: [9; 32], ..record.clone() }]).document().is_err(), "format: two records of one version and architecture are refused");
}

fn ops(words: &[&str]) -> Vec<Unpublish> {
    words.iter().filter_map(|w| Unpublish::parse(w)).collect()
}

fn code(r: &Result<(Targets, Vec<Removed>), Error>) -> &'static str {
    match r {
        Ok(_) => "ok",
        Err(Error::Repo(code, _)) => code,
        Err(_) => "other",
    }
}

/// `publish::unpublished`: what one run removes, and what it refuses.
fn model(c: &mut Checks) {
    c.check(Unpublish::parse("hello") == Some(Unpublish { name: "hello".to_string(), version: None }), "model: NAME parses");
    c.check(Unpublish::parse("hello@1.2.0").is_some_and(|u| u.version.as_deref() == Some("1.2.0")), "model: NAME@VERSION parses");
    for bad in ["", "@1.0.0", "hello@", "hello@>=1.0.0", "hello@1.*", "-x@1.0.0", "a b"] {
        c.check(Unpublish::parse(bad).is_none(), &format!("model: operand {:?} is refused", bad));
    }
    let lib1 = entry("libgreet", "1.0.0", &["x86_64"], &[], &[]);
    let lib2 = entry("libgreet", "2.0.0", &["x86_64"], &[], &[]);
    let lib2b = entry("libgreet", "2.0.0+arm", &["aarch64"], &[], &[]);
    let hello = entry("hello", "1.0.0", &["x86_64"], &["libgreet@>=2.0.0"], &[]);
    let tool = entry("tool", "1.0.0", &["any"], &["greeting@1.0.0"], &[]);
    let provider = entry("greeter", "1.0.0", &["x86_64"], &[], &["greeting@1.0.0"]);
    let current = doc(vec![lib1.clone(), lib2.clone(), lib2b.clone(), hello.clone(), tool.clone(), provider.clone()], Vec::new());
    let one = publish::unpublished(&current, &ops(&["libgreet@1.0.0"]), "old", false);
    c.check(
        one.as_ref().is_ok_and(|(d, r)| r.len() == 1 && r[0].version == "1.0.0" && r[0].reason == "old" && d.packages.len() == 5 && d.removed == *r),
        "model: one version is removed and recorded; nothing depends on it (hello needs >=2.0.0)",
    );
    c.check(one.as_ref().is_ok_and(|(d, _)| d.header == current.header && d.document().is_ok()), "model: the header is left to the release and the document is valid");
    let twins = publish::unpublished(&current, &ops(&["libgreet@2.0.0+arm"]), "r", true);
    c.check(
        twins.as_ref().is_ok_and(|(_, r)| r.iter().map(|x| x.version.as_str()).collect::<Vec<_>>() == vec!["2.0.0", "2.0.0+arm"]),
        "model: NAME@VERSION removes every entry of equal precedence, on every architecture",
    );
    c.check(code(&publish::unpublished(&current, &ops(&["libgreet@2.0.0"]), "r", false)) == "dependency", "model: removing what another entry requires is refused");
    let refused = publish::unpublished(&current, &ops(&["libgreet@2.0.0"]), "r", false);
    c.check(matches!(&refused, Err(Error::Repo(_, m)) if m.contains("hello 1.0.0") && m.contains("--ignore-dependents")), "model: the refusal names the dependent entry and the option");
    c.check(code(&publish::unpublished(&current, &ops(&["libgreet@2.0.0"]), "r", true)) == "ok", "model: --ignore-dependents removes it anyway");
    c.check(code(&publish::unpublished(&current, &ops(&["greeter@1.0.0"]), "r", false)) == "dependency", "model: a capability another entry requires counts as a dependency");
    c.check(code(&publish::unpublished(&current, &ops(&["hello@1.0.0", "libgreet"]), "r", false)) == "ok", "model: removing a package together with its only dependent is allowed");
    // Review finding P3-4: a removed entry whose own relation lists do not parse
    // still counts by the capabilities it provides.
    let user = entry("user", "1.0.0", &["x86_64"], &["cap@1.0.0"], &[]);
    let odd = entry("odd", "1.0.0", &["x86_64"], &["bad requirement text!!"], &["cap@1.0.0"]);
    let current_odd = doc(vec![user.clone(), odd], Vec::new());
    c.check(code(&publish::unpublished(&current_odd, &ops(&["odd@1.0.0"]), "r", false)) == "dependency", "model: a provider with an unparsable runtime list still counts by what it provides");
    let worse = entry("worse", "1.0.0", &["x86_64"], &[], &["cap@not a version"]);
    let current_worse = doc(vec![user, worse], Vec::new());
    c.check(code(&publish::unpublished(&current_worse, &ops(&["worse@1.0.0"]), "r", false)) == "dependency", "model: a provider whose provides list does not parse counts by capability name");
    let all = publish::unpublished(&current, &ops(&["libgreet", "hello"]), "gone", false);
    c.check(all.as_ref().is_ok_and(|(d, r)| r.len() == 4 && !d.has("libgreet") && !d.has("hello")), "model: a bare NAME removes every version");
    c.check(code(&publish::unpublished(&current, &ops(&["nothing@1.0.0"]), "r", false)) == "not-found", "model: an operand that matches nothing is refused");
    c.check(code(&publish::unpublished(&current, &ops(&["libgreet@3.0.0"]), "r", false)) == "not-found", "model: a version that is not there is refused");
    c.check(code(&publish::unpublished(&current, &ops(&["libgreet", "libgreet@1.0.0"]), "r", true)) == "usage", "model: an operand covered by another one is refused");
    for reason in ["", "two\nlines"] {
        c.check(code(&publish::unpublished(&current, &ops(&["libgreet@1.0.0"]), reason, false)) == "usage", &format!("model: reason {:?} is refused", reason));
    }
    if let Ok((after, _)) = one {
        let again = publish::unpublished(&after, &ops(&["libgreet@1.0.0"]), "r", false);
        c.check(matches!(&again, Err(Error::Repo("not-found", m)) if m.contains("removed earlier") && m.contains("old")), "model: removing a removed version again says when it was removed and why");
        let kept = publish::unpublished(&after, &ops(&["tool@1.0.0", "greeter"]), "r", false);
        c.check(kept.as_ref().is_ok_and(|(d, r)| d.removed.len() == 3 && d.removed[0].version == "1.0.0" && r.len() == 2), "model: earlier records are kept first and new ones appended");
        let (n, dropped) = publish::split_kept(&current.packages, &after.packages);
        c.check(n == 5 && dropped.len() == 1 && dropped[0].version == "1.0.0", "model: split_kept finds the removed entry");
    }
    let two = [lib1.clone(), lib2.clone()];
    let (n, dropped) = publish::split_kept(&two, &[lib1, lib2, hello]);
    c.check(n == 2 && dropped.is_empty(), "model: split_kept of a publish keeps everything and adds after it");
}

fn parse(words: &str) -> Result<publish_cli::Options, String> {
    let mut args: Vec<&[u8]> = vec![b"spam"];
    args.extend(words.split(' ').filter(|w| !w.is_empty()).map(str::as_bytes));
    publish_cli::parse(&args)
}

fn lines(c: &mut Checks) {
    let d = "2030-01-01T00:00:00Z";
    let h = "ab".repeat(32);
    let base = format!("--root-sha256 {} --expires targets={} --signing-key g", h, d);
    for line in [
        format!("repo unpublish /srv/r hello@1.0.0 --reason old {}", base),
        format!("repo unpublish /srv/r hello@1.0.0 lib@2.0.0 --reason old {} --expires snapshot={} --expires timestamp={} --json", base, d, d),
        format!("repo unpublish /srv/r hello --all-versions --reason old {}", base),
        format!("repo unpublish /srv/r hello lib@1.0.0 --all-versions --ignore-dependents --reason old {}", base),
        format!("--json repo unpublish /srv/r hello@1.0.0 --reason old {}", base),
    ] {
        c.check(parse(&line).is_ok(), &format!("unpublish command line accepted: {}", line));
    }
    let o = parse(&format!("repo unpublish /srv/r hello --all-versions --ignore-dependents --reason why {}", base));
    c.check(o.as_ref().is_ok_and(|o| o.command == publish_cli::Command::Unpublish && o.all_versions && o.dependents && o.reason.as_deref() == Some("why")), "unpublish command line: the options are read");
    let bad = [
        (format!("repo unpublish /srv/r --reason old {}", base), "no package"),
        (format!("repo unpublish /srv/r hello@1.0.0 {}", base), "no --reason"),
        (format!("repo unpublish /srv/r hello --reason old {}", base), "a bare NAME without --all-versions"),
        (format!("repo unpublish /srv/r hello@1.0.0 --all-versions --reason old {}", base), "--all-versions with only NAME@VERSION"),
        (format!("repo unpublish /srv/r hello@1.0.0 hello@1.0.0 --reason old {}", base), "the same operand twice"),
        (format!("repo unpublish /srv/r hello@>=1 --reason old {}", base), "a version constraint"),
        (format!("repo unpublish /srv/r hello@1.0.0 --reason old --reason new {}", base), "two reasons"),
        (format!("repo unpublish /srv/r hello@1.0.0 --reason old --ignore-dependents --ignore-dependents {}", base), "a repeated flag"),
        (format!("repo unpublish /srv/r hello@1.0.0 --reason old --expires root={} {}", d, base), "a root expiry"),
        (format!("repo unpublish /srv/r hello@1.0.0 --reason old --root-sha256 {} --signing-key g", h), "no targets expiry"),
        (format!("repo unpublish /srv/r hello@1.0.0 --reason old --root-sha256 {} --expires targets={}", h, d), "no signing key"),
        (format!("repo unpublish /srv/r hello@1.0.0 --reason old --expires targets={} --signing-key g", d), "no fingerprint"),
        (format!("repo unpublish /srv/r hello@1.0.0 --reason old --publisher-key p {}", base), "--publisher-key"),
        (format!("repo unpublish /srv/r hello@1.0.0 --reason old --user {}", base), "--user"),
        (format!("repo unpublish relative hello@1.0.0 --reason old {}", base), "a relative directory"),
        (format!("repo publish /srv/r a.slpkg --publisher-key p --reason old {}", base), "--reason outside unpublish"),
        (format!("repo sign /srv/r --root-sha256 {} --all-versions", h), "--all-versions outside unpublish"),
        (format!("repo sign /srv/r --root-sha256 {} --ignore-dependents", h), "--ignore-dependents outside unpublish"),
        ("key generate k --reason x".to_string(), "--reason with key generate"),
    ];
    for (line, what) in &bad {
        c.check(parse(line).is_err(), &format!("unpublish command line refused: {}", what));
        let mut args: Vec<&[u8]> = vec![b"spam"];
        args.extend(line.split(' ').map(str::as_bytes));
        c.check(spam::cli::validate_arguments(&args).is_err(), &format!("validate_arguments refuses: {}", what));
    }
    // Review finding P3-5: the command line takes a reason of at most 4,095
    // bytes (its limit for any argument); the message names that bound.
    let long = "x".repeat(4095);
    c.check(parse(&format!("repo unpublish /srv/r hello@1.0.0 --reason {} {}", long, base)).is_ok_and(|o| o.reason.as_deref() == Some(long.as_str())), "unpublish command line: a 4,095-byte reason is accepted");
    let longer = "x".repeat(4096);
    c.check(parse(&format!("repo unpublish /srv/r hello@1.0.0 --reason {} {}", longer, base)).is_err_and(|m| m == "argument too long"), "unpublish command line refused: a 4,096-byte reason");
    let bell = parse(&format!("repo unpublish /srv/r hello@1.0.0 --reason bell{} {}", '\u{7}', base));
    c.check(matches!(&bell, Err(m) if m.contains("1 to 4,095 bytes")), "unpublish command line: the reason message names the command line's bound");
    let many: Vec<String> = (0..65).map(|i| format!("p{}@1.0.0", i)).collect();
    c.check(parse(&format!("repo unpublish /srv/r {} --reason old {}", many.join(" "), base)).is_err(), "unpublish command line refused: 65 packages");
    c.check(parse(&format!("repo unpublish /srv/r {} --reason old {}", many[..64].join(" "), base)).is_ok(), "unpublish command line: 64 packages");
    c.check(publish_cli::wants(&[b"spam", b"repo", b"unpublish"]), "unpublish is a publisher command");
    c.check(parse(&format!("repo clean /srv/r --root-sha256 {}", h)).is_ok_and(|o| o.command == publish_cli::Command::Clean), "clean command line accepted");
    c.check(publish_cli::wants(&[b"spam", b"repo", b"clean"]), "clean is a publisher command");
    for (line, what) in [
        ("repo clean /srv/r".to_string(), "clean without a fingerprint"),
        (format!("repo clean /srv/r extra --root-sha256 {}", h), "clean with an extra operand"),
        (format!("repo clean /srv/r --root-sha256 {} --signing-key g", h), "clean with a signing key"),
        (format!("repo clean /srv/r --root-sha256 {} --expires targets={}", h, d), "clean with an expiry"),
        (format!("repo clean /srv/r --root-sha256 {} --reason x", h), "clean with a reason"),
        (format!("repo clean /srv/r --root-sha256 {} --all-versions", h), "clean with --all-versions"),
        (format!("repo clean /srv/r --root-sha256 {} --dry-run", h), "clean with --dry-run"),
    ] {
        c.check(parse(&line).is_err(), &format!("clean command line refused: {}", what));
    }
}

fn names(list: &[(String, String)]) -> Vec<String> {
    list.iter().map(|(n, v)| format!("{} {}", n, v)).collect()
}

const ALL: [Role; 3] = [Role::Targets, Role::Snapshot, Role::Timestamp];

/// A repository with hello 1.0.0 (needs libgreet >= 1.0.0), libgreet 1.0.0 and
/// 2.0.0, and app 1.0.0 and 2.0.0; returns its fingerprint.
fn populated(dir: &str, keys: &Keys, seeds: &[usize], now: u64) -> Option<[u8; 32]> {
    let mut signers = vec![0, 3, 4];
    signers.extend(&keys.targets);
    let created = pf::create(dir, keys, &signers, now).ok()?;
    let anchor = created.root_sha256;
    let archives = [
        pf::archive("hello", "1.0.0", "'libgreet@>=1.0.0'"),
        pf::archive("libgreet", "1.0.0", ""),
        pf::archive("libgreet", "2.0.0", ""),
        pf::archive("app", "1.0.0", ""),
        pf::archive("app", "2.0.0", ""),
    ];
    pf::publish(dir, &anchor, &archives, &ALL, seeds, now).ok().filter(|r| r.committed)?;
    Some(anchor)
}

fn flows(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("unpublish-flows") else {
        c.check(false, "unpublish flows: scratch directory");
        return;
    };
    let dir = format!("{}/repo", path);
    let now = T + 60;
    let Some(anchor) = populated(&dir, &Keys::single(), &[5, 4, 3], now) else {
        c.check(false, "unpublish flows: populated repository");
        return;
    };
    let Ok((state, _)) = pf::client(&dir, &anchor, None, now) else {
        c.check(false, "unpublish flows: client");
        return;
    };
    let app1 = pf::archive("app", "1.0.0", "");
    let archive = format!("repo/{}", publish::archive_path(&package::sha256(&app1)));
    let removed = pf::unpublish(&dir, &anchor, &["app@1.0.0"], ("broken build", false), &ALL, &[5, 4, 3], now + 1);
    c.check(
        removed.as_ref().is_ok_and(|r| r.committed && r.unpublished.len() == 1 && r.unpublished[0].reason == "broken build" && r.added.is_empty()),
        "unpublish flows: one version is removed in one complete release",
    );
    let seen = pf::client(&dir, &anchor, Some(&state), now + 1);
    c.check(seen.as_ref().is_ok_and(|(_, n)| !names(n).contains(&"app 1.0.0".to_string()) && names(n).contains(&"app 2.0.0".to_string())), "unpublish flows: an existing client no longer sees the version, the other stays");
    let targets = pf::targets(&dir, &anchor, now + 1);
    c.check(targets.as_ref().is_some_and(|t| t.removal("app", "1.0.0").is_some_and(|r| r.reason == "broken build" && r.sha256 == package::sha256(&app1))), "unpublish flows: a fresh client reads the signed removal record");
    c.check(top.read(&archive, 1 << 20, false).ok() == Some(app1.clone()), "unpublish flows: the archive stays in packages/ (answer 153.c)");
    c.check(top.dir("repo/pending").is_err(), "unpublish flows: no pending release is left");
    // Answer 154.a: never published again, on any architecture, by any spelling.
    for (bytes, what) in [
        (app1.clone(), "the same archive"),
        (pf::archive("app", "1.0.0+rebuild", ""), "a build-metadata twin"),
        (pf::archive_for("app", "1.0.0", "", &["aarch64"]).unwrap_or_default(), "another architecture"),
    ] {
        let again = pf::publish(&dir, &anchor, &[bytes], &ALL, &[5, 4, 3], now + 2);
        c.check(matches!(&again, Err(Error::Repo("exists", m)) if m.contains("never published again") && m.contains("broken build")), &format!("unpublish flows: republishing the removed version is refused ({})", what));
    }
    c.check(top.dir("repo/pending").is_err(), "unpublish flows: the refused republish leaves nothing pending");
    c.check(pf::publish(&dir, &anchor, &[pf::archive("app", "1.0.1", "")], &ALL, &[5, 4, 3], now + 2).is_ok_and(|r| r.committed), "unpublish flows: another version of the name publishes");
    // Answer 156.a: hello needs libgreet >= 1.0.0.
    let refused = pf::unpublish(&dir, &anchor, &["libgreet"], ("old", false), &ALL, &[5, 4, 3], now + 3);
    c.check(matches!(&refused, Err(Error::Repo("dependency", m)) if m.contains("hello 1.0.0")), "unpublish flows: removing what hello depends on is refused");
    c.check(top.dir("repo/pending").is_err(), "unpublish flows: the refusal leaves nothing pending");
    c.check(pf::unpublish(&dir, &anchor, &["libgreet@1.0.0"], ("old", false), &ALL, &[5, 4, 3], now + 3).is_err_and(|e| matches!(e, Error::Repo("dependency", _))), "unpublish flows: even one version a requirement admits is refused");
    let forced = pf::unpublish(&dir, &anchor, &["libgreet"], ("superseded", true), &ALL, &[5, 4, 3], now + 4);
    c.check(forced.as_ref().is_ok_and(|r| r.committed && r.unpublished.len() == 2), "unpublish flows: --ignore-dependents removes every version");
    let seen = pf::client(&dir, &anchor, None, now + 4);
    c.check(seen.as_ref().is_ok_and(|(_, n)| names(n).iter().all(|x| !x.starts_with("libgreet "))), "unpublish flows: clients no longer see libgreet");
    c.check(pf::targets(&dir, &anchor, now + 4).is_some_and(|t| t.removed.len() == 3 && t.removed[0].name == "app"), "unpublish flows: records accumulate, oldest first");
    c.check(matches!(pf::unpublish(&dir, &anchor, &["libgreet"], ("again", true), &ALL, &[5, 4, 3], now + 5), Err(Error::Repo("not-found", m)) if m.contains("removed earlier")), "unpublish flows: removing it again is refused with the earlier reason");
    c.check(matches!(pf::unpublish(&dir, &anchor, &["nothing@1.0.0"], ("x", false), &ALL, &[5, 4, 3], now + 5), Err(Error::Repo("not-found", _))), "unpublish flows: an unknown package is refused");
    c.check(matches!(pf::unpublish(&dir, &[1; 32], &["app@2.0.0"], ("x", false), &ALL, &[5, 4, 3], now + 5), Err(Error::Repo("repository", m)) if m.contains("fingerprint")), "unpublish flows: a wrong fingerprint is refused");
    c.check(matches!(pf::unpublish(&dir, &anchor, &["app@2.0.0"], ("x", false), &ALL, &[3, 4, 6], now + 5), Err(Error::Repo("usage", _))), "unpublish flows: a key that is not a targets key cannot remove");
    // Several packages in one run (answer 160.a), committed together.
    let both = pf::unpublish(&dir, &anchor, &["app@2.0.0", "hello@1.0.0"], ("retired", false), &ALL, &[5, 4, 3], now + 6);
    c.check(both.as_ref().is_ok_and(|r| r.committed && r.unpublished.len() == 2), "unpublish flows: two packages in one run");
    c.check(pf::client(&dir, &anchor, None, now + 6).is_ok_and(|(_, n)| names(&n) == vec!["app 1.0.1"]), "unpublish flows: only the version published after the removal is left");
    c.check(pf::targets(&dir, &anchor, now + 6).is_some_and(|t| t.document().is_ok_and(|d| Targets::parse(&d).is_ok())), "unpublish flows: the result keeps the format's rules");
    pf::remove_tree(&top, "repo");

    // Answer 157.a: the waiting-for-signatures flow of publishing.
    let mut keys = Keys::single();
    keys.targets = vec![5, 6];
    keys.thresholds[3] = 2;
    let Some(anchor) = populated(&dir, &keys, &[5, 6, 4, 3], now) else {
        c.check(false, "unpublish flows: populated repository with two targets keys");
        return;
    };
    let half = pf::unpublish(&dir, &anchor, &["app@1.0.0"], ("half", false), &[Role::Targets], &[5], now + 1);
    c.check(half.as_ref().is_ok_and(|r| !r.committed), "unpublish flows: one of two targets signatures leaves the removal pending");
    c.check(pf::client(&dir, &anchor, None, now + 1).is_ok_and(|(_, n)| names(&n).contains(&"app 1.0.0".to_string())), "unpublish flows: clients still see the package meanwhile");
    c.check(matches!(pf::unpublish(&dir, &anchor, &["app@2.0.0"], ("x", false), &ALL, &[5, 6, 4, 3], now + 2), Err(Error::Repo("pending", _))), "unpublish flows: another unpublish refuses while a release is pending");
    let done = pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[6, 4, 3], now + 2);
    c.check(done.as_ref().is_ok_and(|r| r.committed), "unpublish flows: repo sign by the other holders commits the removal");
    c.check(pf::targets(&dir, &anchor, now + 2).is_some_and(|t| !t.packages.iter().any(|p| p.name == "app" && p.version == "1.0.0") && t.removal("app", "1.0.0").is_some_and(|r| r.reason == "half")), "unpublish flows: clients see the removal and its reason");
    pf::remove_tree(&top, "repo");
}

/// An unpublish stopped at each checkpoint: a client always reads the complete
/// old or the complete new release, and `repo sign` finishes it.
fn interrupted(c: &mut Checks) {
    let labels = ["pending-written", "targets-written", "snapshot-written", "timestamp-written", "pending-retired"];
    for label in labels {
        let Some((top, path)) = pf::scratch(&format!("unpublish-cut-{}", label)) else {
            c.check(false, "unpublish interrupted: scratch directory");
            return;
        };
        let dir = format!("{}/repo", path);
        let now = T + 60;
        let Some(anchor) = populated(&dir, &Keys::single(), &[5, 4, 3], now) else {
            c.check(false, "unpublish interrupted: populated repository");
            return;
        };
        let Ok((state, before)) = pf::client(&dir, &anchor, None, now) else {
            c.check(false, "unpublish interrupted: client");
            return;
        };
        pf::arm_at(label);
        let cut = pf::unpublish(&dir, &anchor, &["app@1.0.0"], ("cut", false), &ALL, &[5, 4, 3], now + 1);
        pf::arm(0);
        c.check(cut.is_err(), &format!("unpublish interrupted ({}): the injected failure stops the command", label));
        let seen = pf::client(&dir, &anchor, Some(&state), now + 1);
        let after: Vec<(String, String)> = before.iter().filter(|(n, v)| !(n == "app" && v == "1.0.0")).cloned().collect();
        c.check(
            seen.as_ref().is_ok_and(|(_, n)| *n == before || *n == after),
            &format!("unpublish interrupted ({}): a client reads the old or the new release", label),
        );
        if label == "pending-retired" {
            c.check(seen.as_ref().is_ok_and(|(_, n)| *n == after), "unpublish interrupted (pending-retired): the removal is in place");
            c.check(pf::unpublish(&dir, &anchor, &["app@2.0.0"], ("next", false), &ALL, &[5, 4, 3], now + 2).is_ok_and(|r| r.committed), "unpublish interrupted (pending-retired): the next command cleans up and works");
        } else {
            c.check(matches!(pf::unpublish(&dir, &anchor, &["app@2.0.0"], ("x", false), &ALL, &[5, 4, 3], now + 2), Err(Error::Repo("pending", _))), &format!("unpublish interrupted ({}): other commands refuse", label));
            let finished = pf::sign(&dir, &anchor, &[], &[], now + 2);
            c.check(finished.as_ref().is_ok_and(|r| r.committed), &format!("unpublish interrupted ({}): repo sign finishes the removal", label));
            let t = pf::targets(&dir, &anchor, now + 2);
            c.check(t.is_some_and(|t| t.removal("app", "1.0.0").is_some_and(|r| r.reason == "cut") && !t.packages.iter().any(|p| p.name == "app" && p.version == "1.0.0")), &format!("unpublish interrupted ({}): the finished removal has its record", label));
            c.check(pf::client(&dir, &anchor, Some(&state), now + 2).is_ok(), &format!("unpublish interrupted ({}): the existing client updates", label));
        }
        pf::remove_tree(&top, "repo");
    }
}

/// A pending removal changed by someone without the keys between runs: `repo
/// sign` refuses it unless it is exactly what a publisher command makes.
fn pending_checks(c: &mut Checks) {
    let mut keys = Keys::single();
    keys.targets = vec![5, 6];
    keys.thresholds[3] = 2;
    let now = T + 60;
    type Edit = fn(&mut Targets);
    let cases: [(&str, Edit, &str); 7] = [
        ("an entry dropped without a record", |t| {
            t.removed.pop();
            t.packages.retain(|p| p.name != "hello");
        }, "repository"),
        ("a record for an entry that was never there", |t| {
            if let Some(mut ghost) = t.removed.last().cloned() {
                ghost.name = "ghost".to_string();
                t.removed.push(ghost);
            }
        }, "repository"),
        ("a record that does not match the dropped entry", |t| {
            if let Some(r) = t.removed.last_mut() {
                r.sha256 = [7; 32];
            }
        }, "repository"),
        // Review finding P3-1: only the architecture list differs.
        ("a record whose architecture differs from the dropped entry", |t| {
            if let Some(r) = t.removed.last_mut() {
                r.architecture = vec!["aarch64".to_string()];
            }
        }, "repository"),
        ("a removal and an addition in one release", |t| {
            let mut extra = t.packages[0].clone();
            extra.name = "smuggled".to_string();
            t.packages.push(extra);
        }, "repository"),
        ("an earlier record dropped", |t| {
            t.removed.remove(0);
        }, "repository"),
        // Only the rule that earlier records stay unchanged catches this one.
        ("an earlier record's reason changed", |t| {
            if let Some(r) = t.removed.first_mut() {
                r.reason = "rewritten".to_string();
            }
        }, "repository"),
    ];
    for (i, (what, edit, code)) in cases.into_iter().enumerate() {
        let Some((top, path)) = pf::scratch(&format!("unpublish-pending-{}", i)) else {
            c.check(false, "pending checks: scratch directory");
            return;
        };
        let dir = format!("{}/repo", path);
        let Some(anchor) = populated(&dir, &keys, &[5, 6, 4, 3], now) else {
            c.check(false, "pending checks: populated repository");
            return;
        };
        // One complete removal first, so the base has a record.
        if !pf::unpublish(&dir, &anchor, &["app@2.0.0"], ("first", false), &ALL, &[5, 6, 4, 3], now + 1).is_ok_and(|r| r.committed) {
            c.check(false, "pending checks: first removal");
            return;
        }
        let half = pf::unpublish(&dir, &anchor, &["app@1.0.0"], ("second", false), &[Role::Targets], &[5], now + 2);
        c.check(half.is_ok_and(|r| !r.committed), &format!("pending checks ({}): the removal waits for the second targets key", what));
        let pending = top.dir("repo/pending").unwrap();
        let bytes = pending.read("targets.json", 1 << 23, false).unwrap_or_default();
        let Some(mut doc) = spam::repo_sign::Envelope::parse(&bytes, Role::Targets).ok().and_then(|e| Targets::parse(&e.document).ok()) else {
            c.check(false, "pending checks: pending targets");
            return;
        };
        edit(&mut doc);
        // Signed by a real targets key, as someone holding one key could.
        let forged = super::repo_fixture::sign(&doc, &[5]);
        pending.unlink("targets.json").unwrap();
        pending.write_new_mode("targets.json", &forged, 0o644).unwrap();
        let signed = pf::sign(&dir, &anchor, &[], &[6], now + 3);
        c.check(matches!(&signed, Err(Error::Repo(x, _)) if *x == code), &format!("pending checks ({}): repo sign refuses the changed removal", what));
        c.check(pf::client(&dir, &anchor, None, now + 3).is_ok_and(|(_, n)| names(&n).contains(&"app 1.0.0".to_string())), &format!("pending checks ({}): clients still see the previous release", what));
        pf::remove_tree(&top, "repo");
    }
    // A publish completed while records exist keeps them.
    let Some((top, path)) = pf::scratch("unpublish-pending-keep") else { return };
    let dir = format!("{}/repo", path);
    let Some(anchor) = populated(&dir, &Keys::single(), &[5, 4, 3], now) else {
        c.check(false, "pending checks: populated repository");
        return;
    };
    let _ = pf::unpublish(&dir, &anchor, &["app@2.0.0"], ("first", false), &ALL, &[5, 4, 3], now + 1);
    let next = pf::publish(&dir, &anchor, &[pf::archive("new", "1.0.0", "")], &ALL, &[5, 4, 3], now + 2);
    c.check(next.is_ok_and(|r| r.committed), "pending checks: a later publish commits");
    c.check(pf::targets(&dir, &anchor, now + 2).is_some_and(|t| t.removal("app", "2.0.0").is_some() && t.has("new")), "pending checks: a later publish keeps the removal records");
    // A renewal of targets alone keeps them too.
    c.check(pf::sign(&dir, &anchor, &ALL, &[5, 4, 3], now + 3).is_ok_and(|r| r.committed), "pending checks: a targets renewal commits");
    c.check(pf::targets(&dir, &anchor, now + 3).is_some_and(|t| t.removal("app", "2.0.0").is_some()), "pending checks: a targets renewal keeps the removal records");
    pf::remove_tree(&top, "repo");
}

/// `repo clean` (answer 153.c): only archives of removed entries are deleted.
fn clean(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("unpublish-clean") else {
        c.check(false, "clean: scratch directory");
        return;
    };
    let dir = format!("{}/repo", path);
    let now = T + 60;
    let Some(anchor) = populated(&dir, &Keys::single(), &[5, 4, 3], now) else {
        c.check(false, "clean: populated repository");
        return;
    };
    let file = |name: &str, version: &str| format!("packages/{}.slpkg", spam::repo_metadata::hex(&package::sha256(&pf::archive(name, version, ""))));
    let nothing = pf::clean(&dir, &anchor, now);
    c.check(nothing.as_ref().is_ok_and(|r| r.deleted.is_empty() && r.repository == NAME), "clean: nothing removed, nothing deleted");
    let packages_before = top.dir("repo/packages").and_then(|d| d.children(".")).map(|c| c.len()).unwrap_or(0);
    let _ = pf::unpublish(&dir, &anchor, &["app@1.0.0", "app@2.0.0"], ("gone", false), &ALL, &[5, 4, 3], now + 1);
    let Ok((state, _)) = pf::client(&dir, &anchor, None, now + 1) else {
        c.check(false, "clean: client");
        return;
    };
    // A directory in place of one removed archive is left alone.
    let app2 = file("app", "2.0.0");
    if let Ok(d) = top.dir("repo/packages") {
        let leaf = app2.trim_start_matches("packages/");
        let _ = d.unlink(leaf);
        let _ = d.mkdir_mode(leaf, 0o755);
    }
    let done = pf::clean(&dir, &anchor, now + 2);
    c.check(done.as_ref().is_ok_and(|r| r.deleted == vec![file("app", "1.0.0")] && r.left == vec![app2.clone()]), "clean: the removed archive is deleted, a directory in place of another is left alone");
    let after = top.dir("repo/packages").and_then(|d| d.children(".")).map(|c| c.len()).unwrap_or(0);
    c.check(after + 1 == packages_before, "clean: every other archive stays");
    let hello = publish::archive_path(&package::sha256(&pf::archive("hello", "1.0.0", "'libgreet@>=1.0.0'")));
    c.check(top.read(&format!("repo/{}", hello), 1 << 20, false).is_ok(), "clean: archives of current entries stay");
    c.check(pf::client(&dir, &anchor, Some(&state), now + 2).is_ok() && pf::client(&dir, &anchor, None, now + 2).is_ok(), "clean: clients still accept the repository");
    c.check(pf::clean(&dir, &anchor, now + 3).is_ok_and(|r| r.deleted.is_empty()), "clean: a second run has nothing to delete");
    c.check(matches!(pf::clean(&dir, &[1; 32], now + 3), Err(Error::Repo("repository", _))), "clean: a wrong fingerprint is refused");
    // Snapshot and timestamp not given: the removal waits in pending/.
    let half = pf::unpublish(&dir, &anchor, &["hello@1.0.0"], ("later", false), &[Role::Targets], &[5], now + 4);
    c.check(half.as_ref().is_ok_and(|r| !r.committed), "clean: a release left pending");
    c.check(matches!(pf::clean(&dir, &anchor, now + 6), Err(Error::Repo("pending", _))), "clean: refused while a release is pending");
    pf::remove_tree(&top, "repo");
}

/// Replaces the pending targets file with `edit` applied, signed by seed 5 (a
/// real targets key: what one holder of a threshold-2 role can do).
fn forge_pending(top: &spam::fs::Fd, edit: impl FnOnce(&mut Targets)) -> bool {
    let Ok(pending) = top.dir("repo/pending") else { return false };
    let bytes = pending.read("targets.json", 1 << 23, false).unwrap_or_default();
    let Some(mut doc) = spam::repo_sign::Envelope::parse(&bytes, Role::Targets).ok().and_then(|e| Targets::parse(&e.document).ok()) else {
        return false;
    };
    edit(&mut doc);
    let forged = super::repo_fixture::sign(&doc, &[5]);
    pending.unlink("targets.json").is_ok() && pending.write_new_mode("targets.json", &forged, 0o644).is_ok()
}

/// #432: one targets key must not silently change existing recipe references.
fn pending_recipes(c: &mut Checks) {
    use super::repo_fixture::{seed, PUBLISHER};
    use spam::repo_metadata::RecipeTarget;

    let mut keys = Keys::single();
    keys.targets = vec![5, 6];
    keys.thresholds[3] = 2;
    let now = T + 60;
    let (top, path) = pf::scratch("pending-recipes").unwrap();
    let dir = format!("{}/repo", path);
    let anchor = populated(&dir, &keys, &[5, 6, 4, 3], now).unwrap();
    let archives = top.dir("repo").unwrap().mkdir_mode("recipes", 0o755).unwrap();
    let store = |name: &str, version: &str| {
        let bytes = super::recipe_cases::signed_recipe(name, version, &seed(PUBLISHER));
        let target = RecipeTarget {
            name: name.to_string(), version: version.to_string(), architecture: "x86_64".to_string(),
            length: bytes.len() as u64, sha256: package::sha256(&bytes), keys: vec![pf::key(PUBLISHER)],
        };
        archives.write_new_mode(target.path().trim_start_matches("recipes/"), &bytes, 0o644).unwrap();
        target
    };
    let paired = vec![store("app", "1.0.0"), store("app", "2.0.0")];
    let extra = store("libgreet", "1.0.0");
    let finish = || pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[6, 4, 3], now);
    // A targets-only plan permits verified additions. Commit both before testing edits.
    let start = || pf::sign(&dir, &anchor, &[Role::Targets], &[5], now);
    let seeded = start().is_ok_and(|r| !r.committed)
        && forge_pending(&top, |t| t.recipes = paired.clone())
        && finish().is_ok_and(|r| r.committed)
        && pf::targets(&dir, &anchor, now).is_some_and(|t| t.recipes == paired);
    c.check(seeded, "pending recipes: two paired recipes committed with both targets keys");
    if !seeded {
        return;
    }

    let refuse = |c: &mut Checks, recipes: Vec<RecipeTarget>, reason: &str, what: &str| {
        let replaced = forge_pending(&top, |t| t.recipes = recipes);
        c.check(replaced && matches!(finish(), Err(Error::Repo("repository", m)) if m.contains(reason)), what);
    };
    c.check(start().is_ok_and(|r| !r.committed), "pending recipes: targets renewal awaits cosigning");
    let mut altered = paired.clone();
    altered[0].length += 1;
    refuse(c, altered, "changes existing recipe entries", "pending recipes: refuse altered length on renewal");
    refuse(c, paired[..1].to_vec(), "changes existing recipe entries", "pending recipes: refuse dropped recipe on renewal");
    c.check(forge_pending(&top, |t| t.recipes = paired.clone()) && finish().is_ok_and(|r| r.committed),
        "pending recipes: unchanged renewal commits");

    let pending = pf::sign(&dir, &anchor, &[Role::Root, Role::Targets], &[0, 5], now);
    c.check(pending.is_ok_and(|r| !r.committed), "pending recipes: root renewal awaits cosigning");
    let mut added = paired.clone();
    added.push(extra);
    refuse(c, added, "plan lists root", "pending recipes: refuse paired addition on root renewal");
    refuse(c, paired[..1].to_vec(), "plan lists root", "pending recipes: refuse dropped recipe on root renewal");
    c.check(forge_pending(&top, |t| t.recipes = paired.clone()) && finish().is_ok_and(|r| r.committed),
        "pending recipes: unchanged root renewal commits");

    let pending = pf::unpublish(&dir, &anchor, &["app@1.0.0"], ("old", false), &[Role::Targets], &[5], now);
    c.check(pending.is_ok_and(|r| !r.committed), "pending recipes: unpublish awaits cosigning");
    refuse(c, paired.clone(), "recipe removals do not match", "pending recipes: refuse retaining withdrawn recipe");
    refuse(c, Vec::new(), "recipe removals do not match", "pending recipes: refuse dropping unrelated version");
    c.check(forge_pending(&top, |t| t.recipes = paired[1..].to_vec()) && finish().is_ok_and(|r| r.committed),
        "pending recipes: removing only the withdrawn recipe commits");
    pf::remove_tree(&top, "repo");
}

/// Review finding P2-1 (a): a holder who completes or co-signs a pending
/// release is shown every entry it adds or removes, whichever command made it.
fn cosigning(c: &mut Checks) {
    let mut keys = Keys::single();
    keys.targets = vec![5, 6];
    keys.thresholds[3] = 2;
    let now = T + 60;
    let setup = |name: &str| -> Option<(spam::fs::Fd, String, [u8; 32])> {
        let (top, path) = pf::scratch(name)?;
        let dir = format!("{}/repo", path);
        let anchor = populated(&dir, &keys, &[5, 6, 4, 3], now)?;
        Some((top, dir, anchor))
    };
    let shows = |r: &spam::publish_repo::Report, reason: &str| {
        r.unpublished.len() == 1 && r.unpublished[0].name == "app" && r.unpublished[0].version == "1.0.0" && r.unpublished[0].reason == reason
    };
    // An honest removal by holder A, completed by holder B.
    let Some((top, dir, anchor)) = setup("unpublish-cosign-honest") else {
        c.check(false, "cosigning: populated repository");
        return;
    };
    let first = pf::unpublish(&dir, &anchor, &["app@1.0.0"], ("from A", false), &[Role::Targets], &[5], now + 1);
    c.check(first.as_ref().is_ok_and(|r| !r.committed && shows(r, "from A")), "cosigning: holder A's pending removal reports what it removes");
    let look = pf::sign(&dir, &anchor, &[], &[], now + 2);
    c.check(look.as_ref().is_ok_and(|r| !r.committed && shows(r, "from A") && r.added.is_empty()), "cosigning: repo sign without keys shows what the pending release removes");
    let done = pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[6, 4, 3], now + 2);
    c.check(done.as_ref().is_ok_and(|r| r.committed && shows(r, "from A") && r.added.is_empty()), "cosigning: holder B's completing repo sign reports the removal and its reason");
    pf::remove_tree(&top, "repo");
    // The reviewer's swapped file: A starts a targets renewal, then replaces its
    // pending targets file with one that removes app 1.0.0 (the plans of a
    // renewal and of a removal are the same).
    let Some((top, dir, anchor)) = setup("unpublish-cosign-swapped") else {
        c.check(false, "cosigning: populated repository");
        return;
    };
    let renewal = pf::sign(&dir, &anchor, &[Role::Targets], &[5], now + 1);
    c.check(renewal.as_ref().is_ok_and(|r| !r.committed && r.unpublished.is_empty() && r.added.is_empty()), "cosigning: a pending targets renewal changes no entry");
    let forged = forge_pending(&top, |t| {
        if let Some(at) = t.packages.iter().position(|p| p.name == "app" && p.version == "1.0.0") {
            let gone = t.packages.remove(at);
            t.removed.push(Removed::of(&gone, "planted by holder A"));
        }
    });
    c.check(forged, "cosigning: the renewal's targets file replaced");
    let done = pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[6, 4, 3], now + 2);
    c.check(done.as_ref().is_ok_and(|r| shows(r, "planted by holder A")), "cosigning: holder B's repo sign names the removal planted in a renewal, with its reason");
    pf::remove_tree(&top, "repo");
    // The same before D-130 for additions: an entry added to a pending renewal.
    let Some((top, dir, anchor)) = setup("unpublish-cosign-added") else {
        c.check(false, "cosigning: populated repository");
        return;
    };
    let _ = pf::sign(&dir, &anchor, &[Role::Targets], &[5], now + 1);
    let extra = pf::archive("smuggled", "1.0.0", "");
    let entry = spam::publish_repo::entry_for(&extra, &[pf::key(super::repo_fixture::PUBLISHER)]).ok();
    let placed = entry.as_ref().is_some_and(|e| {
        top.dir("repo/packages").is_ok_and(|d| d.write_new_mode(e.url.trim_start_matches("packages/"), &extra, 0o644).is_ok())
    });
    let forged = placed && forge_pending(&top, |t| t.packages.extend(entry.clone()));
    c.check(forged, "cosigning: an entry added to the renewal's targets file");
    let done = pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[6, 4, 3], now + 2);
    c.check(done.as_ref().is_ok_and(|r| r.added.len() == 1 && r.added[0].name == "smuggled" && r.unpublished.is_empty()), "cosigning: holder B's repo sign names an entry added to a renewal");
    pf::remove_tree(&top, "repo");
    // A valid first signature cannot turn a renewal into a recipe-only release.
    let Some((top, dir, anchor)) = setup("cosign-unpaired-recipe") else {
        c.check(false, "cosigning: populated repository");
        return;
    };
    let _ = pf::sign(&dir, &anchor, &[Role::Targets], &[5], now + 1);
    let forged = forge_pending(&top, |t| {
        t.recipes.push(spam::repo_metadata::RecipeTarget {
            name: "unpaired".to_string(),
            version: "1.0.0".to_string(),
            architecture: "x86_64".to_string(),
            length: 123,
            sha256: [7; 32],
            keys: vec![pf::key(5)],
        });
    });
    let done = pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[6, 4, 3], now + 2);
    c.check(forged && matches!(done, Err(Error::Repo("repository", ref msg)) if msg.contains("matching binary")),
        "cosigning: reject unpaired recipe in pending targets before fetching it");
    pf::remove_tree(&top, "repo");
}

/// Review finding P2-1 (b): a pending release whose plan lists root is a key
/// rotation or a renewal that includes root (publish and unpublish never plan
/// root), and those keep the targets content; one holder cannot turn it into
/// a removal or an addition. A targets-only plan is the same for a publish, a
/// removal and a targets renewal, so only the report (`cosigning`) covers it.
fn root_plans(c: &mut Checks) {
    let mut keys = Keys::single();
    keys.targets = vec![5, 6];
    keys.thresholds[3] = 2;
    let now = T + 60;
    let full = [Role::Root, Role::Targets, Role::Snapshot, Role::Timestamp];
    // The first run creates root and targets; snapshot follows a complete targets.
    let first = [Role::Root, Role::Targets];
    for (kind, rotation) in [("a renewal with root", false), ("a targets key rotation", true)] {
        for change in ["a removal", "an addition"] {
            let what = format!("{} turned into {}", kind, change);
            let Some((top, path)) = pf::scratch(&format!("unpublish-root-plan-{}-{}", rotation, change.len())) else {
                c.check(false, "root plans: scratch directory");
                return;
            };
            let dir = format!("{}/repo", path);
            let Some(anchor) = populated(&dir, &keys, &[5, 6, 4, 3], now) else {
                c.check(false, "root plans: populated repository");
                return;
            };
            let started = if rotation {
                pf::rotate(&dir, &anchor, pf::Change { role: Role::Targets, old: 5, new: 8 }, &first, &[0, 8], now + 1)
            } else {
                pf::sign(&dir, &anchor, &first, &[0, 5], now + 1)
            };
            c.check(started.as_ref().is_ok_and(|r| !r.committed), &format!("root plans ({}): the release waits for the second targets key", what));
            let forged = if change == "a removal" {
                forge_pending(&top, |t| {
                    if let Some(at) = t.packages.iter().position(|p| p.name == "app" && p.version == "1.0.0") {
                        let gone = t.packages.remove(at);
                        t.removed.push(Removed::of(&gone, "planted"));
                    }
                })
            } else {
                let extra = pf::archive("smuggled", "1.0.0", "");
                let entry = spam::publish_repo::entry_for(&extra, &[pf::key(super::repo_fixture::PUBLISHER)]).ok();
                let placed = entry.as_ref().is_some_and(|e| {
                    top.dir("repo/packages").is_ok_and(|d| d.write_new_mode(e.url.trim_start_matches("packages/"), &extra, 0o644).is_ok())
                });
                placed && forge_pending(&top, |t| t.packages.extend(entry.clone()))
            };
            c.check(forged, &format!("root plans ({}): the pending targets file replaced", what));
            let signed = pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[6, 4, 3], now + 2);
            c.check(matches!(&signed, Err(Error::Repo("repository", _))), &format!("root plans ({}): repo sign refuses it", what));
            c.check(
                pf::client(&dir, &anchor, None, now + 2).is_ok_and(|(_, n)| names(&n).contains(&"app 1.0.0".to_string()) && !names(&n).contains(&"smuggled 1.0.0".to_string())),
                &format!("root plans ({}): clients still see the previous release", what),
            );
            pf::remove_tree(&top, "repo");
        }
    }
    // The honest forms still commit: a renewal with root and a rotation.
    let Some((top, path)) = pf::scratch("unpublish-root-plan-honest") else { return };
    let dir = format!("{}/repo", path);
    let Some(anchor) = populated(&dir, &keys, &[5, 6, 4, 3], now) else {
        c.check(false, "root plans: populated repository");
        return;
    };
    c.check(pf::sign(&dir, &anchor, &full, &[0, 5, 6, 4, 3], now + 1).is_ok_and(|r| r.committed), "root plans: an honest renewal with root commits");
    let rotated = pf::rotate(&dir, &anchor, pf::Change { role: Role::Targets, old: 5, new: 8 }, &full, &[0, 5, 8, 6, 4, 3], now + 2);
    c.check(rotated.is_ok_and(|r| r.committed), "root plans: an honest targets key rotation commits");
    pf::remove_tree(&top, "repo");
}

/// Review finding P2-2 (D-130 open question 1, the agent's choice built): a
/// repository whose signed removal records name a package still has the name
/// for selection (D-091 decision 7), so a later repository's package of that
/// name is never chosen.
fn selection(c: &mut Checks) {
    use spam::repository::{select, Selection, Source};
    let foo1 = entry("foo", "1.0.0", &["x86_64"], &[], &[]);
    let foo9 = entry("foo", "9.9.9", &["x86_64"], &[], &[]);
    let beta = doc(vec![foo9], Vec::new());
    let removed_all = doc(Vec::new(), vec![Removed::of(&foo1, "malware found")]);
    let picked = select(&[Source::Verified(&removed_all), Source::Verified(&beta)], "foo", "x86_64");
    c.check(!matches!(picked, Selection::Found(1, _) | Selection::Absent), "selection: a name the first repository removed entirely is not taken from a later one");
    c.check(matches!(&picked, Selection::Removed(0, r) if r.len() == 1 && r[0].reason == "malware found"), "selection: the first repository's removal records are the answer");
    let arm = entry("foo", "1.0.0", &["aarch64"], &[], &[]);
    let removed_arm = doc(Vec::new(), vec![Removed::of(&arm, "arm build broken")]);
    let picked = select(&[Source::Verified(&removed_arm), Source::Verified(&beta)], "foo", "x86_64");
    c.check(!matches!(picked, Selection::Found(1, _) | Selection::Absent), "selection: a removal record on another architecture also keeps the name");
    let foo2 = entry("foo", "2.0.0", &["x86_64"], &[], &[]);
    let partly = doc(vec![foo2], vec![Removed::of(&foo1, "old")]);
    let picked = select(&[Source::Verified(&partly), Source::Verified(&beta)], "foo", "x86_64");
    c.check(matches!(&picked, Selection::Found(0, v) if v.len() == 1 && v[0].version == "2.0.0"), "selection: remaining versions of the first repository are chosen as before");
    let picked = select(&[Source::Verified(&removed_all), Source::Verified(&beta)], "other", "x86_64");
    c.check(matches!(picked, Selection::Absent), "selection: a record of another name changes nothing");
    // Open question 3 (unchanged): an unavailable repository blocks only the
    // names its last targets listed as packages or skipped entries, so a name it
    // had only removed falls through to a later repository.
    let picked = select(
        &[Source::Unavailable { reason: spam::repo_metadata::Error::NoMetadata, last: Some(&removed_all) }, Source::Verified(&beta)],
        "foo",
        "x86_64",
    );
    c.check(matches!(picked, Selection::Found(1, _)), "selection: an unavailable repository does not block a name it only removed (open question 3)");
}

/// Review finding P3-2: `repo clean` keeps an archive a skipped entry (a kind
/// this version does not read) mentions, and one a current package entry has,
/// even when a removal record names its digest.
fn clean_choice(c: &mut Checks) {
    let mentioned = entry("foo", "1.0.0", &["x86_64"], &[], &[]);
    let unused = entry("bar", "1.0.0", &["x86_64"], &[], &[]);
    let shared = entry("baz", "1.0.0", &["x86_64"], &[], &[]);
    let mut twin = entry("twin", "1.0.0", &["x86_64"], &[], &[]);
    twin.sha256 = shared.sha256;
    let records = vec![Removed::of(&mentioned, "a"), Removed::of(&unused, "b"), Removed::of(&shared, "c")];
    let plain = doc(vec![twin.clone()], records.clone());
    c.check(spam::publish_repo::deletable(&plain) == vec![mentioned.sha256, unused.sha256], "clean choice: removed digests are deleted unless a current package entry has the digest");
    let mut value = plain.to_json();
    if let spam::json::Json::Object(m) = &mut value {
        if let Some(spam::json::Json::Array(items)) = m.get_mut("packages") {
            let recipe = format!(
                "{{\"kind\":\"recipe\",\"name\":\"foo\",\"version\":\"1.0.0\",\"architecture\":[\"x86_64\"],\"source\":\"{}\"}}",
                publish::archive_path(&mentioned.sha256)
            );
            items.push(spam::json::parse(recipe.as_bytes()).unwrap());
        }
    }
    let with_unread = Targets::parse(&spam::json::to_string(&value));
    c.check(with_unread.as_ref().is_ok_and(|t| t.unread.len() == 1), "clean choice: a document with a skipped entry");
    c.check(
        with_unread.is_ok_and(|t| spam::publish_repo::deletable(&t) == vec![unused.sha256]),
        "clean choice: an archive a skipped entry mentions is kept",
    );
}
