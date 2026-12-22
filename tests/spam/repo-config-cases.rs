//! Stage 8 #9 part 2 (D-114): the repository list format, result codes,
//! repository URLs, candidate discovery over several repositories, and the
//! on-disk list, trusted-state and cache files.
use super::repo_fixture::{self as fx, Keys, DAY, NAME, NOW, T0};
use super::Checks;
use alloc::{
    format,
    rc::Rc,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use sloptls::TrustAnchors;
use spam::{
    cache::{Cache, Lookup},
    fs::{self, Error as FsError, Fd, Policy},
    json::{self, Json},
    package,
    repo_cli::{self, CaFile},
    repo_config::{self, Entry, List, Refused, Retained},
    repo_install::{self, Stop},
    repo_metadata::{Document, Error, Header, Role, Target, Targets},
    repo_trust,
    repos::Repos,
    repository::{FetchError, LocalDirectory, Net, Source},
    resolver::Package,
    scope::{self, Kind, Target as ScopeTarget},
    version::Version,
};

pub(super) fn run(c: &mut Checks) {
    locations(c);
    digests(c);
    codes(c);
    lists(c);
    discovery(c);
    files(c);
    cleanup_after_commit(c);
}

fn locations(c: &mut Checks) {
    c.check(repo_config::location("/srv/repo") == Ok("/srv/repo".to_string()), "repo list: an absolute directory is accepted");
    c.check(repo_config::location("//srv//repo/") == Ok("/srv/repo".to_string()), "repo list: a directory is normalised");
    c.check(repo_config::location("/") == Ok("/".to_string()), "repo list: the root directory is a path");
    // Stage 8 #10 part 2 (D-118): http:// is accepted; Stage 8 #13 part 6
    // (D-120): https:// too (in any letter case, never taken as a path), with
    // --ca required by the command line.
    c.check(
        repo_config::location("http://example.org/repo") == Ok("http://example.org/repo".to_string()),
        "repo list: http:// is accepted (D-118)",
    );
    for (url, what) in [("https://example.org/repo", "https://"), ("HTTPS://example.org/repo", "HTTPS://")] {
        c.check(
            repo_config::location(url).as_deref() == Ok("https://example.org/repo"),
            &format!("repo list: {} is an https:// repository URL (D-120), not taken as a path", what),
        );
    }
    for (url, what) in [
        ("ftp://host/x", "another scheme"),
        ("file:///srv/repo", "a file:// URL"),
        ("srv/repo", "a relative path"),
        ("./repo", "a dot-relative path"),
        ("", "an empty URL"),
        ("/srv/../etc", "a .. component"),
        ("/srv/./repo", "a . component"),
        ("/srv/re\npo", "a control character"),
    ] {
        c.check(
            matches!(repo_config::location(url), Err(Refused::Invalid(_))),
            &format!("repo list: {} is refused", what),
        );
    }
    let longest = format!("/{}", "a".repeat(repo_config::MAX_URL - 1));
    c.check(repo_config::location(&longest).is_ok(), "repo list: a 4,095-byte path is accepted");
    c.check(
        repo_config::location(&format!("{}a", longest)).is_err(),
        "repo list: a 4,096-byte path is refused",
    );
}

fn digests(c: &mut Checks) {
    let hex = "0123456789abcdef".repeat(4);
    c.check(repo_config::digest(&hex).is_some(), "repo list: 64 lowercase hex digits are a digest");
    c.check(repo_config::digest(&hex.to_uppercase()).is_none(), "repo list: an uppercase digest is refused");
    c.check(repo_config::digest(&hex[1..]).is_none(), "repo list: a 63-digit digest is refused");
    c.check(repo_config::digest(&format!("{}0", hex)).is_none(), "repo list: a 65-digit digest is refused");
    c.check(repo_config::digest(&"g".repeat(64)).is_none(), "repo list: a non-hex digest is refused");
    c.check(repo_config::valid_state("s-0123456789abcdef0123456789abcdef"), "repo list: a state name");
    for bad in ["s-0123456789ABCDEF0123456789abcdef", "s-0123", "x-0123456789abcdef0123456789abcdef", "s-0123456789abcdef0123456789abcdef0", "../s-0123456789abcdef0123456789abc"] {
        c.check(!repo_config::valid_state(bad), &format!("repo list: state name {:?} is refused", bad));
    }
}

/// Every error an update can return, and the other codes.
fn every_error() -> Vec<Error> {
    let roles = [Role::Root, Role::Timestamp, Role::Snapshot, Role::Targets];
    let fetches = [
        FetchError::NotFound,
        FetchError::TooLarge,
        FetchError::Refused,
        FetchError::Io(5),
        FetchError::Io(4095),
        // D-118: HTTP transports.
        FetchError::Mismatch,
        FetchError::Network(Net::Resolve),
        FetchError::Network(Net::Connect),
        FetchError::Network(Net::Connection),
        FetchError::Network(Net::Timeout),
        FetchError::Network(Net::Status(404)),
        FetchError::Network(Net::Status(100)),
        FetchError::Network(Net::Status(999)),
        FetchError::Network(Net::Protocol),
        FetchError::Network(Net::Redirect),
        FetchError::Network(Net::RedirectOrigin),
        FetchError::Network(Net::Https),
    ];
    let mut all = vec![
        Error::TargetKind,
        Error::RootRotation,
        Error::Anchor,
        Error::RepositoryName,
        Error::Clock,
        Error::TooManyRoots,
        Error::State,
        Error::NoMetadata,
        Error::PackageLength,
        Error::PackageDigest,
        Error::PackageKey,
        Error::PackageMismatch,
        Error::Location,
    ];
    for r in roles {
        all.extend([
            Error::Malformed(r),
            Error::Signature(r),
            Error::Repository(r),
            Error::Version(r),
            Error::Rollback(r),
            Error::Binding(r),
            Error::Expired(r),
            Error::Missing(r),
        ]);
        for f in fetches {
            all.push(Error::Transport(r, f));
        }
    }
    for f in fetches {
        all.push(Error::PackageTransport(f));
    }
    all
}

fn codes(c: &mut Checks) {
    let all = every_error();
    let mut seen: Vec<String> = Vec::new();
    for e in &all {
        let code = repo_config::code(*e);
        c.check(repo_config::parse_code(&code) == Some(*e), &format!("repo list: result code {} reads back", code));
        c.check(!seen.contains(&code), &format!("repo list: result code {} is unique", code));
        c.check(!repo_config::describe(*e).is_empty(), &format!("repo list: {} has a message", code));
        seen.push(code);
    }
    let state = repo_config::describe(Error::State);
    c.check(
        state.contains("spam repo list")
            && state.contains("--ca FILE for an https:// repository")
            && state.contains("rollback protection"),
        "repo list: state recovery advice names --ca FILE for an https:// repository",
    );
    c.check(
        repo_config::parse_code(&repo_config::code(Error::Package(package::Error::Signature))).is_none(),
        "repo list: the detail-less package code is not a stored result",
    );
    for bad in ["", "ok", "expired", "expired:", "expired:root:x", "expired:Root", "transport:root", "transport:root:io-", "transport:root:io-0", "transport:root:io-05", "transport:root:io-99999", "transport:nothing:refused", "signature:package", "nonsense", "transport:root:net-status-", "transport:root:net-status-0404", "transport:root:net-status-099", "transport:root:net-status-1000", "transport:root:net-status-40x", "transport:root:net-bogus", "transport:root:Mismatch", "package-transport:net-"] {
        c.check(repo_config::parse_code(bad).is_none(), &format!("repo list: result code {:?} is refused", bad));
    }
}

fn entry(name: &str, state: u8) -> Entry {
    Entry {
        name: name.to_string(),
        url: format!("/srv/{}", name),
        mirrors: Vec::new(),
        ca: None,
        root_sha256: [state; 32],
        state: format!("s-{:032x}", state),
        state_sha256: [state ^ 0x5a; 32],
        checked: T0,
        result: repo_config::OK.to_string(),
    }
}

/// The list text after editing its first entry (or the whole document).
fn edited(list: &List, f: impl FnOnce(&mut Json)) -> Vec<u8> {
    let mut value = json::parse(&list.encode().unwrap()).unwrap();
    f(&mut value);
    json::to_string(&value).into_bytes()
}

fn first(value: &mut Json) -> &mut alloc::collections::BTreeMap<String, Json> {
    match value {
        Json::Object(top) => match top.get_mut("repositories") {
            Some(Json::Array(list)) => match list.first_mut() {
                Some(Json::Object(e)) => e,
                _ => panic!("fixture list"),
            },
            _ => panic!("fixture list"),
        },
        _ => panic!("fixture list"),
    }
}

fn lists(c: &mut Checks) {
    let empty = List::default();
    let bytes = empty.encode().unwrap();
    c.check(bytes == b"{\"format\":2,\"repositories\":[],\"retained\":[]}\n", "repo list: the empty list text");
    c.check(List::parse(b"{\"format\":1,\"repositories\":[]}\n") == Ok(List::default()), "repo list: a format 1 list still reads");
    c.check(List::parse(b"{\"format\":2,\"repositories\":[]}\n").is_err(), "repo list: format 2 requires retained");
    c.check(List::parse(b"{\"format\":1,\"repositories\":[],\"retained\":[]}\n").is_err(), "repo list: format 1 has no retained");
    c.check(List::parse(b"{\"format\":4,\"repositories\":[],\"retained\":[]}\n").is_err(), "repo list: an unknown format is refused");
    c.check(
        List::parse(b"{\"format\":3,\"repositories\":[],\"retained\":[]}\n") == Err("unsupported repository list format"),
        "repo list: there is no format 3 (owners' answer 175.b): refused like any unknown number",
    );
    let gone = |name: &str, root: u8, state: u8| Retained {
        name: name.to_string(),
        root_sha256: [root; 32],
        state: format!("s-{:032x}", 1000 + state as u32),
        state_sha256: [state; 32],
    };
    let kept = List { entries: vec![entry("main", 1)], retained: vec![gone("old", 3, 1), gone("old", 4, 2)] };
    c.check(kept.encode().ok().and_then(|b| List::parse(&b).ok()) == Some(kept.clone()), "repo list: retained states read back");
    for (label, list) in [
        ("the same name and root retained twice", List { entries: Vec::new(), retained: vec![gone("old", 3, 1), gone("old", 3, 2)] }),
        ("a retained state of a configured name and root", List { entries: vec![entry("main", 1)], retained: vec![Retained { root_sha256: entry("main", 1).root_sha256, ..gone("main", 0, 3) }] }),
        ("a retained state file also configured", List { entries: vec![entry("main", 1)], retained: vec![Retained { state: entry("main", 1).state, ..gone("old", 3, 1) }] }),
        ("17 retained states", List { entries: Vec::new(), retained: (0..17).map(|i| gone(&format!("r{}", i), 1, i as u8)).collect() }),
    ] {
        c.check(list.encode().is_err(), &format!("repo list: refused: {}", label));
    }
    c.check(List::parse(&bytes) == Ok(empty), "repo list: the empty list reads back");
    let mut list = List { entries: vec![entry("main", 1), entry("extra", 2)], retained: Vec::new() };
    list.entries[1].result = repo_config::code(Error::Expired(Role::Timestamp));
    let bytes = list.encode().unwrap();
    c.check(List::parse(&bytes).as_ref() == Ok(&list), "repo list: two entries read back in order");
    c.check(list.encode().unwrap() == bytes, "repo list: deterministic encoding");
    c.check(list.find("extra") == Some(1) && list.find("other").is_none(), "repo list: find by name");
    let full = List { entries: (0..16).map(|i| entry(&format!("r{}", i), i as u8)).collect(), retained: Vec::new() };
    c.check(List::parse(&full.encode().unwrap()) == Ok(full.clone()), "repo list: 16 repositories are accepted");
    let mut over = full.clone();
    over.entries.push(entry("r16", 16));
    c.check(over.encode().is_err(), "repo list: 17 repositories are not written");
    let mut text = full.encode().unwrap();
    let extra = json::to_string(&json::parse(&List { entries: vec![entry("r16", 16)], retained: Vec::new() }.encode().unwrap()).unwrap().get("repositories").unwrap().as_array().unwrap()[0]);
    let at = text.len() - 3;
    text.splice(at..at, format!(",{}", extra).into_bytes());
    c.check(List::parse(&text).is_err(), "repo list: 17 repositories are refused when read");
    let mut duplicate = list.clone();
    duplicate.entries[1].name = "main".to_string();
    c.check(duplicate.encode().is_err(), "repo list: a duplicate name is refused");
    let mut shared = list.clone();
    shared.entries[1].state = shared.entries[0].state.clone();
    c.check(shared.encode().is_err(), "repo list: two repositories naming one state file are refused");
    let s = |t: &str| Json::String(t.to_string());
    let cases: Vec<(&str, Option<Json>)> = vec![
        ("name", Some(s("-bad"))),
        ("name", Some(s(""))),
        ("name", Some(Json::from_u64(1))),
        ("name", None),
        ("url", Some(s("relative/dir"))),
        ("url", Some(s("/srv//main"))),
        ("url", Some(s("/srv/main/"))),
        ("url", None),
        ("root_sha256", Some(s(&"A".repeat(64)))),
        ("root_sha256", Some(s("00"))),
        ("root_sha256", None),
        ("state", Some(s("s-x"))),
        ("state", Some(s("../s-0123456789abcdef0123456789abcdef"))),
        ("state", None),
        ("checked", Some(s("1"))),
        ("checked", Some(Json::from_i64(-1))),
        ("checked", None),
        ("result", Some(s("unknown-code"))),
        ("result", Some(s(""))),
        ("result", Some(Json::Null)),
        ("result", None),
        ("extra", Some(s("x"))),
    ];
    for (field, value) in cases {
        let what = format!("repo list: field {} = {:?} is refused", field, value);
        let text = edited(&list, |v| {
            let e = first(v);
            match value {
                Some(value) => {
                    e.insert(field.to_string(), value);
                }
                None => {
                    e.remove(field);
                }
            }
        });
        c.check(List::parse(&text).is_err(), &what);
    }
    // An http:// URL in a list written without mirrors and ca (#124's format 2)
    // is refused: that version wrote local directories only (175.b).
    let older_http = edited(&list, |v| {
        if let Json::Object(top) = v {
            if let Some(Json::Array(items)) = top.get_mut("repositories") {
                for item in items.iter_mut() {
                    if let Json::Object(e) = item {
                        e.remove("mirrors");
                        e.remove("ca");
                    }
                }
            }
        }
        first(v).insert("url".to_string(), s("http://example.org/r"));
    });
    c.check(List::parse(&older_http).is_err(), "repo list: an http:// URL in an entry without mirrors and ca is refused");
    for (what, text) in [
        // Format 2 (retained states, #124) and 3 (HTTP repositories, D-118) exist;
        // 4 does not.
        ("format 4", br#"{"format":4,"repositories":[],"retained":[]}"#.to_vec()),
        ("a string format", br#"{"format":"1","repositories":[]}"#.to_vec()),
        ("a missing format", br#"{"repositories":[]}"#.to_vec()),
        ("an unknown top-level field", br#"{"format":1,"repositories":[],"x":1}"#.to_vec()),
        ("a non-array list", br#"{"format":1,"repositories":{}}"#.to_vec()),
        ("an array", b"[]".to_vec()),
        ("a truncated file", bytes[..bytes.len() / 2].to_vec()),
        ("trailing data", [bytes.clone(), b"x".to_vec()].concat()),
        ("an empty file", Vec::new()),
    ] {
        c.check(List::parse(&text).is_err(), &format!("repo list: {} is refused", what));
    }
    let mut big = b"{\"format\":1,\"repositories\":[]}".to_vec();
    big.resize(repo_config::MAX_LIST + 1, b' ');
    c.check(List::parse(&big).is_err(), "repo list: a file above 64 KiB is refused");
    let mut fits = b"{\"format\":1,\"repositories\":[]}".to_vec();
    fits.resize(repo_config::MAX_LIST, b' ');
    c.check(List::parse(&fits).is_ok(), "repo list: a 64 KiB file is read");
}

fn target(name: &str, version: &str, arch: &[&str], runtime: &[&str]) -> Target {
    Target {
        name: name.to_string(),
        version: version.to_string(),
        description: format!("{} package", name),
        architecture: arch.iter().map(|s| s.to_string()).collect(),
        url: format!("packages/{}-{}.slpkg", name, version),
        length: 100,
        sha256: [1; 32],
        keys: vec![[2; 32]],
        runtime: runtime.iter().map(|s| s.to_string()).collect(),
        build: Vec::new(),
        optional: Vec::new(),
        provides: Vec::new(),
        conflicts: Vec::new(),
    }
}

fn targets(packages: Vec<Target>) -> Targets {
    Targets {
        header: Header {
            repository: NAME.to_string(),
            version: 1,
            issued: T0,
            expires: T0 + DAY,
        },
        packages,
        recipes: Vec::new(),
        unread: Vec::new(),
        removed: Vec::new(),
    }
}

fn found(offers: &Result<repo_install::Found, Stop>) -> Vec<(usize, String)> {
    match offers {
        Ok(f) => f.offers.iter().map(|o| (o.repository, format!("{}@{}", o.target.name, o.target.version))).collect(),
        Err(_) => Vec::new(),
    }
}

fn pairs(list: &[(usize, &str)]) -> Vec<(usize, String)> {
    list.iter().map(|(i, s)| (*i, s.to_string())).collect()
}

fn installed(name: &str, version: &str) -> Package {
    Package::from_lists::<&str>(name, Version::parse(version).unwrap(), [&[], &[], &[], &[], &[]], false).unwrap()
}

/// The install's repository planning as `install::run` does it: the requested
/// name's entries, the newest one chosen (every fixture version here is a
/// release), then discovery from that version (PR #124 finding P2). The chosen
/// entry comes first in the result.
fn discover<'a>(
    sources: &[Source<'a>],
    name: &str,
    architecture: &str,
    installed: &[Package],
    optional: bool,
) -> Result<repo_install::Found<'a>, Stop> {
    let offers = repo_install::requested(sources, name, architecture)?;
    let considered = installed.len() + offers.len();
    if considered > spam::resolver::MAX_CANDIDATES {
        return Err(Stop::Limit);
    }
    let Some(root) = offers.first().cloned() else {
        return Ok(repo_install::Found { offers: Vec::new(), claimed: Default::default(), prereleases: Default::default() });
    };
    let package = repo_install::package(root.target, optional).map_err(|_| Stop::Requirement(name.to_string()))?;
    let mut found = repo_install::discover(sources, &package, architecture, installed, optional, considered)?;
    found.offers.insert(0, root);
    Ok(found)
}

fn discovery(c: &mut Checks) {
    let x86 = "x86_64";
    let one = targets(vec![
        target("app", "1.0.0", &["x86_64"], &["lib@>=1.0.0"]),
        target("app", "2.0.0", &["x86_64"], &["lib@>=2.0.0"]),
        target("lib", "1.0.0", &["any"], &["leaf"]),
        target("lib", "2.0.0", &["any"], &["leaf"]),
        target("leaf", "1.0.0", &["x86_64"], &[]),
        target("armonly", "1.0.0", &["aarch64"], &[]),
    ]);
    let two = targets(vec![
        target("app", "9.0.0", &["x86_64"], &[]),
        target("armonly", "2.0.0", &["x86_64"], &[]),
        target("solo", "1.0.0", &["x86_64"], &["missing-cap"]),
    ]);
    let sources = [Source::Verified(&one), Source::Verified(&two)];
    let offers = discover(&sources, "app", x86, &[], false);
    c.check(
        found(&offers) == pairs(&[(0, "app@2.0.0"), (0, "lib@2.0.0"), (0, "leaf@1.0.0")]),
        "repo install: the first repository with the name wins entirely, dependencies follow recursively, only versions a requirement admits",
    );
    let offers = discover(&sources, "armonly", x86, &[], false);
    c.check(
        found(&offers) == pairs(&[(1, "armonly@2.0.0")]),
        "repo install: a repository with the name only for another architecture is skipped",
    );
    let offers = discover(&sources, "nothing", x86, &[], false);
    c.check(offers.as_ref().map(|f| f.offers.len()).ok() == Some(0), "repo install: a name no repository has gives no offer");
    let offers = discover(&sources, "solo", x86, &[], false);
    c.check(found(&offers) == pairs(&[(1, "solo@1.0.0")]), "repo install: a requirement no repository has is left to the resolver");
    let offers = discover(&sources, "app", x86, &[installed("lib", "2.5.0")], false);
    c.check(
        found(&offers) == pairs(&[(0, "app@2.0.0")]),
        "repo install: a requirement an installed package satisfies is not looked up",
    );
    let offers = discover(&sources, "app", x86, &[installed("lib", "1.0.0")], false);
    c.check(
        found(&offers).len() == 3,
        "repo install: an installed version that does not satisfy a requirement does not stop the lookup",
    );
    // Review of PR #124, item 1: an installed package that only provides a name
    // does not stop its lookup, and every name a repository lists is claimed.
    let mut provider = installed("libfoo", "9.0.0");
    provider.provides.push(spam::resolver::Capability {
        name: "lib".to_string(),
        version: Version::parse("9.0.0").unwrap(),
    });
    let offers = discover(&sources, "app", x86, &[provider], false);
    c.check(
        found(&offers).len() == 3,
        "repo install: an installed provider of a name does not stop that name's lookup",
    );
    c.check(
        offers.as_ref().map(|f| f.claimed.iter().cloned().collect::<Vec<_>>()).ok()
            == Some(vec!["app".to_string(), "leaf".to_string(), "lib".to_string()]),
        "repo install: every name found in a repository is claimed",
    );
    let wide = targets((0..511).map(|i| target("wide", &format!("1.0.{}", i), &["x86_64"], &[])).collect());
    let bounded = discover(
        &[Source::Verified(&wide)],
        "wide",
        x86,
        &[installed("wide", "0.9.0"), installed("other", "1.0.0")],
        false,
    );
    c.check(bounded.err() == Some(Stop::Limit), "repo install: installed versions count toward the 512-candidate bound");
    // D-091 decision 11 through discovery: an unavailable earlier repository.
    let listed = Source::Unavailable { reason: Error::Expired(Role::Targets), last: Some(&two) };
    let blocked = discover(&[listed, Source::Verified(&one)], "app", x86, &[], false);
    c.check(
        blocked.err() == Some(Stop::Unavailable(0, Error::Expired(Role::Targets), "app".to_string())),
        "repo install: an expired earlier repository that listed the name stops the install",
    );
    let dependency = discover(
        &[Source::Verified(&one), Source::Unavailable { reason: Error::Signature(Role::Timestamp), last: Some(&one) }],
        "solo",
        x86,
        &[],
        false,
    );
    c.check(found(&dependency).is_empty() && dependency.is_ok(), "repo install: an unavailable repository whose last metadata did not list the name does not block it");
    let unknown = Source::Unavailable { reason: Error::NoMetadata, last: None };
    let never = discover(&[unknown, Source::Verified(&one)], "leaf", x86, &[], false);
    c.check(
        matches!(never, Err(Stop::Unavailable(0, Error::NoMetadata, ref n)) if n == "leaf"),
        "repo install: a never updated earlier repository blocks every name (D-091 decision 14, confirmed)",
    );
    let unrelated = Source::Unavailable { reason: Error::Expired(Role::Timestamp), last: Some(&two) };
    let through = discover(&[unrelated, Source::Verified(&one)], "leaf", x86, &[], false);
    c.check(found(&through) == pairs(&[(1, "leaf@1.0.0")]), "repo install: an unavailable repository that did not list the name is passed over");
    let deep = discover(
        &[Source::Verified(&one), Source::Unavailable { reason: Error::Clock, last: None }],
        "solo",
        x86,
        &[],
        false,
    );
    c.check(
        matches!(deep, Err(Stop::Unavailable(1, Error::Clock, ref n)) if n == "solo"),
        "repo install: the root name reaching a blocking repository stops",
    );
    let chained = discover(
        &[Source::Verified(&two), Source::Unavailable { reason: Error::Clock, last: None }],
        "solo",
        x86,
        &[],
        false,
    );
    c.check(
        matches!(chained, Err(Stop::Unavailable(1, Error::Clock, ref n)) if n == "missing-cap"),
        "repo install: a dependency name reaching a blocking repository stops the install",
    );
    // PR #124 finding P2: discovery starts from the chosen version and follows a
    // dependency version only when a followed requirement admits it.
    let versions = targets(vec![
        target("hello", "1.0.0", &["x86_64"], &[]),
        target("hello", "2.0.0", &["x86_64"], &["libnew"]),
        target("app", "1.0.0", &["x86_64"], &["libmid@<2.0.0"]),
        target("both", "1.0.0", &["x86_64"], &["libmid@<2.0.0", "late"]),
        target("late", "1.0.0", &["x86_64"], &["libmid@>=2.0.0"]),
        target("libmid", "1.0.0", &["x86_64"], &[]),
        target("libmid", "2.0.0", &["x86_64"], &["libnew"]),
        target("cyc", "1.0.0", &["x86_64"], &[]),
        target("cyc", "2.0.0", &["x86_64"], &["back"]),
        target("back", "1.0.0", &["x86_64"], &["cyc@<2.0.0"]),
    ]);
    let gone = Source::Unavailable { reason: Error::Clock, last: None };
    let vs = [Source::Verified(&versions), gone];
    let from = |name: &str, version: &str| {
        let t = versions.packages.iter().find(|t| t.name == name && t.version == version).unwrap();
        repo_install::discover(&vs, &repo_install::package(t, false).unwrap(), x86, &[], false, 0)
    };
    let pick = |r: &Result<repo_install::Found, Stop>| found(r);
    c.check(
        matches!(from("hello", "1.0.0"), Ok(ref f) if f.offers.is_empty()),
        "repo install: an unavailable dependency of another version of the requested package does not block it",
    );
    c.check(
        matches!(from("hello", "2.0.0"), Err(Stop::Unavailable(1, Error::Clock, ref n)) if n == "libnew"),
        "repo install: an unavailable dependency of the chosen version still blocks it",
    );
    c.check(
        pick(&from("app", "1.0.0")) == pairs(&[(0, "libmid@1.0.0")]),
        "repo install: a dependency version no requirement admits is not followed",
    );
    c.check(
        matches!(from("both", "1.0.0"), Err(Stop::Unavailable(1, Error::Clock, ref n)) if n == "libnew"),
        "repo install: a dependency version a later requirement admits is followed",
    );
    c.check(
        pick(&from("cyc", "2.0.0")) == pairs(&[(0, "back@1.0.0"), (0, "cyc@1.0.0")]),
        "repo install: a requirement back on the requested name follows the version it admits, not the chosen one again",
    );
    // Optional dependencies only with --with-optional; provides never counts.
    let mut opt = target("opt", "1.0.0", &["x86_64"], &[]);
    opt.optional = vec!["extra".to_string()];
    let mut provider = target("provider", "1.0.0", &["x86_64"], &[]);
    provider.provides = vec!["virtual@1.0.0".to_string()];
    let consumer = target("consumer", "1.0.0", &["x86_64"], &["virtual"]);
    let three = targets(vec![opt, target("extra", "1.0.0", &["x86_64"], &[]), provider, consumer]);
    let s3 = [Source::Verified(&three)];
    c.check(
        found(&discover(&s3, "opt", x86, &[], false)) == pairs(&[(0, "opt@1.0.0")]),
        "repo install: optional dependencies are not followed by default",
    );
    c.check(
        found(&discover(&s3, "opt", x86, &[], true)) == pairs(&[(0, "opt@1.0.0"), (0, "extra@1.0.0")]),
        "repo install: optional dependencies are followed with --with-optional",
    );
    c.check(
        found(&discover(&s3, "consumer", x86, &[], false)) == pairs(&[(0, "consumer@1.0.0")]),
        "repo install: a capability is never looked up as a package name (provides never counts)",
    );
    let bad = targets(vec![
        target("good", "1.0.0", &["x86_64"], &["bad"]),
        target("bad", "1.0.0", &["x86_64"], &["not a name"]),
    ]);
    c.check(
        matches!(discover(&[Source::Verified(&bad)], "good", x86, &[], false), Err(Stop::Requirement(ref t)) if t == "not a name"),
        "repo install: an invalid requirement in signed metadata stops with a defined error",
    );
    c.check(
        repo_install::package(&bad.packages[1], false).is_err(),
        "repo install: an invalid requirement of the requested entry is refused before discovery",
    );
    let many = targets((0..513).map(|i| target("wide", &format!("1.0.{}", i), &["x86_64"], &[])).collect());
    c.check(
        discover(&[Source::Verified(&many)], "wide", x86, &[], false).err() == Some(Stop::Limit),
        "repo install: more than 512 candidates stop with the resolver's bound",
    );
    let fits = targets((0..512).map(|i| target("wide", &format!("1.0.{}", i), &["x86_64"], &[])).collect());
    c.check(
        discover(&[Source::Verified(&fits)], "wide", x86, &[], false).map(|f| f.offers.len()).ok() == Some(1),
        "repo install: 512 entries of the requested name are accepted (one is chosen)",
    );
    // A name listed only as a recipe (a kind this version does not read).
    let text = targets(vec![target("other", "1.0.0", &["x86_64"], &[])]).document().unwrap();
    let text = text.replacen("\"packages\":[", "\"packages\":[{\"kind\":\"recipe\",\"name\":\"cooked\"},", 1);
    let recipe = Targets::parse(&text).unwrap();
    c.check(
        discover(&[Source::Verified(&recipe)], "cooked", x86, &[], false).err() == Some(Stop::Unsupported(0, "cooked".to_string())),
        "repo install: a name listed only as a recipe is unsupported",
    );
    // The resolver view of an entry equals the package's own metadata.
    let mut t = target("fixture", "1.2.3", &["x86_64"], &["libgreet@>=1.0.0"]);
    t.provides = vec!["greeting@1.0.0".to_string()];
    let from_entry = repo_install::package(&t, false).unwrap();
    let from_package = Package::parse(fx::METADATA, false).unwrap();
    c.check(
        from_entry.name == from_package.name
            && from_entry.version == from_package.version
            && from_entry.runtime.iter().map(|r| r.text()).eq(from_package.runtime.iter().map(|r| r.text()))
            && from_entry.provides.len() == 1
            && from_package.provides.len() == 1,
        "repo install: an entry's resolver view equals the package metadata it must repeat",
    );
    c.check(NOW > T0, "repo install: fixture times");
}

/// A fresh private scratch directory below the current one.
fn scratch(name: &str) -> Option<(Fd, String)> {
    let mut cwd = [0u8; 4096];
    // SAFETY: the buffer is writable for exactly its length; getcwd terminates it.
    if unsafe { sloplibc::ffi::getcwd(cwd.as_mut_ptr().cast(), cwd.len()) }.is_null() {
        return None;
    }
    let end = cwd.iter().position(|&b| b == 0)?;
    // In the QEMU image the working directory is "/".
    let cwd = core::str::from_utf8(&cwd[..end]).ok()?.trim_end_matches('/').to_string();
    let dot = fs::cstr(".").ok()?;
    // SAFETY: dot is terminated; the descriptor is owned by the Fd below.
    let fd = unsafe { sloplibc::ffi::openat(sloplibc::ffi::AT_FDCWD, dot.as_ptr(), sloplibc::ffi::O_DIRECTORY) };
    if fd < 0 {
        return None;
    }
    let dir = Fd(fd).mkdir_mode(name, 0o700).ok()?;
    Some((dir, format!("{}/{}", cwd, name)))
}

fn no_fault(_: &str) -> fs::Result<()> {
    Ok(())
}

fn fail_at_rename(step: &str) -> fs::Result<()> {
    if step == "before-commit" {
        Err(FsError::Invalid("injected"))
    } else {
        Ok(())
    }
}

fn files(c: &mut Checks) {
    let Some((root, path)) = scratch("repo-config-files") else {
        c.check(false, "repo files: scratch directory");
        return;
    };
    let keys = Keys::new();
    let (mut repo, _) = fx::standard(&keys);
    let state = repo_trust::bootstrap(NAME, &fx::anchor(&repo, 1), &mut repo, NOW).unwrap();
    let state = fx::updated(&state, &mut repo, NOW).unwrap();
    let policy = Policy::Private;
    let empty = Repos::open(&root, &path, policy, false).map(|r| r.list).ok();
    c.check(empty == Some(List::default()), "repo files: no repositories directory is an empty list");
    c.check(root.dir("repositories").is_err(), "repo files: reading creates nothing");
    let mut repos = Repos::open(&root, &path, policy, true).unwrap();
    let (id, digest) = repos.write_state(&state, no_fault).unwrap();
    let mut e = entry(NAME, 9);
    e.state = id;
    e.state_sha256 = digest;
    let list = List { entries: vec![e.clone()], retained: Vec::new() };
    // A failure before the rename leaves the old (empty) list.
    c.check(repos.commit(list.clone(), fail_at_rename).is_err(), "repo files: an injected failure before the commit");
    c.check(Repos::open(&root, &path, policy, false).map(|r| r.list).ok() == Some(List::default()), "repo files: the old list survives a failed commit");
    let dir = root.dir("repositories").unwrap();
    let leftovers = dir.children(".").unwrap().iter().filter(|n| n.starts_with(".tmp-")).count();
    c.check(leftovers == 1, "repo files: the interrupted write leaves one .tmp- file");
    c.check(repos.check(false, no_fault).map(|r| r.len()).ok() == Some(1), "repo files: a read-only check finds the .tmp- file");
    let still = dir.children(".").unwrap().iter().filter(|n| n.starts_with(".tmp-")).count();
    c.check(still == 1, "repo files: a read-only check removes nothing");
    c.check(repos.check(true, no_fault).map(|r| r.len()).ok() == Some(1), "repo files: a writer check removes the .tmp- file");
    let gone = dir.children(".").unwrap().iter().filter(|n| n.starts_with(".tmp-")).count();
    c.check(gone == 0, "repo files: the .tmp- file is gone after a writer check");
    repos.commit(list.clone(), no_fault).unwrap();
    let back = Repos::open(&root, &path, policy, false).unwrap();
    c.check(back.list == list, "repo files: the committed list reads back");
    c.check(back.state(&back.list.entries[0]).ok() == Some(state.clone()), "repo files: the trusted state reads back");
    let mut renamed = e.clone();
    renamed.name = "other".to_string();
    c.check(
        matches!(back.state(&renamed), Err(FsError::Repo("invalid", _))),
        "repo files: a state of another repository name is refused",
    );
    // Damaged list and state files are refused with a defined error.
    let state_file = format!("{}.json", e.state);
    let original = dir.read(&state_file, repo_trust::MAX_STATE, true).unwrap();
    dir.unlink(&state_file).unwrap();
    dir.write_new_mode(&state_file, &original[..original.len() / 2], 0o600).unwrap();
    c.check(matches!(back.state(&e), Err(FsError::Repo("invalid", _))), "repo files: a truncated state file is refused");
    dir.unlink(&state_file).unwrap();
    dir.write_new_mode(&state_file, &original, 0o644).unwrap();
    c.check(matches!(back.state(&e), Err(FsError::Repo("invalid", _))), "repo files: a state file with group/other permissions is refused");
    dir.unlink(&state_file).unwrap();
    dir.link(&state_file, "/etc/passwd").unwrap();
    c.check(
        matches!(back.state(&e), Err(FsError::Repo("invalid", ref m)) if m.contains("symbolic link") && m.contains(&state_file)),
        "repo files: a symbolic link in place of a state is damaged, naming the file",
    );
    dir.unlink(&state_file).unwrap();
    c.check(
        matches!(back.state(&e), Err(FsError::Repo("invalid", ref m)) if m.contains("missing") && m.contains("rollback protection")),
        "repo files: a missing state is damaged, saying what re-adding costs",
    );
    let mut secure = e.clone();
    secure.url = "https://example.org/repo".to_string();
    secure.ca = Some(repo_config::Ca { file: format!("c-{:032x}", 1), sha256: [1; 32] });
    c.check(
        matches!(back.state(&secure), Err(FsError::Repo("invalid", ref m))
            if m.contains("--ca FILE") && m.contains("rollback protection")),
        "repo files: re-adding a damaged HTTPS state needs the CA and loses rollback protection",
    );
    let mut other = e.clone();
    other.state_sha256 = [0; 32];
    dir.write_new_mode(&state_file, &original, 0o600).unwrap();
    c.check(
        matches!(back.state(&other), Err(FsError::Repo("invalid", ref m)) if m.contains("SHA-256")),
        "repo files: a state whose SHA-256 differs from the list is damaged",
    );
    let list_bytes = dir.read("list.json", repo_config::MAX_LIST, true).unwrap();
    dir.unlink("list.json").unwrap();
    dir.write_new_mode("list.json", b"{\"format\":1", 0o600).unwrap();
    c.check(matches!(Repos::open(&root, &path, policy, false), Err(FsError::Repo("invalid", _))), "repo files: a damaged list is refused");
    dir.unlink("list.json").unwrap();
    dir.link("list.json", "/etc/passwd").unwrap();
    c.check(Repos::open(&root, &path, policy, false).is_err(), "repo files: a symbolic link in place of the list is refused");
    dir.unlink("list.json").unwrap();
    dir.write_new_mode("list.json", &list_bytes, 0o600).unwrap();
    dir.write_new_mode("unexpected", b"x", 0o600).unwrap();
    c.check(matches!(back.check(true, no_fault), Err(FsError::Dirty(_))), "repo files: an unmanaged entry fails the check");
    dir.unlink("unexpected").unwrap();
    c.check(back.check(true, no_fault).ok() == Some(Vec::new()), "repo files: a clean directory passes the check");
    // Owners' answers of 2026-12-07: a removed repository's state is retained in
    // the list; states no list names are deleted after a successful update.
    let mut repos = Repos::open(&root, &path, policy, false).unwrap();
    let (spare, spare_digest) = repos.write_state(&state, no_fault).unwrap();
    let kept = Retained { name: NAME.to_string(), root_sha256: e.root_sha256, state: e.state.clone(), state_sha256: e.state_sha256 };
    let removed = List { entries: Vec::new(), retained: vec![kept.clone()] };
    repos.commit(removed.clone(), no_fault).unwrap();
    let back = Repos::open(&root, &path, policy, false).unwrap();
    c.check(back.list == removed, "repo files: a retained state reads back");
    c.check(back.load_retained(&back.list.retained[0]).ok() == Some(state.clone()), "repo files: the retained state loads");
    c.check(back.list.retained_for(NAME, &e.root_sha256) == Some(0), "repo files: a retained state is found by name and root");
    c.check(back.list.retained_for(NAME, &[7; 32]).is_none(), "repo files: another root fingerprint finds no retained state");
    let foreign = format!("s-{}.json", "0".repeat(32));
    dir.link(&foreign, "/etc/passwd").unwrap();
    let deleted = back.remove_unnamed(no_fault);
    c.check(deleted.as_ref().ok() == Some(&1), "repo files: the one unnamed state file is deleted");
    let names = dir.children(".").unwrap();
    c.check(
        !names.contains(&format!("{}.json", spare)) && names.contains(&format!("{}.json", e.state)) && names.contains(&foreign),
        "repo files: a named or retained state and a foreign symbolic link are kept",
    );
    dir.unlink(&foreign).unwrap();
    let _ = spare_digest;
    let damaged = List { entries: Vec::new(), retained: vec![Retained { state_sha256: [0; 32], ..kept.clone() }] };
    repos.commit(damaged, no_fault).unwrap();
    let back = Repos::open(&root, &path, policy, false).unwrap();
    c.check(
        matches!(back.check(false, no_fault), Err(FsError::Repo("invalid", ref m)) if m.contains("retained")),
        "repo files: check reports a retained state that cannot be used",
    );
    repos.commit(list.clone(), no_fault).unwrap();

    // The cache: only verified archives, re-verified on every read.
    let cache = Cache::open(&root, &path, policy, false).unwrap();
    let release = fx::packages(&keys, &mut fx::Repo::default());
    let t = &release[0];
    c.check(matches!(cache.get(t), Ok(Lookup::Miss)), "repo cache: a missing cache directory holds nothing");
    let cache = Cache::open(&root, &path, policy, true).unwrap();
    let bytes = fx::archive("1.0.0", fx::PUBLISHER);
    cache.put(&bytes, no_fault).unwrap();
    c.check(matches!(cache.get(t), Ok(Lookup::Hit(ref a)) if a.bytes == bytes), "repo cache: a verified archive reads back");
    c.check(cache.check(true, no_fault).ok() == Some(Vec::new()), "repo cache: a clean cache passes the check");
    let cdir = root.dir("cache").unwrap();
    let file = spam::cache::name(&t.sha256);
    let mut flipped = bytes.clone();
    let last = flipped.len() - 1;
    flipped[last] ^= 1;
    cdir.unlink(&file).unwrap();
    cdir.write_new_mode(&file, &flipped, 0o600).unwrap();
    c.check(matches!(cache.get(t), Ok(Lookup::Stale(_))), "repo cache: a tampered cached archive is stale, never a hit");
    c.check(cdir.read(&file, package::MAX_PACKAGE, true).ok() == Some(flipped.clone()), "repo cache: reading a stale file leaves it");
    c.check(matches!(cache.check(true, no_fault), Err(FsError::Dirty(_))), "repo cache: check reports a file whose digest differs from its name");
    cdir.unlink(&file).unwrap();
    cdir.write_new_mode(&file, &[bytes.clone(), b"x".to_vec()].concat(), 0o600).unwrap();
    c.check(matches!(cache.get(t), Ok(Lookup::Stale(_))), "repo cache: a longer cached file is stale");
    c.check(cache.discard(t).is_ok() && matches!(cache.get(t), Ok(Lookup::Miss)), "repo cache: a stale file is discarded");
    cdir.link(&file, "/etc/passwd").unwrap();
    c.check(matches!(cache.get(t), Err(FsError::Repo("untrusted", _))), "repo cache: a symbolic link in the cache is refused, never discarded");
    cdir.unlink(&file).unwrap();
    cdir.write_new_mode(&file, &bytes, 0o644).unwrap();
    c.check(matches!(cache.get(t), Err(FsError::Repo("untrusted", _))), "repo cache: a cached file of another mode is refused, never discarded");
    cdir.unlink(&file).unwrap();
    let mut wrong = t.clone();
    wrong.keys = vec![keys.key(9)];
    cache.put(&bytes, no_fault).unwrap();
    c.check(matches!(cache.get(&wrong), Ok(Lookup::Stale(_))), "repo cache: a cached archive whose entry names another key is stale");
    // A repository directory read through the local transport refuses symlinks.
    c.check(LocalDirectory::open(&format!("{}/missing", path)).is_err(), "repo files: a missing repository directory is refused");
}

/// Issue #193: after `repo remove` or `repo set-ca` has committed its list, a
/// failure deleting the old CA copy is `cleanup` (the change is committed), not
/// `commit-uncertain`.
fn cleanup_after_commit(c: &mut Checks) {
    for command in ["remove", "set-ca"] {
        let Some((root, path)) = scratch(&format!("repo-config-{}-ca-cleanup", command)) else {
            c.check(false, "repo cleanup: scratch directory");
            return;
        };
        let old_ca = format!("c-{:032x}", 0xabcdu32);
        let mut e = entry("secure", 1);
        e.url = "https://example.org/repo".to_string();
        e.ca = Some(repo_config::Ca { file: old_ca.clone(), sha256: [7; 32] });
        let list = List { entries: vec![e], retained: Vec::new() };
        Repos::open(&root, &path, Policy::Private, true).unwrap().commit(list, no_fault).unwrap();
        let dir = root.dir("repositories").unwrap();
        // A non-empty directory at the old CA path makes unlink fail (EISDIR)
        // after the list commit.
        let blocked = dir.mkdir_mode(&format!("{}.pem", old_ca), 0o700).unwrap();
        blocked.write_new_mode("keep", b"x", 0o600).unwrap();
        let target = ScopeTarget::new(Kind::User, Some(path.as_str()), scope::DEFAULT, None).unwrap();
        let outcome = if command == "remove" {
            repo_cli::remove(&target, "secure", false, no_fault)
        } else {
            repo_cli::set_ca(
                &target,
                "secure",
                &CaFile {
                    bytes: b"replacement CA file bytes".to_vec(),
                    anchors: Rc::new(TrustAnchors::default()),
                    skipped: Vec::new(),
                },
                no_fault,
            )
        };
        let error = match outcome {
            Ok(_) => {
                c.check(false, &format!("repo {}: the post-commit CA deletion failure is reported", command));
                continue;
            }
            Err(e) => e,
        };
        let code = spam::cli::code(&error);
        let message = spam::cli::message(&error);
        c.check(
            code == "cleanup",
            &format!("repo {}: a failed CA deletion after commit has code cleanup, got {}", command, code),
        );
        c.check(
            message.contains("the change is committed")
                && message.contains("deleting superseded trusted-state or CA files failed")
                && message.contains("the next successful update deletes them")
                && !message.contains("may already be committed"),
            &format!("repo {}: the message says the change is committed, got {}", command, message),
        );
        let after = Repos::open(&root, &path, Policy::Private, false).unwrap();
        if command == "remove" {
            let file = format!("{}.pem", old_ca);
            blocked.unlink("keep").unwrap();
            dir.remove_dir(&file).unwrap();
            dir.write_new_mode(&file, b"old CA", 0o600).unwrap();
            let result = repo_cli::update(&target, None, no_fault);
            c.check(
                matches!(result, Ok((_, None))) && !dir.children(".").unwrap().contains(&file),
                "update retries cleanup even after the last repository was removed",
            );
            c.check(after.list.find("secure").is_none(), "repo remove: the removal is committed despite the cleanup failure");
        } else {
            let new_ca = after.list.entries.first().and_then(|e| e.ca.as_ref()).map(|ca| ca.file.clone());
            c.check(
                new_ca.is_some_and(|file| file != old_ca),
                "repo set-ca: the CA replacement is committed despite the cleanup failure",
            );
        }
    }
}
