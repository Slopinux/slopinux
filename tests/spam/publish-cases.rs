//! Stage 8 #9 part 3 (D-116): the date format, key files, the pending plan, the
//! publisher command lines, the release model (thresholds, key changes, pending
//! checks) and the publisher functions on a scratch repository checked by the
//! real client workflow.
use super::publish_fixture::{self as pf, Keys, FAR, NAME, T};
use super::Checks;
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    date,
    fs::{self, Error},
    keyfile,
    package,
    publish::{self, Plan, Release, ORDER},
    publish_cli,
    repo_metadata::{Document, Error as MetaError, Role},
    repo_trust::{self, TrustedState},
    repository,
    store,
};

pub(super) fn run(c: &mut Checks) {
    dates(c);
    keys(c);
    plans(c);
    lines(c);
    model(c);
    key_files(c);
    flows(c);
    thresholds(c);
    hostile(c);
    tampered_plans(c);
    pending_changes(c);
    lost_keys(c);
    lost_key_references(c);
    expired_after_publication(c);
    expired_base_renewal(c);
    answered(c);
    // Last: before the fix of review round 4's P3 an exhausted version aborted the process.
    exhausted_versions(c);
}

fn dates(c: &mut Checks) {
    for (text, value) in [
        ("1970-01-01T00:00:00Z", 0u64),
        ("1970-01-01T00:00:01Z", 1),
        ("2000-02-29T12:34:56Z", 951_827_696),
        ("2024-12-31T23:59:59Z", 1_735_689_599),
        ("2026-12-07T00:00:00Z", 1_796_601_600),
        ("2100-03-01T00:00:00Z", 4_107_542_400),
        ("9999-12-31T23:59:59Z", 253_402_300_799),
    ] {
        c.check(date::parse(text) == Some(value), &format!("date: {} parses to {}", text, value));
        c.check(date::format(value) == text, &format!("date: {} formats as {}", value, text));
    }
    for text in [
        "", "2026-12-07", "2026-12-07T00:00:00", "2026-12-07t00:00:00Z", "2026-12-07T00:00:00z", "2026-12-07 00:00:00Z",
        "2026-12-07T00:00:00+00:00", "2026-12-07T00:00:00.5Z", "2023-02-29T00:00:00Z", "2100-02-29T00:00:00Z", "2026-13-01T00:00:00Z",
        "2026-00-01T00:00:00Z", "2026-04-31T00:00:00Z", "2026-12-00T00:00:00Z", "2026-12-07T24:00:00Z", "2026-12-07T23:60:00Z",
        "2026-12-07T23:59:60Z", "1969-12-31T23:59:59Z", "10000-01-01T00:00:00Z", "+026-12-07T00:00:00Z", "2026-1-07T00:00:00Z",
        "2026-12-07T00:00:00Z ", "２026-12-07T00:00:00Z",
    ] {
        c.check(date::parse(text).is_none(), &format!("date: {:?} is refused", text));
    }
    c.check(date::parse("2000-02-29T00:00:00Z").is_some(), "date: 29 February of a year divisible by 400");
    c.check(date::format(253_402_300_800) == "253402300800s", "date: a time after year 9999 is printed in seconds");
}

fn keys(c: &mut Checks) {
    let seed = pf::seed(1);
    let mut bytes = [0u8; keyfile::PRIVATE_LENGTH];
    keyfile::format_private(&seed, &mut bytes);
    c.check(bytes.starts_with(b"slopinux-ed25519-private-key-v1\n") && bytes.len() == 97, "key file: the private format's header and length");
    c.check(keyfile::parse_private(&bytes).map(|s| s.public()) == Some(seed.public()), "key file: a private key reads back");
    let mut upper = bytes;
    upper[40] = upper[40].to_ascii_uppercase();
    if upper[40] == bytes[40] {
        upper[40] = b'G';
    }
    let mut no_lf = bytes.to_vec();
    no_lf.pop();
    let mut header = bytes;
    header[0] = b'S';
    let mut long = bytes.to_vec();
    long.push(b'\n');
    for (input, what) in [
        (&upper[..], "an uppercase or non-hex digit"),
        (&no_lf[..], "a missing final LF"),
        (&header[..], "another header"),
        (&long[..], "an extra byte"),
        (&bytes[32..], "no header"),
        (&[][..], "an empty file"),
        (&seed.bytes()[..], "a raw 32-byte secret"),
    ] {
        c.check(keyfile::parse_private(input).is_none(), &format!("key file: a private key with {} is refused", what));
    }
    let public = keyfile::format_public(&seed.public());
    c.check(public.len() == 65 && public.ends_with('\n'), "key file: the public format is 64 hex digits and LF");
    c.check(keyfile::parse_public(public.as_bytes()) == Some(seed.public()), "key file: a public key reads back");
    c.check(keyfile::parse_public(public.trim_end().as_bytes()) == Some(seed.public()), "key file: a public key without LF");
    for (input, what) in [
        (public.to_uppercase(), "uppercase hex"),
        (public[1..].to_string(), "63 digits"),
        (format!("{}\n", public), "two LFs"),
        (format!(" {}", public), "a leading space"),
    ] {
        c.check(keyfile::parse_public(input.as_bytes()).is_none(), &format!("key file: a public key with {} is refused", what));
    }
    c.check(keyfile::parse_public(&seed.public()).is_none(), "key file: raw 32 bytes are not a public key file");
    c.check(keyfile::parse_public(&bytes).is_none(), "key file: a private key file is not a public key file");
    let mut wiped = [7u8; 16];
    keyfile::wipe(&mut wiped);
    c.check(wiped == [0; 16], "key file: wipe zeroes the buffer");
    c.check(keyfile::split("a/./b/key").map(|(p, l)| (p.last().cloned(), l)).ok() == Some((Some("b".to_string()), "key".to_string())), "key file: relative paths are joined and . dropped");
    c.check(matches!(keyfile::split("/a/../key"), Err(Error::Invalid(_))), "key file: .. components are refused");
    c.check(matches!(keyfile::split("/a/"), Err(Error::Invalid(_))) && keyfile::split("").is_err(), "key file: a directory path is refused");
}

fn plans(c: &mut Checks) {
    let plan = Plan { repository: NAME.to_string(), base: Some([9; 32]), root: 3, roles: vec![Role::Targets, Role::Snapshot, Role::Timestamp] };
    c.check(Plan::parse(&plan.to_bytes()) == Some(plan.clone()), "plan: reads back");
    let create = Plan { repository: NAME.to_string(), base: None, root: 0, roles: ORDER.to_vec() };
    c.check(Plan::parse(&create.to_bytes()) == Some(create), "plan: a create plan reads back");
    let hex9 = "09".repeat(32);
    for (text, what) in [
        (format!("{{\"format\":2,\"repository\":\"r\",\"base\":\"{}\",\"root\":1,\"roles\":[\"timestamp\"]}}", hex9), "another format"),
        (format!("{{\"format\":1,\"repository\":\"r\",\"base\":\"{}\",\"root\":1,\"roles\":[\"timestamp\"],\"x\":1}}", hex9), "an extra field"),
        (format!("{{\"format\":1,\"repository\":\"-r\",\"base\":\"{}\",\"root\":1,\"roles\":[\"timestamp\"]}}", hex9), "an invalid name"),
        (format!("{{\"format\":1,\"repository\":\"r\",\"base\":\"{}\",\"root\":1,\"roles\":[\"targets\"]}}", hex9), "roles that are not closed"),
        (format!("{{\"format\":1,\"repository\":\"r\",\"base\":\"{}\",\"root\":1,\"roles\":[\"timestamp\",\"snapshot\"]}}", hex9), "roles out of order"),
        (format!("{{\"format\":1,\"repository\":\"r\",\"base\":\"{}\",\"root\":1,\"roles\":[]}}", hex9), "no roles"),
        (format!("{{\"format\":1,\"repository\":\"r\",\"base\":\"{}\",\"root\":0,\"roles\":[\"timestamp\"]}}", hex9), "a base with root 0"),
        ("{\"format\":1,\"repository\":\"r\",\"base\":null,\"root\":0,\"roles\":[\"timestamp\"]}".to_string(), "a create plan without all roles"),
        ("{\"format\":1,\"repository\":\"r\",\"base\":null,\"root\":2,\"roles\":[\"root\",\"targets\",\"snapshot\",\"timestamp\"]}".to_string(), "no base with a root version"),
        (format!("{{\"format\":1,\"repository\":\"r\",\"base\":\"{}\",\"root\":1,\"roles\":[\"timestamp\",\"timestamp\"]}}", hex9), "a repeated role"),
        (format!("{{\"format\":1,\"repository\":\"r\",\"base\":\"{}\",\"root\":1,\"roles\":[\"keys\"]}}", hex9), "an unknown role"),
        (format!("{{\"format\":1,\"repository\":\"r\",\"base\":\"{}\",\"root\":18446744073709551615,\"roles\":[\"root\"]}}", hex9), "the largest root version"),
        ("{\"format\":1,\"repository\":\"r\",\"base\":\"AB\",\"root\":1,\"roles\":[\"root\"]}".to_string(), "a short base"),
        ("not json".to_string(), "no JSON"),
        (format!("{{\"format\":1,\"repository\":\"{}\",\"base\":null,\"root\":0,\"roles\":[]}}", "r".repeat(5000)), "more than 4 KiB"),
    ] {
        c.check(Plan::parse(text.as_bytes()).is_none(), &format!("plan: {} is refused", what));
    }
    c.check(publish::closure(&[Role::Targets]) == vec![Role::Targets, Role::Snapshot, Role::Timestamp], "plan: targets needs snapshot and timestamp");
    c.check(publish::closure(&[Role::Root, Role::Snapshot]) == vec![Role::Root, Role::Snapshot, Role::Timestamp], "plan: a snapshot rotation");
    c.check(publish::closure(&[Role::Root, Role::Root]) == vec![Role::Root], "plan: a root rotation changes only root");
}

fn parse(words: &str) -> Result<publish_cli::Options, String> {
    let mut args: Vec<&[u8]> = vec![b"spam"];
    args.extend(words.split(' ').filter(|w| !w.is_empty()).map(str::as_bytes));
    publish_cli::parse(&args)
}

fn lines(c: &mut Checks) {
    let d = "2030-01-01T00:00:00Z";
    let h = "ab".repeat(32);
    let ok = [
        "key generate k".to_string(),
        "--json key generate /x/k".to_string(),
        format!("repo create /srv/r --name main --role-key root=r.pub --role-key timestamp=t.pub --role-key snapshot=s.pub --role-key targets=g.pub --expires root={} --expires targets={} --signing-key r", d, d),
        format!("repo create /srv/r --name main --role-key root=a.pub --role-key root=b.pub --threshold root=2 --role-key timestamp=t.pub --role-key snapshot=s.pub --role-key targets=g.pub --expires root={} --expires targets={} --signing-key a --signing-key b", d, d),
        format!("repo publish /srv/r a.slpkg b.slpkg --root-sha256 {} --publisher-key p.pub --expires targets={} --signing-key g", h, d),
        format!("repo sign /srv/r --root-sha256 {}", h),
        format!("repo sign /srv/r --root-sha256 {} --expires timestamp={} --signing-key t --json", h, d),
        format!("repo rotate-key /srv/r --root-sha256 {} --role targets --old a.pub --new b.pub --expires root={} --expires targets={} --signing-key r", h, d, d),
        format!("repo rotate-key /srv/r --root-sha256 {} --role root --old a.pub --new b.pub --expires root={} --signing-key r", h, d),
    ];
    for line in &ok {
        c.check(parse(line).is_ok(), &format!("publisher command line accepted: {}", line));
    }
    let bad = [
        ("key", "key without generate"),
        ("key generate", "key generate without FILE"),
        ("key generate a b", "two key files"),
        ("key generate k --signing-key x", "an option key generate does not take"),
        ("repo create relative --name m", "a relative directory"),
        ("repo sign /srv/r", "sign without --root-sha256"),
        ("repo sign /srv/../r --root-sha256 HEX", "a dotted directory"),
        ("repo sign http://h/r --root-sha256 HEX", "an HTTP directory"),
        ("repo create /srv/r --name main --role-key root=r.pub --expires root=2030-01-01T00:00:00Z --signing-key r", "create without every role's key"),
        ("repo create /srv/r --name main --role-key root=a.pub --role-key root=b.pub --role-key timestamp=t.pub --role-key snapshot=s.pub --role-key targets=g.pub --expires root=2030-01-01T00:00:00Z --expires targets=2030-01-01T00:00:00Z --signing-key a", "several keys without a threshold"),
        ("repo create /srv/r --name main --role-key root=a.pub --threshold root=2 --role-key timestamp=t.pub --role-key snapshot=s.pub --role-key targets=g.pub --expires root=2030-01-01T00:00:00Z --expires targets=2030-01-01T00:00:00Z --signing-key a", "a threshold above the keys"),
        ("repo create /srv/r --name main --role-key root=r.pub --role-key timestamp=t.pub --role-key snapshot=s.pub --role-key targets=g.pub --expires root=2030-01-01T00:00:00Z --signing-key r", "create without a targets expiry"),
        ("repo create /srv/r --role-key root=r.pub --role-key timestamp=t.pub --role-key snapshot=s.pub --role-key targets=g.pub --expires root=2030-01-01T00:00:00Z --expires targets=2030-01-01T00:00:00Z --signing-key r", "create without --name"),
        ("repo create /srv/r --name -m --role-key root=r.pub --role-key timestamp=t.pub --role-key snapshot=s.pub --role-key targets=g.pub --expires root=2030-01-01T00:00:00Z --expires targets=2030-01-01T00:00:00Z --signing-key r", "an invalid repository name"),
        ("repo create /srv/r --name m --role-key root=r.pub --role-key timestamp=t.pub --role-key snapshot=s.pub --role-key targets=g.pub --expires root=2030-01-01T00:00:00Z --expires targets=2030-01-01T00:00:00Z", "create without a signing key"),
        ("repo publish /srv/r --root-sha256 HEX --publisher-key p --expires targets=2030-01-01T00:00:00Z --signing-key g", "publish without an archive"),
        ("repo publish /srv/r a.slpkg --root-sha256 HEX --expires targets=2030-01-01T00:00:00Z --signing-key g", "publish without a publisher key"),
        ("repo publish /srv/r a.slpkg --root-sha256 HEX --publisher-key p --signing-key g", "publish without a targets expiry"),
        ("repo publish /srv/r a.slpkg --root-sha256 HEX --publisher-key p --expires targets=2030-01-01T00:00:00Z --expires root=2030-01-01T00:00:00Z --signing-key g", "publish with a root expiry"),
        ("repo rotate-key /srv/r --root-sha256 HEX --old a --new b --expires root=2030-01-01T00:00:00Z --signing-key r", "rotate-key without --role"),
        ("repo rotate-key /srv/r --root-sha256 HEX --role targets --old a --new b --expires root=2030-01-01T00:00:00Z --signing-key r", "rotate-key without the role's expiry"),
        ("repo rotate-key /srv/r --root-sha256 HEX --role root --old a --new b --expires root=2030-01-01T00:00:00Z --expires targets=2030-01-01T00:00:00Z --signing-key r", "an expiry rotate-key does not change"),
        ("repo sign /srv/r --root-sha256 HEX --expires timestamp=2030-01-01", "a date without a time"),
        ("repo sign /srv/r --root-sha256 HEX --expires stamp=2030-01-01T00:00:00Z", "an unknown role"),
        ("repo sign /srv/r --root-sha256 HEX --expires timestamp=2030-01-01T00:00:00Z --expires timestamp=2031-01-01T00:00:00Z", "a repeated expiry"),
        ("repo sign /srv/r --root-sha256 HEX --user", "--user"),
        ("repo sign /srv/r --root-sha256 HEX --system", "--system"),
        ("repo sign /srv/r --root-sha256 HEX --root /x", "--root"),
        ("repo sign /srv/r --root-sha256 HEX --profile p", "--profile"),
        ("repo sign /srv/r --root-sha256 HEX --dry-run", "--dry-run"),
        ("repo sign /srv/r --root-sha256 HEX --name x", "--name outside create"),
        ("repo sign /srv/r --root-sha256 HEX --publisher-key p", "--publisher-key outside publish"),
        ("repo sign /srv/r --root-sha256 HEX --role root", "--role outside rotate-key"),
        ("repo sign /srv/r --root-sha256 HEX extra", "an extra operand"),
        ("repo sign /srv/r --root-sha256 HEX --signing-key", "a missing value"),
        ("repo sign /srv/r --root-sha256 HEX --signing-key --json", "an option as a value"),
        ("repo sign /srv/r --root-sha256 HEX --bogus", "an unknown option"),
    ];
    for (line, what) in bad {
        let line = line.replace("HEX", &h);
        c.check(parse(&line).is_err(), &format!("publisher command line refused: {}", what));
        let mut args: Vec<&[u8]> = vec![b"spam"];
        args.extend(line.split(' ').map(str::as_bytes));
        c.check(spam::cli::validate_arguments(&args).is_err(), &format!("validate_arguments refuses: {}", what));
    }
    c.check(parse(&format!("repo sign /srv/r --root-sha256 {}", h.to_uppercase())).is_err(), "publisher command line refused: an uppercase fingerprint");
    c.check(parse(&format!("repo create /srv/r --name m --role-key root=r --threshold root=01 --role-key timestamp=t --role-key snapshot=s --role-key targets=g --expires root={} --expires targets={} --signing-key r", d, d)).is_err(), "publisher command line refused: a threshold with a leading zero");
    c.check(!publish_cli::wants(&[b"spam", b"repo", b"add", b"x"]) && !publish_cli::wants(&[b"spam", b"repo", b"list"]), "the consumer repo commands stay with the general parser");
    c.check(publish_cli::wants(&[b"spam", b"--json", b"repo", b"publish"]) && publish_cli::wants(&[b"spam", b"key"]), "--json before a publisher command");
    let o = parse(&format!("repo sign /srv/r --root-sha256 {} --expires snapshot={} --expires timestamp={}", h, d, d)).unwrap();
    c.check(o.expires.keys().copied().collect::<Vec<_>>() == vec![Role::Timestamp, Role::Snapshot] || o.expires.len() == 2, "publisher command line: two expiry dates");
}

fn model(c: &mut Checks) {
    let base = super::repo_fixture::standard_root(&super::repo_fixture::Keys::new(), 1);
    let (k3, k9) = (pf::key(3), pf::key(9));
    let rotated = publish::rotated(&base, Role::Timestamp, &k3, &k9).unwrap();
    c.check(publish::key_change(&base, &rotated) == Some(Some((Role::Timestamp, k3, k9))), "model: rotate-key replaces one key in place");
    c.check(publish::key_change(&base, &base) == Some(None), "model: identical keys are a renewal");
    let mut two = rotated.clone();
    two.snapshot.keys = vec![pf::key(10)];
    c.check(publish::key_change(&base, &two).is_none(), "model: two roles changed is no publisher change");
    let mut threshold = base.clone();
    threshold.root.threshold = 3;
    c.check(publish::key_change(&base, &threshold).is_none(), "model: a threshold change is no publisher change");
    let mut added = base.clone();
    added.targets.keys.push(pf::key(11));
    c.check(publish::key_change(&base, &added).is_none(), "model: an added key is no publisher change");
    let mut shared = base.clone();
    shared.timestamp.keys = vec![pf::key(4)];
    c.check(publish::key_change(&base, &shared).is_none(), "model: a key moved into another role's list is refused");
    c.check(matches!(publish::rotated(&base, Role::Timestamp, &pf::key(9), &pf::key(10)), Err(Error::Repo("invalid", _))), "model: rotating a key the role does not list");
    c.check(matches!(publish::rotated(&base, Role::Timestamp, &k3, &pf::key(4)), Err(Error::Repo("invalid", _))), "model: rotating to a key another role lists");
    c.check(publish::shares_keys(&shared) && !publish::shares_keys(&base), "model: shared keys are detected");
    let entry = |arch: &[&str]| spam::repo_metadata::Target {
        name: "a".to_string(),
        version: "1.0.0".to_string(),
        description: "d".to_string(),
        architecture: arch.iter().map(|s| s.to_string()).collect(),
        url: "x".to_string(),
        length: 1,
        sha256: [0; 32],
        keys: vec![[1; 32]],
        runtime: vec![],
        build: vec![],
        optional: vec![],
        provides: vec![],
        conflicts: vec![],
    };
    c.check(publish::clash(&entry(&["x86_64"]), &entry(&["x86_64", "arm"])), "model: an architecture in common clashes");
    c.check(publish::clash(&entry(&["any"]), &entry(&["x86_64"])) && publish::clash(&entry(&["riscv"]), &entry(&["any"])), "model: any clashes with every architecture");
    c.check(!publish::clash(&entry(&["x86_64"]), &entry(&["aarch64"])), "model: disjoint architectures do not clash");
    let mut other = entry(&["x86_64"]);
    other.version = "1.0.1".to_string();
    c.check(!publish::clash(&entry(&["x86_64"]), &other), "model: another version does not clash");
    let mut twin = entry(&["x86_64"]);
    twin.version = "1.0.0+build.7".to_string();
    c.check(publish::clash(&entry(&["x86_64"]), &twin), "model: a build-metadata twin of the version clashes (the library's rule)");
    c.check(!publish::clash(&entry(&["aarch64"]), &twin), "model: a build-metadata twin for another architecture does not clash");
    c.check(publish::clash(&entry(&["any"]), &entry(&["any"])), "model: any clashes with any");
    c.check(!publish::own_architectures_valid(&entry(&["any", "x86_64"])) && !publish::own_architectures_valid(&entry(&["x86_64", "x86_64"])), "model: any beside another architecture, or one twice, is refused within an entry");
    c.check(publish::own_architectures_valid(&entry(&["x86_64", "aarch64"])) && publish::own_architectures_valid(&entry(&["any"])), "model: disjoint lists and any alone are valid");
    c.check(publish::archive_path(&[0xab; 32]) == format!("packages/{}.slpkg", "ab".repeat(32)), "model: archives are content-addressed");
    let _ = Release::new(Plan { repository: NAME.to_string(), base: None, root: 0, roles: ORDER.to_vec() });
}

fn mode(dir: &fs::Fd, name: &str) -> Option<u32> {
    fs::lstat(dir, name).ok().map(|s| s.st_mode & 0o7777)
}

fn key_files(c: &mut Checks) {
    let Some((dir, path)) = pf::scratch("publish-keys") else {
        c.check(false, "key files: scratch directory");
        return;
    };
    let key_path = format!("{}/a", path);
    let made = keyfile::generate(&key_path, store::no_fault);
    c.check(made.is_ok(), "key files: generate writes a key pair");
    c.check(mode(&dir, "a") == Some(0o600) && mode(&dir, "a.pub") == Some(0o644), "key files: modes 0600 and 0644");
    let private = dir.read("a", 200, false).unwrap_or_default();
    let public = dir.read("a.pub", 200, false).unwrap_or_default();
    let seed = keyfile::parse_private(&private);
    c.check(seed.as_ref().map(|s| s.public()) == keyfile::parse_public(&public), "key files: FILE.pub is the public key of FILE");
    c.check(made.as_ref().map(|(k, _)| Some(*k) == keyfile::parse_public(&public)).unwrap_or(false), "key files: generate returns the public key");
    c.check(matches!(keyfile::generate(&key_path, store::no_fault), Err(Error::Repo("exists", _))), "key files: an existing key file is never replaced");
    c.check(dir.read("a", 200, false).ok() == Some(private.clone()), "key files: the refused generate left the key unchanged");
    // Only FILE exists (no FILE.pub): exclusive creation alone must refuse it.
    dir.write_new_mode("c", b"user data", 0o600).unwrap();
    c.check(
        matches!(keyfile::generate(&format!("{}/c", path), store::no_fault), Err(Error::Repo("exists", _)))
            && dir.read("c", 200, false).ok().as_deref() == Some(&b"user data"[..])
            && fs::lstat(&dir, "c.pub").is_err(),
        "key files: an existing FILE without FILE.pub is never overwritten",
    );
    dir.write_new_mode("b.pub", b"x", 0o644).unwrap();
    c.check(matches!(keyfile::generate(&format!("{}/b", path), store::no_fault), Err(Error::Repo("exists", _))) && fs::lstat(&dir, "b").is_err(), "key files: an existing FILE.pub refuses generate and creates nothing");
    let read = keyfile::read_private(&key_path, None);
    c.check(read.as_ref().map(|s| s.public()).ok() == seed.as_ref().map(|s| s.public()), "key files: read_private reads a safe key");
    c.check(keyfile::read_public(&format!("{}/a.pub", path)).ok() == seed.as_ref().map(|s| s.public()), "key files: read_public");
    // Refusals of unsafe private key files.
    dir.write_new_mode("loose", &private, 0o640).unwrap();
    c.check(matches!(keyfile::read_private(&format!("{}/loose", path), None), Err(Error::Repo("invalid", m)) if m.contains("chmod 600")), "key files: a group-readable key is refused");
    // Each of the six group and other permission bits on its own (review round 2).
    for bit in [0o040, 0o020, 0o010, 0o004, 0o002, 0o001] {
        let name = format!("bit{:o}", bit);
        dir.write_new_mode(&name, &private, 0o600 | bit).unwrap();
        c.check(
            matches!(keyfile::read_private(&format!("{}/{}", path, name), None), Err(Error::Repo("invalid", m)) if m.contains("chmod 600")),
            &format!("key files: a key of mode {:04o} is refused", 0o600 | bit),
        );
    }
    dir.write_new_mode("readonly", &private, 0o400).unwrap();
    c.check(keyfile::read_private(&format!("{}/readonly", path), None).is_ok(), "key files: a key of mode 0400 is read");
    dir.link("link", "a").unwrap();
    c.check(matches!(keyfile::read_private(&format!("{}/link", path), None), Err(Error::Repo("invalid", m)) if m.contains("symbolic link")), "key files: a symbolic link is refused");
    let wrong = b"slopinux-ed25519-private-key-v1\nzz";
    dir.write_new_mode("short", wrong, 0o600).unwrap();
    c.check(matches!(keyfile::read_private(&format!("{}/short", path), None), Err(Error::Repo("invalid", _))), "key files: a file of another length is refused");
    c.check(matches!(keyfile::read_private(&format!("{}/a.pub", path), None), Err(Error::Repo("invalid", _))), "key files: a public key file is not a private key");
    c.check(keyfile::read_private(&format!("{}/missing", path), None).is_err(), "key files: a missing file is refused");
    let st = fs::lstat(&dir, ".").unwrap();
    c.check(
        matches!(keyfile::read_private(&key_path, Some((st.st_dev, st.st_ino))), Err(Error::Repo("invalid", m)) if m.contains("repository directory")),
        "key files: a key inside the repository a command writes is refused",
    );
    // Inside a repository (repository.json) or a SPAM state directory (.lock + profiles).
    let repo = dir.mkdir_mode("repo", 0o700).unwrap();
    repo.write_new_mode("repository.json", b"{}", 0o644).unwrap();
    let inner = repo.mkdir_mode("keys", 0o700).unwrap();
    inner.write_new_mode("k", &private, 0o600).unwrap();
    c.check(matches!(keyfile::read_private(&format!("{}/repo/keys/k", path), None), Err(Error::Repo("invalid", m)) if m.contains("a repository directory")), "key files: a key inside a repository directory is refused");
    c.check(matches!(keyfile::generate(&format!("{}/repo/keys/new", path), store::no_fault), Err(Error::Repo("invalid", _))) && fs::lstat(&inner, "new").is_err(), "key files: generate refuses a repository directory and creates nothing");
    let state = dir.mkdir_mode("state", 0o700).unwrap();
    state.write_new_mode(".lock", b"", 0o600).unwrap();
    state.mkdir_mode("profiles", 0o700).unwrap();
    c.check(matches!(keyfile::generate(&format!("{}/state/new", path), store::no_fault), Err(Error::Repo("invalid", m)) if m.contains("SPAM state")), "key files: generate refuses a SPAM state directory");
    let open = dir.mkdir_mode("open", 0o777).unwrap();
    open.mode(0o777).unwrap();
    c.check(keyfile::generate(&format!("{}/open/k", path), store::no_fault).is_err() && fs::lstat(&open, "k").is_err(), "key files: generate refuses a directory others can write");
    if let Some(seed) = seed {
        // The key bytes never appear in an error message.
        let hex = spam::repo_metadata::hex(seed.bytes());
        let messages = [
            keyfile::read_private(&format!("{}/loose", path), None).err(),
            keyfile::read_private(&format!("{}/repo/keys/k", path), None).err(),
            keyfile::generate(&key_path, store::no_fault).err(),
        ];
        c.check(messages.iter().all(|m| !format!("{:?}", m).contains(&hex)), "key files: no message contains the private key");
    }
    drop(dir);
    if let Some((top, _)) = pf::scratch("publish-keys-cleanup") {
        drop(top);
    }
}

fn names(list: &[(String, String)]) -> Vec<String> {
    list.iter().map(|(n, v)| format!("{} {}", n, v)).collect()
}

fn flows(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("publish-flows") else {
        c.check(false, "flows: scratch directory");
        return;
    };
    let dir = format!("{}/repo", path);
    let now = T + 60;
    let keys = Keys::single();
    let created = pf::create(&dir, &keys, &[0, 3, 4, 5], now);
    c.check(created.as_ref().is_ok_and(|r| r.committed && r.root_version == 1), "flows: create commits root 1 and an empty release");
    let Ok(created) = created else { return };
    let anchor = created.root_sha256;
    let root1 = top.read("repo/metadata/root/1.json", 1 << 20, false).unwrap_or_default();
    c.check(package::sha256(&root1) == anchor, "flows: the fingerprint is the SHA-256 of metadata/root/1.json");
    c.check(top.dir("repo/pending").is_err(), "flows: no pending release is left");
    let modes = ["repo", "repo/metadata", "repo/metadata/root", "repo/repository.json", "repo/metadata/root/1.json", "repo/metadata/targets/1.json"];
    c.check(modes.iter().all(|m| matches!(mode(&top, m), Some(0o755 | 0o644))), "flows: repository files are 0644 and directories 0755");
    let first = pf::client(&dir, &anchor, None, now);
    c.check(first.as_ref().is_ok_and(|(_, n)| n.is_empty()), "flows: a client adds the new, empty repository");
    c.check(pf::create(&dir, &keys, &[0, 3, 4, 5], now).is_err_and(|e| matches!(e, Error::Repo("exists", _))), "flows: create refuses a directory that is not empty");
    let hello = pf::archive("hello", "1.0.0", "'libgreet@>=1.0.0'");
    let lib = pf::archive("libgreet", "1.0.0", "");
    let published = pf::publish(&dir, &anchor, &[hello.clone(), lib.clone()], &[Role::Targets, Role::Snapshot, Role::Timestamp], &[5, 4, 3], now);
    c.check(published.as_ref().is_ok_and(|r| r.committed && r.added.len() == 2), "flows: publish two archives in one release");
    let path_of = |a: &[u8]| publish::archive_path(&package::sha256(a));
    c.check(top.read(&format!("repo/{}", path_of(&hello)), 1 << 20, false).ok() == Some(hello.clone()), "flows: the archive is in packages/ under its SHA-256");
    let (state, got) = match first {
        Ok((s, _)) => match pf::client(&dir, &anchor, Some(&s), now) {
            Ok(x) => x,
            Err(e) => {
                c.check(false, &format!("flows: client update after publish: {:?}", e));
                return;
            }
        },
        Err(_) => return,
    };
    c.check(names(&got) == vec!["hello 1.0.0", "libgreet 1.0.0"], "flows: the client sees both packages");
    // The archives pass the client's package check (signed entry and package signature).
    let mut t = repository::LocalDirectory::open(&dir).unwrap();
    let targets = state.targets(now).unwrap().clone();
    c.check(targets.packages.iter().all(|e| repository::fetch_package(&mut t, e).is_ok()), "flows: every published archive passes check_package");
    c.check(
        matches!(pf::publish(&dir, &anchor, core::slice::from_ref(&hello), &[Role::Targets, Role::Snapshot, Role::Timestamp], &[5, 4, 3], now), Err(Error::Repo("exists", _))),
        "flows: the same name and version again is refused",
    );
    // The targets architecture rule (merged from PR #109): disjoint variants of one
    // version publish, in one run and in two; overlaps are refused before signing.
    let all = [Role::Targets, Role::Snapshot, Role::Timestamp];
    let variant = |v: &str, a: &[&str]| pf::archive_for("multi", v, "", a).unwrap();
    c.check(pf::publish(&dir, &anchor, &[variant("1.0.0", &["x86_64"]), variant("1.0.0", &["aarch64"])], &all, &[5, 4, 3], now).is_ok_and(|r| r.committed), "flows: disjoint architecture variants of one version in one run");
    c.check(pf::publish(&dir, &anchor, &[variant("1.0.0", &["riscv64", "mips"])], &all, &[5, 4, 3], now).is_ok_and(|r| r.committed), "flows: another disjoint variant in a second run");
    for (v, a, code, what) in [
        ("1.0.0+b1", &["x86_64"][..], "exists", "a build-metadata twin for a published architecture"),
        ("1.0.0", &["any"][..], "exists", "any beside published architectures"),
        ("1.0.0", &["mips"][..], "exists", "one architecture of a published list"),
        ("1.0.0", &["any", "sparc"][..], "invalid", "any together with another architecture in one archive"),
    ] {
        let Some(bytes) = pf::archive_for("multi", v, "", a) else {
            c.check(true, &format!("flows: (the package format refuses {} itself)", what));
            continue;
        };
        let got = pf::publish(&dir, &anchor, &[bytes], &all, &[5, 4, 3], now);
        c.check(matches!(&got, Err(Error::Repo(x, _)) if *x == code) && top.dir("repo/pending").is_err(), &format!("flows: {} is refused ({}) before anything is signed", what, code));
    }
    c.check(
        matches!(pf::publish(&dir, &anchor, &[variant("2.0.0", &["sparc"]), variant("2.0.0+x", &["sparc"])], &all, &[5, 4, 3], now), Err(Error::Repo("exists", _))),
        "flows: two overlapping archives in one run are refused",
    );
    c.check(
        matches!(pf::publish(&dir, &anchor, &[pf::archive("x", "1.0.0", "")], &[Role::Targets], &[5, 4, 3], now), Err(Error::Repo("usage", _))),
        "flows: a key that signs nothing in the release is refused",
    );
    c.check(
        matches!(pf::publish(&dir, &[1; 32], &[pf::archive("x", "1.0.0", "")], &[Role::Targets], &[5], now), Err(Error::Repo("repository", m)) if m.contains("fingerprint")),
        "flows: a wrong fingerprint is refused",
    );
    c.check(top.dir("repo/pending").is_err(), "flows: refused commands leave no pending release");
    // Renew only the timestamp.
    let renewed = pf::sign(&dir, &anchor, &[Role::Timestamp], &[3], now + 10);
    c.check(renewed.as_ref().is_ok_and(|r| r.committed && r.status.len() == 1), "flows: sign renews the timestamp alone");
    let state = pf::client(&dir, &anchor, Some(&state), now + 10).map(|x| x.0);
    let renewed_version = renewed.as_ref().map(|r| r.status[0].version).unwrap_or(0);
    c.check(state.as_ref().is_ok_and(|s| s.floor(Role::Timestamp).version == renewed_version), "flows: the client accepts the renewed timestamp");
    c.check(matches!(pf::sign(&dir, &anchor, &[], &[], now), Err(Error::Repo("usage", _))), "flows: sign with nothing to do is refused");
    let past = {
        let repo = spam::publish_repo::open(&dir, false).unwrap();
        pf::run_with(&[3], |s| spam::publish_repo::sign(&repo, &anchor, &spam::publish_repo::Signing { expires: &pf::expires(&[Role::Timestamp], now), seeds: s, now, hook: pf::hook }))
    };
    c.check(matches!(past, Err(Error::Repo("invalid", m)) if m.contains("not in the future")), "flows: an expiry that is not in the future is refused");
    // Rotate the targets key: old clients and new clients follow.
    let rotated = pf::rotate(&dir, &anchor, pf::Change { role: Role::Targets, old: 5, new: 6 }, &[Role::Root, Role::Targets, Role::Snapshot, Role::Timestamp], &[0, 5, 6, 4, 3], now + 20);
    c.check(rotated.as_ref().is_ok_and(|r| r.committed && r.root_version == 2), "flows: rotate-key targets writes root 2");
    let state = state.and_then(|s| pf::client(&dir, &anchor, Some(&s), now + 20).map(|x| x.0));
    c.check(state.as_ref().is_ok_and(|s| s.root().targets.keys == vec![pf::key(6)]), "flows: the client walks to the new root");
    // A publish signed by the removed targets key signs nothing now.
    c.check(
        matches!(pf::publish(&dir, &anchor, &[pf::archive("y", "1.0.0", "")], &[Role::Targets, Role::Snapshot, Role::Timestamp], &[5, 4, 3], now + 30), Err(Error::Repo("usage", _))),
        "flows: the rotated-out key can no longer sign targets",
    );
    c.check(
        pf::publish(&dir, &anchor, &[pf::archive("y", "1.0.0", "")], &[Role::Targets, Role::Snapshot, Role::Timestamp], &[6, 4, 3], now + 30).is_ok(),
        "flows: the new targets key publishes",
    );
    let fresh = pf::client(&dir, &anchor, None, now + 30);
    c.check(fresh.as_ref().is_ok_and(|(_, n)| n.len() == 6), "flows: a new client from the first fingerprint follows the chain");
    // Rotate a root key: root 3 must meet the old and the new root threshold.
    let half = pf::rotate(&dir, &anchor, pf::Change { role: Role::Root, old: 0, new: 1 }, &[Role::Root], &[1], now + 40);
    c.check(half.as_ref().is_ok_and(|r| !r.committed && r.status[0].thresholds.len() == 2), "flows: a root rotation signed only by the new key stays pending");
    c.check(top.read("repo/metadata/root/3.json", 1 << 20, false).is_err(), "flows: the half-signed root 3 is not in place");
    c.check(pf::client(&dir, &anchor, state.as_ref().ok(), now + 40).is_ok_and(|(s, _)| s.root().header.version == 2), "flows: clients stay on root 2 meanwhile");
    let root_rotated = pf::sign(&dir, &anchor, &[], &[0], now + 40);
    c.check(root_rotated.as_ref().is_ok_and(|r| r.committed && r.root_version == 3), "flows: a root rotation signed by old and new keys");
    let state = state.and_then(|s| pf::client(&dir, &anchor, Some(&s), now + 40).map(|x| x.0));
    c.check(state.as_ref().is_ok_and(|s| s.root().root.keys == vec![pf::key(1)]), "flows: the client follows the root rotation");
    let newest = root_rotated.map(|r| r.root_sha256).unwrap_or([0; 32]);
    c.check(pf::sign(&dir, &newest, &[Role::Timestamp], &[3], now + 50).is_ok(), "flows: the newest root's fingerprint anchors too");
    c.check(pf::client(&dir, &anchor, None, now + 50).is_ok(), "flows: the first fingerprint still anchors a new client after two rotations");
    pf::remove_tree(&top, "repo");
}

/// Thresholds met by key holders who sign separately.
fn thresholds(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("publish-thresholds") else {
        c.check(false, "thresholds: scratch directory");
        return;
    };
    let dir = format!("{}/repo", path);
    let now = T + 60;
    let mut keys = Keys::single();
    keys.targets = vec![5, 6, 7];
    keys.thresholds[3] = 2;
    let Ok(created) = pf::create(&dir, &keys, &[0, 3, 4, 5, 6], now) else {
        c.check(false, "thresholds: create");
        return;
    };
    let anchor = created.root_sha256;
    let Ok((state, _)) = pf::client(&dir, &anchor, None, now) else {
        c.check(false, "thresholds: client");
        return;
    };
    let archive = pf::archive("tool", "1.0.0", "");
    let first = pf::publish(&dir, &anchor, &[archive], &[Role::Targets], &[5], now + 1);
    c.check(first.as_ref().is_ok_and(|r| !r.committed), "thresholds: one of two targets signatures leaves the release pending");
    if let Ok(r) = &first {
        let t = r.status.iter().find(|s| s.role == Role::Targets);
        c.check(t.is_some_and(|t| t.thresholds[0].signed.len() == 1 && t.thresholds[0].keys.threshold == 2), "thresholds: the report says 1 of 2 signatures");
        c.check(r.status.iter().filter(|s| s.header.is_none()).count() == 2, "thresholds: snapshot and timestamp are still to be created");
    }
    c.check(top.dir("repo/pending").is_ok(), "thresholds: the release is in pending/");
    let seen = pf::client(&dir, &anchor, Some(&state), now + 1);
    c.check(seen.as_ref().is_ok_and(|(_, n)| n.is_empty()), "thresholds: clients still see the previous release");
    // Copying the incomplete targets into place does not fool a client.
    let pending_targets = top.read("repo/pending/targets.json", 1 << 20, false).unwrap_or_default();
    c.check(spam::repo_sign::Envelope::parse(&pending_targets, Role::Targets).is_ok_and(|e| !e.meets(Role::Targets, &spam::repo_metadata::RoleKeys { keys: vec![pf::key(5), pf::key(6), pf::key(7)], threshold: 2 })), "thresholds: the pending targets file is below its threshold");
    c.check(matches!(pf::publish(&dir, &anchor, &[pf::archive("other", "1.0.0", "")], &[Role::Targets], &[6], now + 2), Err(Error::Repo("pending", _))), "thresholds: other commands refuse while a release is pending");
    c.check(matches!(pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[4, 3], now + 2), Err(Error::Repo("usage", m)) if m.contains("not complete")), "thresholds: snapshot cannot be created before targets is complete");
    c.check(matches!(pf::sign(&dir, &anchor, &[], &[5], now + 2), Err(Error::Repo("usage", _))), "thresholds: the same holder signing again signs nothing");
    let second = pf::sign(&dir, &anchor, &[], &[7], now + 3);
    c.check(second.as_ref().is_ok_and(|r| !r.committed && r.status[0].complete()), "thresholds: the second holder completes targets");
    let last = pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[4, 3], now + 4);
    c.check(last.as_ref().is_ok_and(|r| r.committed), "thresholds: the snapshot and timestamp holder commits the release");
    let seen = pf::client(&dir, &anchor, Some(&state), now + 4);
    c.check(seen.as_ref().is_ok_and(|(_, n)| names(n) == vec!["tool 1.0.0"]), "thresholds: clients see the release once it is complete");
    c.check(top.dir("repo/pending").is_err(), "thresholds: pending/ is removed after the commit");
    pf::remove_tree(&top, "repo");
}

/// The repository directory changed by someone else between runs.
fn hostile(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("publish-hostile") else {
        c.check(false, "hostile: scratch directory");
        return;
    };
    let dir = format!("{}/repo", path);
    let now = T + 60;
    let all = [Role::Targets, Role::Snapshot, Role::Timestamp];
    let Ok(created) = pf::create(&dir, &Keys::single(), &[0, 3, 4, 5], now) else {
        c.check(false, "hostile: create");
        return;
    };
    let anchor = created.root_sha256;
    let _ = pf::publish(&dir, &anchor, &[pf::archive("a", "1.0.0", "")], &all, &[5, 4, 3], now);
    let repo = top.dir("repo").unwrap();
    let meta = repo.dir("metadata/targets").unwrap();
    let original = meta.read("2.json", 1 << 20, false).unwrap();
    // A tampered targets file: one byte of its document changed.
    let mut tampered = original.clone();
    if let Some(at) = tampered.windows(5).position(|w| w == b"1.0.0") {
        tampered[at] = b'9';
    }
    meta.unlink("2.json").unwrap();
    meta.write_new_mode("2.json", &tampered, 0o644).unwrap();
    let refused = pf::publish(&dir, &anchor, &[pf::archive("b", "1.0.0", "")], &all, &[5, 4, 3], now);
    c.check(matches!(refused, Err(Error::Repo("repository", _))), "hostile: nothing is signed on top of a tampered targets file");
    meta.unlink("2.json").unwrap();
    meta.write_new_mode("2.json", &original, 0o644).unwrap();
    // A versioned file beyond the current ones (interrupted, foreign or rolled back).
    meta.write_new_mode("3.json", b"{}", 0o644).unwrap();
    c.check(matches!(pf::publish(&dir, &anchor, &[pf::archive("b", "1.0.0", "")], &all, &[5, 4, 3], now), Err(Error::Repo("repository", m)) if m.contains("3.json")), "hostile: an unreferenced newer targets file is refused");
    meta.unlink("3.json").unwrap();
    // A forged root 2 (signed by an unknown key) stops every command.
    let forged = {
        let mut root = super::repo_fixture::standard_root(&super::repo_fixture::Keys::new(), 2);
        root.header.repository = NAME.to_string();
        super::repo_fixture::sign(&root, &[12])
    };
    let roots = repo.dir("metadata/root").unwrap();
    roots.write_new_mode("2.json", &forged, 0o644).unwrap();
    c.check(matches!(pf::sign(&dir, &anchor, &[Role::Timestamp], &[3], now), Err(Error::Repo("repository", m)) if m.contains("root")), "hostile: a forged next root is refused");
    roots.unlink("2.json").unwrap();
    // A symbolic link in place of repository.json.
    let ts = repo.read("repository.json", 1 << 20, false).unwrap();
    repo.unlink("repository.json").unwrap();
    repo.link("repository.json", "metadata/targets/2.json").unwrap();
    c.check(matches!(pf::sign(&dir, &anchor, &[Role::Timestamp], &[3], now), Err(Error::Repo("repository", _))), "hostile: a symbolic link for repository.json is refused");
    repo.unlink("repository.json").unwrap();
    repo.write_new_mode("repository.json", &ts, 0o644).unwrap();
    // A pending release planted by someone without a key is refused before anyone signs it.
    c.check(
        pf::publish(&dir, &anchor, &[pf::archive("b", "1.0.0", "")], &[Role::Targets], &[5], now).is_ok_and(|r| !r.committed),
        "hostile: publish without snapshot and timestamp dates leaves a pending release",
    );
    // (a single-key targets role completes targets in that run; a pending release
    // waits only for snapshot and timestamp, which nothing has signed yet)
    let pending = repo.dir("pending");
    if let Ok(p) = pending {
        let plan = p.read("plan.json", 4096, false).unwrap_or_default();
        p.unlink("targets.json").ok();
        let evil = {
            let mut doc = spam::repo_metadata::Targets::parse(&spam::repo_sign::Envelope::parse(&original, Role::Targets).unwrap().document).unwrap();
            doc.header.version = 3;
            super::repo_fixture::sign(&doc, &[12])
        };
        p.write_new_mode("targets.json", &evil, 0o644).unwrap();
        c.check(
            matches!(pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[4, 3], now), Err(Error::Repo("repository", m)) if m.contains("pending")),
            "hostile: a pending targets file signed by no targets key is refused",
        );
        let _ = plan;
    } else {
        c.check(true, "hostile: (no pending release to tamper with)");
    }
    let unread: BTreeMap<u8, u8> = BTreeMap::new();
    let _ = (unread, MetaError::NoMetadata, FAR);
    pf::remove_tree(&top, "repo");
}

/// Review round 2, R1: a writer of the directory, with no key, edits a pending key
/// rotation (plan roles reduced to root, the other pending files removed). The next
/// holder's `repo sign` must refuse and change nothing; a fresh client can still add
/// the repository and an existing one can still update. For each role a rotation of
/// timestamp, snapshot and targets.
fn tampered_plans(c: &mut Checks) {
    for (role, old, new) in [(Role::Targets, 5, 9), (Role::Snapshot, 4, 10), (Role::Timestamp, 3, 11)] {
        let label = format!("publish-tamper-{}", role.name());
        let Some((top, path)) = pf::scratch(&label) else {
            c.check(false, "tampered plans: scratch directory");
            return;
        };
        let dir = format!("{}/repo", path);
        let now = T + 60;
        let mut keys = Keys::single();
        keys.root = vec![0, 1];
        keys.thresholds[0] = 2;
        let Ok(created) = pf::create(&dir, &keys, &[0, 1, 3, 4, 5], now) else {
            c.check(false, "tampered plans: create");
            return;
        };
        let anchor = created.root_sha256;
        let Ok((state, _)) = pf::client(&dir, &anchor, None, now) else {
            c.check(false, "tampered plans: client");
            return;
        };
        let roles = publish::closure(&[Role::Root, role]);
        let mut seeds = vec![0, new];
        seeds.extend(roles.iter().filter(|r| **r != Role::Root).map(|r| keys.of(*r)[0]));
        let half = pf::rotate(&dir, &anchor, pf::Change { role, old, new }, &roles, &seeds, now + 1);
        c.check(half.as_ref().is_ok_and(|r| !r.committed), &format!("tampered plans ({}): the rotation waits for the second root key", role.name()));
        let pending = top.dir("repo/pending").unwrap();
        let plan = Plan::parse(&pending.read("plan.json", 4096, false).unwrap_or_default());
        let Some(mut plan) = plan else {
            c.check(false, "tampered plans: plan.json");
            return;
        };
        plan.roles = vec![Role::Root];
        pending.unlink("plan.json").unwrap();
        pending.write_new_mode("plan.json", &plan.to_bytes(), 0o644).unwrap();
        for other in [Role::Targets, Role::Snapshot, Role::Timestamp] {
            let _ = pending.unlink(&format!("{}.json", other.name()));
        }
        let signed = pf::sign(&dir, &anchor, &[], &[1], now + 2);
        c.check(
            matches!(&signed, Err(Error::Repo("repository", m)) if m.contains("no publisher command")),
            &format!("tampered plans ({}): repo sign refuses the edited release (its plan is not the rotation's)", role.name()),
        );
        c.check(top.read("repo/metadata/root/2.json", 1 << 20, false).is_err(), &format!("tampered plans ({}): no root 2 is put in place", role.name()));
        c.check(pf::client(&dir, &anchor, None, now + 2).is_ok(), &format!("tampered plans ({}): a fresh client still adds the repository", role.name()));
        c.check(pf::client(&dir, &anchor, Some(&state), now + 2).is_ok(), &format!("tampered plans ({}): an existing client still updates", role.name()));
        pf::remove_tree(&top, "repo");
    }
}

/// The live repository and the clock change under a pending release: a replaced
/// `repository.json` (review round 2) and a pending document that expires before
/// the last signature (the maintainer's P2) are refused before anything is put in
/// place.
fn pending_changes(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("publish-pending-changes") else {
        c.check(false, "pending changes: scratch directory");
        return;
    };
    let dir = format!("{}/repo", path);
    let now = T + 60;
    let mut keys = Keys::single();
    keys.targets = vec![5, 6];
    keys.thresholds[3] = 2;
    let Ok(created) = pf::create(&dir, &keys, &[0, 3, 4, 5, 6], now) else {
        c.check(false, "pending changes: create");
        return;
    };
    let anchor = created.root_sha256;
    let repo = top.dir("repo").unwrap();
    let older = repo.read("repository.json", 1 << 16, false).unwrap();
    let _ = pf::sign(&dir, &anchor, &[Role::Timestamp], &[3], now + 1);
    let current = repo.read("repository.json", 1 << 16, false).unwrap();
    let first = pf::publish(&dir, &anchor, &[pf::archive("tool", "1.0.0", "")], &[Role::Targets], &[5], now + 2);
    c.check(first.is_ok_and(|r| !r.committed), "pending changes: a release waits for the second targets key");
    repo.unlink("repository.json").unwrap();
    repo.write_new_mode("repository.json", &older, 0o644).unwrap();
    c.check(
        matches!(pf::sign(&dir, &anchor, &[], &[6], now + 3), Err(Error::Repo("repository", m)) if m.contains("changed since")),
        "pending changes: repository.json replaced under a pending release is refused",
    );
    repo.unlink("repository.json").unwrap();
    repo.write_new_mode("repository.json", &current, 0o644).unwrap();
    pf::remove_tree(&repo, "pending");
    // A pending targets file dated to expire before the last holder signs.
    let soon = {
        let opened = spam::publish_repo::open(&dir, false).unwrap();
        let archive = pf::archive("late", "1.0.0", "");
        let entry = spam::publish_repo::entry_for(&archive, &[pf::key(super::repo_fixture::PUBLISHER)]).unwrap();
        pf::run_with(&[5], |s| spam::publish_repo::publish(&opened, &anchor, vec![(entry, archive)], &spam::publish_repo::Signing { expires: &pf::expires(&[Role::Targets], now + 100), seeds: s, now: now + 10, hook: pf::hook }))
    };
    c.check(soon.is_ok_and(|r| !r.committed), "pending changes: a release whose targets expire soon waits for a second key");
    c.check(pf::sign(&dir, &anchor, &[], &[6], now + 20).is_ok_and(|r| !r.committed), "pending changes: the second targets key completes targets in time");
    let late = pf::sign(&dir, &anchor, &[Role::Snapshot, Role::Timestamp], &[4, 3], now + 200);
    c.check(
        matches!(&late, Err(Error::Repo("expired", m)) if m.contains("targets") && m.contains("pending")),
        "pending changes: a pending targets file that has expired is not committed; the message names targets and the way out",
    );
    c.check(repo.read("metadata/targets/2.json", 1 << 20, false).is_err(), "pending changes: nothing of the expired release is in place");
    c.check(pf::client(&dir, &anchor, None, now + 200).is_ok_and(|(_, n)| n.is_empty()), "pending changes: clients still see the previous release");
    pf::remove_tree(&top, "repo");
}

/// Owner answer (2026-12-07): a role key that is lost is replaced by a new root
/// signed under the root threshold; the role's metadata is re-signed with the new
/// key only. Checked against the reader: an existing client updates across the
/// rotation (with recovery for timestamp and snapshot), a fresh client adds the
/// repository, metadata signed afterwards with the lost (stolen) key is refused,
/// and an attempt without a root key changes nothing. For each of timestamp,
/// snapshot and targets.
fn lost_keys(c: &mut Checks) {
    use spam::repo_metadata::{Header, MetaRef, Snapshot, Targets, Timestamp};
    for (role, lost, new) in [(Role::Targets, 5, 9), (Role::Snapshot, 4, 10), (Role::Timestamp, 3, 11)] {
        let what = role.name();
        let Some((top, path)) = pf::scratch(&format!("publish-lost-{}", what)) else {
            c.check(false, "lost keys: scratch directory");
            return;
        };
        let dir = format!("{}/repo", path);
        let now = T + 60;
        let keys = Keys::single();
        let Ok(created) = pf::create(&dir, &keys, &[0, 3, 4, 5], now) else {
            c.check(false, "lost keys: create");
            return;
        };
        let anchor = created.root_sha256;
        let _ = pf::publish(&dir, &anchor, &[pf::archive("tool", "1.0.0", "")], &[Role::Targets, Role::Snapshot, Role::Timestamp], &[5, 4, 3], now + 1);
        let Ok((state, _)) = pf::client(&dir, &anchor, None, now + 1) else {
            c.check(false, "lost keys: client");
            return;
        };
        let roles = publish::closure(&[Role::Root, role]);
        let others: Vec<usize> = roles.iter().filter(|r| **r != Role::Root && **r != role).map(|r| keys.of(*r)[0]).collect();
        // Without any root key: refused, nothing changes.
        let mut no_root = vec![new];
        no_root.extend(&others);
        c.check(
            matches!(pf::rotate(&dir, &anchor, pf::Change { role, old: lost, new }, &roles, &no_root, now + 2), Err(Error::Repo("usage", _))),
            &format!("lost keys ({}): without a root key the rotation is refused", what),
        );
        c.check(top.dir("repo/pending").is_err() && top.read("repo/metadata/root/2.json", 1 << 20, false).is_err(), &format!("lost keys ({}): the refused attempt wrote nothing", what));
        // With the root key and the new key, not the lost one.
        let mut seeds = vec![0, new];
        seeds.extend(&others);
        let rotated = pf::rotate(&dir, &anchor, pf::Change { role, old: lost, new }, &roles, &seeds, now + 3);
        c.check(rotated.as_ref().is_ok_and(|r| r.committed && r.root_version == 2), &format!("lost keys ({}): the rotation without the lost key commits root 2", what));
        let followed = pf::client(&dir, &anchor, Some(&state), now + 3);
        c.check(
            followed.as_ref().is_ok_and(|(s, n)| s.root().keys(role).keys == vec![pf::key(new)] && n.len() == 1),
            &format!("lost keys ({}): an existing client updates across the rotation", what),
        );
        c.check(pf::client(&dir, &anchor, None, now + 3).is_ok(), &format!("lost keys ({}): a fresh client adds the repository", what));
        // The thief signs a newer release with the lost key (and the other keys,
        // which it might also hold): refused by an existing and by a fresh client.
        let Ok((after, _)) = followed else { continue };
        let Some(cur) = after.current() else { continue };
        let header = |v: u64| Header { repository: pf::NAME.to_string(), version: v, issued: now + 4, expires: FAR };
        let signer = |r: Role| if r == role { lost } else { keys.of(r)[0] };
        let tg = cur.targets.doc.header.version + 1;
        let targets = super::repo_fixture::sign(&Targets { header: header(tg), packages: cur.targets.doc.packages.clone(), recipes: Vec::new(), unread: Vec::new(), removed: Vec::new() }, &[signer(Role::Targets)]);
        let sn = cur.snapshot.doc.header.version + 1;
        let snapshot = super::repo_fixture::sign(&Snapshot { header: header(sn), targets: MetaRef::describe(tg, &targets) }, &[signer(Role::Snapshot)]);
        let timestamp = super::repo_fixture::sign(&Timestamp { header: header(cur.timestamp.doc.header.version + 1), snapshot: MetaRef::describe(sn, &snapshot) }, &[signer(Role::Timestamp)]);
        let repo = top.dir("repo").unwrap();
        let entry = repo.read("repository.json", 1 << 16, false).unwrap();
        repo.dir("metadata/targets").unwrap().write_new_mode(&format!("{}.json", tg), &targets, 0o644).unwrap();
        repo.dir("metadata/snapshot").unwrap().write_new_mode(&format!("{}.json", sn), &snapshot, 0o644).unwrap();
        repo.unlink("repository.json").unwrap();
        repo.write_new_mode("repository.json", &timestamp, 0o644).unwrap();
        let expected = MetaError::Signature(role);
        c.check(pf::client(&dir, &anchor, Some(&after), now + 5).err() == Some(expected), &format!("lost keys ({}): metadata signed by the lost key is refused by an existing client", what));
        c.check(pf::client(&dir, &anchor, None, now + 5).err() == Some(expected), &format!("lost keys ({}): and by a fresh client", what));
        repo.unlink("repository.json").unwrap();
        repo.write_new_mode("repository.json", &entry, 0o644).unwrap();
        pf::remove_tree(&top, "repo");
    }
}

/// A transport that cannot read one path (an interrupted transfer).
struct Cut {
    inner: repository::LocalDirectory,
    path: String,
}

impl repository::Transport for Cut {
    fn fetch(&mut self, path: &str, max: usize) -> Result<Vec<u8>, repository::FetchError> {
        if path == self.path {
            return Err(repository::FetchError::Io(5));
        }
        self.inner.fetch(path, max)
    }
}

/// One update from `state` that cannot read `path`; returns the state to persist.
fn cut_update(dir: &str, path: &str, state: &TrustedState, now: u64) -> (TrustedState, Result<(), MetaError>) {
    let Ok(inner) = repository::LocalDirectory::open(dir) else {
        return (state.clone(), Err(MetaError::Missing(Role::Root)));
    };
    let update = repo_trust::update(state, &mut Cut { inner, path: path.to_string() }, now);
    (update.state, update.result)
}

/// Whether every version floor of `state` is zero (nothing trusted below root).
fn floors_reset(state: &TrustedState) -> bool {
    [Role::Timestamp, Role::Snapshot, Role::Targets].iter().all(|r| state.floor(*r).version == 0)
}

/// Review round 3, interaction (a): a lost-key rotation together with the
/// parent-reference rule (#109). Before the rotation one client is interrupted
/// with the new timestamp accepted and its snapshot not read, another with the
/// new snapshot accepted and its targets not read. The rotation then stops at
/// `timestamp-written`: the new repository.json is in place, root 2 is not.
/// In that moment every client (existing, both interrupted ones, a fresh one) is
/// refused with a signature error of the rotated role, never a rollback, and
/// persists what it accepted. After `repo sign` finishes the rotation each one,
/// continuing from what it persisted, is accepted at root 2. Removing the
/// timestamp or snapshot key resets the version floors (fast-forward recovery);
/// removing the targets key does not.
fn lost_key_references(c: &mut Checks) {
    for (role, lost, new) in [(Role::Targets, 5, 9), (Role::Snapshot, 4, 10), (Role::Timestamp, 3, 11)] {
        let what = role.name();
        let Some((top, path)) = pf::scratch(&format!("publish-lostref-{}", what)) else {
            c.check(false, "lost-key references: scratch directory");
            return;
        };
        let dir = format!("{}/repo", path);
        let now = T + 60;
        let keys = Keys::single();
        let Ok(created) = pf::create(&dir, &keys, &[0, 3, 4, 5], now) else {
            c.check(false, "lost-key references: create");
            return;
        };
        let anchor = created.root_sha256;
        let release = [Role::Targets, Role::Snapshot, Role::Timestamp];
        let first = pf::publish(&dir, &anchor, &[pf::archive("tool", "1.0.0", "")], &release, &[5, 4, 3], now + 1);
        let Ok((existing, _)) = pf::client(&dir, &anchor, None, now + 1) else {
            c.check(false, "lost-key references: client");
            return;
        };
        let second = pf::publish(&dir, &anchor, &[pf::archive("tool", "2.0.0", "")], &release, &[5, 4, 3], now + 2);
        c.check(
            first.is_ok_and(|r| r.committed) && second.is_ok_and(|r| r.committed && r.status.iter().all(|s| s.version == 3)),
            &format!("lost-key references ({}): two releases before the rotation", what),
        );
        let (no_snapshot, cut) = cut_update(&dir, &repository::snapshot_path(3), &existing, now + 2);
        c.check(
            cut.is_err() && no_snapshot.floor(Role::Timestamp).version == 3 && no_snapshot.floor(Role::Snapshot).version == 2,
            &format!("lost-key references ({}): a client interrupted after the timestamp keeps it", what),
        );
        let (no_targets, cut) = cut_update(&dir, &repository::targets_path(3), &existing, now + 2);
        c.check(
            cut.is_err() && no_targets.floor(Role::Snapshot).version == 3 && no_targets.floor(Role::Targets).version == 2,
            &format!("lost-key references ({}): a client interrupted after the snapshot keeps it", what),
        );
        // The rotation without the lost key, stopped once repository.json is written.
        let roles = publish::closure(&[Role::Root, role]);
        let mut seeds = vec![0, new];
        seeds.extend(roles.iter().filter(|r| **r != Role::Root && **r != role).map(|r| keys.of(*r)[0]));
        pf::arm_after_timestamp();
        let stopped = pf::rotate(&dir, &anchor, pf::Change { role, old: lost, new }, &roles, &seeds, now + 3);
        pf::arm(0);
        c.check(
            stopped.is_err() && top.dir("repo/pending").is_ok() && top.read("repo/metadata/root/2.json", 1 << 20, false).is_err(),
            &format!("lost-key references ({}): the rotation stopped between repository.json and root 2", what),
        );
        let mut clients: Vec<(&str, Option<TrustedState>)> =
            vec![("existing", Some(existing)), ("interrupted before its snapshot", Some(no_snapshot)), ("interrupted before its targets", Some(no_targets)), ("fresh", None)];
        for (label, state) in clients.iter_mut() {
            let (kept, result) = pf::client_persisting(&dir, &anchor, state.as_ref(), now + 3);
            c.check(
                result == Err(MetaError::Signature(role)),
                &format!("lost-key references ({}): the {} client is refused in the moment with a signature error", what, label),
            );
            *state = kept;
        }
        let finished = pf::sign(&dir, &anchor, &[], &[], now + 4);
        c.check(
            finished.is_ok_and(|r| r.committed && r.root_version == 2),
            &format!("lost-key references ({}): repo sign finishes the stopped rotation", what),
        );
        for (label, state) in &clients {
            if let Some(s) = state {
                // Only the root chain: repository.json cannot be read.
                let (walked, result) = cut_update(&dir, repository::TIMESTAMP_PATH, s, now + 4);
                c.check(
                    result.is_err() && walked.root().header.version == 2 && floors_reset(&walked) == (role != Role::Targets || floors_reset(s)),
                    &format!("lost-key references ({}): the {} client's floors are reset exactly when a timestamp or snapshot key was removed", what, label),
                );
            }
            let updated = pf::client(&dir, &anchor, state.as_ref(), now + 4);
            c.check(
                updated.is_ok_and(|(s, n)| {
                    let mut n = names(&n);
                    n.sort();
                    s.root().header.version == 2 && s.root().keys(role).keys == vec![pf::key(new)] && n == vec!["tool 1.0.0", "tool 2.0.0"]
                }),
                &format!("lost-key references ({}): the {} client is accepted at root 2 after the rotation", what, label),
            );
        }
        pf::remove_tree(&top, "repo");
    }
}

/// Review round 4 (the maintainer's P2): a release whose metadata expires after
/// its publication started. A lost-key rotation (the old key does not sign) is
/// stopped at a checkpoint, its documents expire, and the publisher resumes with
/// `repo sign`. Stopped at `pending-written`, `targets-written` or
/// `snapshot-written` clients read nothing of it: it is still given up (owners'
/// answer 13), the old release stays usable, and the message names every
/// versioned file the release already wrote, so that removing `pending` and
/// those files and running the command again works the first time. Stopped at
/// `timestamp-written` (the live repository.json already needs the new root) or
/// at `root-written`, the signed files are put in place as they are and the
/// publisher is told to renew: clients then see an expired repository rather than
/// a broken one, and after the renewal an existing and a fresh client are
/// accepted. One seamless rotation (the old key signs too) for comparison, and a
/// root rotation, whose release is the root file alone, stopped at `root-written`.
fn expired_after_publication(c: &mut Checks) {
    let mut cases: Vec<(Role, usize, usize, bool, &str)> = Vec::new();
    for (role, lost, new) in [(Role::Targets, 5, 9), (Role::Snapshot, 4, 10), (Role::Timestamp, 3, 11)] {
        for stop in ["pending-written", "targets-written", "snapshot-written", "timestamp-written", "root-written"] {
            if (stop == "targets-written" && role != Role::Targets) || (stop == "snapshot-written" && role == Role::Timestamp) {
                continue;
            }
            cases.push((role, lost, new, true, stop));
        }
    }
    cases.push((Role::Snapshot, 4, 10, false, "timestamp-written"));
    // A root rotation always needs the old root key (TUF): "seamless".
    cases.push((Role::Root, 0, 12, false, "root-written"));
    for (role, lost, new, lost_key, stop) in cases {
        let what = format!("{} {} rotation stopped at {}", role.name(), if lost_key { "lost-key" } else { "seamless" }, stop);
        let Some((top, path)) = pf::scratch(&format!("publish-expired-{}-{}-{}", role.name(), lost_key, stop)) else {
            c.check(false, "expired after publication: scratch directory");
            return;
        };
        let dir = format!("{}/repo", path);
        let now = T + 60;
        let keys = Keys::single();
        let Ok(created) = pf::create(&dir, &keys, &[0, 3, 4, 5], now) else {
            c.check(false, "expired after publication: create");
            return;
        };
        let anchor = created.root_sha256;
        let first = pf::publish(&dir, &anchor, &[pf::archive("tool", "1.0.0", "")], &[Role::Targets, Role::Snapshot, Role::Timestamp], &[5, 4, 3], now + 1);
        let Ok((existing, _)) = pf::client(&dir, &anchor, None, now + 1) else {
            c.check(false, "expired after publication: client");
            return;
        };
        let roles = publish::closure(&[Role::Root, role]);
        // The keys after the rotation; a seamless rotation is also signed by the old key.
        let mut current = if role == Role::Root { vec![new] } else { vec![0, new] };
        current.extend(roles.iter().filter(|r| **r != Role::Root && **r != role).map(|r| keys.of(*r)[0]));
        let mut seeds = current.clone();
        if !lost_key {
            seeds.push(lost);
        }
        pf::arm_at(stop);
        let stopped = pf::rotate_until(&dir, &anchor, pf::Change { role, old: lost, new }, &roles, &seeds, now + 3, now + 100);
        pf::arm(0);
        c.check(
            first.is_ok_and(|r| r.committed) && stopped.is_err() && top.dir("repo/pending").is_ok(),
            &format!("expired after publication ({}): the rotation stopped with its release pending", what),
        );
        let signed_root = top.read("repo/pending/root.json", 1 << 20, false).ok();
        let (existing, moment) = pf::client_persisting(&dir, &anchor, Some(&existing), now + 4);
        let in_moment = if stop == "timestamp-written" && lost_key { Err(MetaError::Signature(role)) } else { Ok(()) };
        c.check(moment == in_moment, &format!("expired after publication ({}): what a client sees before expiry", what));
        let late = now + 200;
        let resumed = pf::sign(&dir, &anchor, &[], &[], late);
        if matches!(stop, "pending-written" | "targets-written" | "snapshot-written") {
            // Untouched: given up as before (owners' answer 13). The versioned
            // files it wrote (version 3: the publish made version 2) are named.
            let mut leftovers = Vec::new();
            if stop != "pending-written" && role == Role::Targets {
                leftovers.push("metadata/targets/3.json");
            }
            if stop == "snapshot-written" {
                leftovers.push("metadata/snapshot/3.json");
            }
            c.check(
                matches!(&resumed, Err(Error::Repo("expired", m)) if m.contains("remove") && m.contains("pending")),
                &format!("expired after publication ({}): an untouched expired release is still given up", what),
            );
            c.check(
                matches!(&resumed, Err(Error::Repo(_, m)) if leftovers.iter().all(|f| m.contains(&format!("{}/{}", dir, f)))),
                &format!("expired after publication ({}): the message names the versioned files the release wrote", what),
            );
            let repo = top.dir("repo").unwrap();
            for f in &leftovers {
                let _ = repo.unlink(f);
            }
            c.check(
                top.dir("repo/pending").is_ok() && top.read("repo/metadata/root/2.json", 1 << 20, false).is_err(),
                &format!("expired after publication ({}): nothing of it is put in place", what),
            );
            c.check(
                pf::client(&dir, &anchor, existing.as_ref(), late).is_ok() && pf::client(&dir, &anchor, None, late).is_ok(),
                &format!("expired after publication ({}): clients still see the previous release", what),
            );
            pf::remove_tree(&repo, "pending");
            c.check(
                pf::rotate(&dir, &anchor, pf::Change { role, old: lost, new }, &roles, &seeds, late + 1).is_ok_and(|r| r.committed && r.root_version == 2),
                &format!("expired after publication ({}): after doing what the message says the rotation is made again", what),
            );
            pf::remove_tree(&top, "repo");
            continue;
        }
        c.check(
            matches!(&resumed, Err(Error::Repo("expired", m)) if !m.contains("remove") && m.contains("put in place") && m.contains("spam repo sign")),
            &format!("expired after publication ({}): resuming puts the signed release in place and asks for a renewal", what),
        );
        c.check(
            top.dir("repo/pending").is_err() && signed_root.is_some() && top.read("repo/metadata/root/2.json", 1 << 20, false).ok() == signed_root,
            &format!("expired after publication ({}): root 2 is the signed pending root and pending/ is retired", what),
        );
        let (existing, seen) = pf::client_persisting(&dir, &anchor, existing.as_ref(), late);
        let (_, fresh) = pf::client_persisting(&dir, &anchor, None, late);
        c.check(
            matches!(seen, Err(MetaError::Expired(_))) && matches!(fresh, Err(MetaError::Expired(_))),
            &format!("expired after publication ({}): clients then see an expired repository, not a broken one", what),
        );
        let renewed = pf::sign(&dir, &anchor, &roles, &current, late + 1);
        c.check(
            renewed.is_ok_and(|r| r.committed && r.root_version == 3),
            &format!("expired after publication ({}): the renewal with the new key commits root 3", what),
        );
        for (label, state) in [("existing", existing.as_ref()), ("fresh", None)] {
            c.check(
                pf::client(&dir, &anchor, state, late + 1).is_ok_and(|(s, n)| s.root().header.version == 3 && s.root().keys(role).keys == vec![pf::key(new)] && names(&n) == vec!["tool 1.0.0"]),
                &format!("expired after publication ({}): the {} client is accepted after the renewal", what, label),
            );
        }
        pf::remove_tree(&top, "repo");
    }
}

/// Review round 4 follow-up: the renewal an expired, published release asks for
/// must finish. Targets and snapshot expire while a lost-key timestamp rotation
/// waits, stopped at `timestamp-written`; resumed after their expiry, the release
/// is put in place and the message names roles and keys. Running exactly that
/// (the `--expires` roles and the keys whose public keys it lists) commits, and a
/// fresh client is accepted.
fn expired_base_renewal(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("publish-expired-base") else {
        c.check(false, "expired base renewal: scratch directory");
        return;
    };
    let dir = format!("{}/repo", path);
    let now = T + 60;
    let Ok(created) = pf::create(&dir, &Keys::single(), &[0, 3, 4, 5], now) else {
        c.check(false, "expired base renewal: create");
        return;
    };
    let anchor = created.root_sha256;
    let mut dates = pf::expires(&[Role::Targets, Role::Snapshot], now + 100);
    dates.insert(Role::Timestamp, FAR);
    let published = pf::publish_dated(&dir, &anchor, &[pf::archive("tool", "1.0.0", "")], &dates, &[5, 4, 3], now + 1);
    let roles = publish::closure(&[Role::Root, Role::Timestamp]);
    pf::arm_at("timestamp-written");
    let stopped = pf::rotate(&dir, &anchor, pf::Change { role: Role::Timestamp, old: 3, new: 11 }, &roles, &[0, 11], now + 3);
    pf::arm(0);
    c.check(published.is_ok_and(|r| r.committed) && stopped.is_err(), "expired base renewal: the rotation stopped at timestamp-written");
    let late = now + 200;
    let resumed = pf::sign(&dir, &anchor, &[], &[], late);
    let message = match &resumed {
        Err(Error::Repo("expired", m)) => m.clone(),
        _ => String::new(),
    };
    let suggested: Vec<Role> = ORDER.into_iter().filter(|r| message.contains(&format!("--expires {}=DATE", r.name()))).collect();
    let keys: Vec<usize> = (0..13).filter(|&i| message.contains(&spam::repo_metadata::hex(&pf::key(i)))).collect();
    c.check(
        suggested == vec![Role::Targets, Role::Snapshot, Role::Timestamp] && keys == vec![4, 5, 11],
        "expired base renewal: the message asks for targets, snapshot and timestamp and names their keys",
    );
    c.check(
        pf::sign(&dir, &anchor, &suggested, &keys, late + 1).is_ok_and(|r| r.committed),
        "expired base renewal: running exactly the suggested renewal commits",
    );
    c.check(
        pf::client(&dir, &anchor, None, late + 1).is_ok_and(|(s, n)| s.root().header.version == 2 && names(&n) == vec!["tool 1.0.0"]),
        "expired base renewal: a fresh client is accepted",
    );
    pf::remove_tree(&top, "repo");
}

/// Review round 4 (the maintainer's P3): a repository whose targets, snapshot or
/// timestamp version is the largest `u64`. A renewal that does not advance that
/// role works; an operation that must advance it fails with `invalid`, changing
/// nothing, instead of ending the process on an overflow.
fn exhausted_versions(c: &mut Checks) {
    use spam::repo_metadata::{Header, MetaRef, Snapshot, Targets, Timestamp};
    for exhausted in [Role::Targets, Role::Snapshot, Role::Timestamp] {
        let what = exhausted.name();
        let Some((top, path)) = pf::scratch(&format!("publish-exhausted-{}", what)) else {
            c.check(false, "exhausted versions: scratch directory");
            return;
        };
        let dir = format!("{}/repo", path);
        let now = T + 60;
        let Ok(created) = pf::create(&dir, &Keys::single(), &[0, 3, 4, 5], now) else {
            c.check(false, "exhausted versions: create");
            return;
        };
        let anchor = created.root_sha256;
        let version = |r: Role, normal: u64| if r == exhausted { u64::MAX } else { normal };
        let header = |v: u64| Header { repository: pf::NAME.to_string(), version: v, issued: now + 1, expires: FAR };
        let (tg, sn) = (version(Role::Targets, 2), version(Role::Snapshot, 2));
        let targets = super::repo_fixture::sign(&Targets { header: header(tg), packages: Vec::new(), recipes: Vec::new(), unread: Vec::new(), removed: Vec::new() }, &[5]);
        let snapshot = super::repo_fixture::sign(&Snapshot { header: header(sn), targets: MetaRef::describe(tg, &targets) }, &[4]);
        let timestamp = super::repo_fixture::sign(&Timestamp { header: header(version(Role::Timestamp, 2)), snapshot: MetaRef::describe(sn, &snapshot) }, &[3]);
        let repo = top.dir("repo").unwrap();
        repo.dir("metadata/targets").unwrap().write_new_mode(&format!("{}.json", tg), &targets, 0o644).unwrap();
        repo.dir("metadata/snapshot").unwrap().write_new_mode(&format!("{}.json", sn), &snapshot, 0o644).unwrap();
        repo.unlink("repository.json").unwrap();
        repo.write_new_mode("repository.json", &timestamp, 0o644).unwrap();
        c.check(pf::client(&dir, &anchor, None, now + 1).is_ok(), &format!("exhausted versions ({}): a client accepts the repository", what));
        for (renew, seeds) in [(Role::Timestamp, vec![3]), (Role::Snapshot, vec![4, 3]), (Role::Targets, vec![5, 4, 3])] {
            let roles = publish::closure(&[renew]);
            let before = repo.read("repository.json", 1 << 16, false).ok();
            let result = pf::sign(&dir, &anchor, &roles, &seeds, now + 2);
            if roles.contains(&exhausted) {
                c.check(
                    matches!(&result, Err(Error::Repo("invalid", m)) if m.contains(exhausted.name()) && m.contains("version")),
                    &format!("exhausted versions ({}): renewing {} is refused as exhausted", what, renew.name()),
                );
                c.check(
                    top.dir("repo/pending").is_err() && repo.read("repository.json", 1 << 16, false).ok() == before,
                    &format!("exhausted versions ({}): the refused renewal of {} changed nothing", what, renew.name()),
                );
            } else {
                c.check(result.is_ok_and(|r| r.committed), &format!("exhausted versions ({}): renewing {} works", what, renew.name()));
            }
        }
        let published = pf::publish(&dir, &anchor, &[pf::archive("tool", "1.0.0", "")], &[Role::Targets, Role::Snapshot, Role::Timestamp], &[5, 4, 3], now + 3);
        c.check(
            matches!(&published, Err(Error::Repo("invalid", m)) if m.contains(exhausted.name())) && top.dir("repo/pending").is_err(),
            &format!("exhausted versions ({}): publishing is refused as exhausted, nothing pending", what),
        );
        pf::remove_tree(&top, "repo");
    }
}

/// The owners' answers kept as built (2026-12-07), each pinned here or in the
/// host suite: one key per role, giving up a pending release by removing
/// `pending`, versions always +1, and the seed container's fixed capacity.
fn answered(c: &mut Checks) {
    let Some((top, path)) = pf::scratch("publish-answered") else {
        c.check(false, "answered: scratch directory");
        return;
    };
    let dir = format!("{}/repo", path);
    let now = T + 60;
    let mut shared = Keys::single();
    shared.timestamp = vec![4];
    c.check(
        matches!(pf::create(&dir, &shared, &[0, 4, 5], now), Err(Error::Repo("invalid", m)) if m.contains("several roles")),
        "answered: create refuses one key in two roles",
    );
    pf::remove_tree(&top, "repo");
    let mut keys = Keys::single();
    keys.targets = vec![5, 6];
    keys.thresholds[3] = 2;
    let Ok(created) = pf::create(&dir, &keys, &[0, 3, 4, 5, 6], now) else {
        c.check(false, "answered: create");
        return;
    };
    let anchor = created.root_sha256;
    c.check(created.status.iter().all(|s| s.version == 1), "answered: create writes version 1 of every role");
    let waiting = pf::publish(&dir, &anchor, &[pf::archive("gone", "1.0.0", "")], &[Role::Targets], &[5], now + 1);
    c.check(waiting.is_ok_and(|r| !r.committed), "answered: a half-signed release waits in pending/");
    pf::remove_tree(&top.dir("repo").unwrap(), "pending");
    let next = pf::publish(&dir, &anchor, &[pf::archive("kept", "1.0.0", "")], &[Role::Targets, Role::Snapshot, Role::Timestamp], &[5, 6, 4, 3], now + 2);
    c.check(
        next.as_ref().is_ok_and(|r| r.committed && r.status.iter().all(|s| s.version == 2)),
        "answered: after removing pending/ by hand the next release works, each version the previous plus one",
    );
    c.check(pf::client(&dir, &anchor, None, now + 2).is_ok_and(|(_, n)| names(&n) == vec!["kept 1.0.0"]), "answered: the given-up release never reached clients");
    let mut seeds = keyfile::Seeds::with_capacity(2);
    let capacity = seeds.capacity();
    let ok = seeds.push(pf::seed(1)).is_ok() && seeds.push(pf::seed(2)).is_ok();
    c.check(ok && seeds.capacity() == capacity && seeds.len() == 2, "answered: the seed container keeps its capacity while seeds are added");
    c.check(capacity > 2 || seeds.push(pf::seed(3)).is_err(), "answered: a seed beyond the capacity is refused, never reallocated");
    c.check(seeds.capacity() == capacity, "answered: the capacity never changed");
    pf::remove_tree(&top, "repo");
}
