//! Stage 8 #10 part 2 (D-118): HTTP repository URLs and mirrors, the repository
//! list's format 2, the result codes of network failures, how a failed download
//! is classified and described, where archives are fetched from, the progress
//! renderer, and a metadata fetch over the HTTP transport from a server that is
//! not there.
use super::Checks;
use alloc::{
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    download::{Event, Failure},
    http::Error as H,
    json::{self, Json},
    net::ResolveFailure,
    progress::{self, Progress},
    repo_config::{self, Entry, List, Refused},
    repo_http::{self, HttpRepository},
    repo_metadata::Target,
    repo_transport::{archive_source, ArchiveSource, RepoTransport},
    repository::{FetchError, Net, Transport},
    url::{Url, UrlError},
};

pub(super) fn run(c: &mut Checks) {
    urls(c);
    mirror_rules(c);
    lists(c);
    classes(c);
    sources(c);
    renderer(c);
    unreachable(c);
    signature_first(c);
    server_rules(c);
}

/// D-118, owners' answers of 2026-12-07: which update failures pass to the next
/// server, the overall limit per file, and the test-only concurrency bound.
fn server_rules(c: &mut Checks) {
    use spam::repo_cli::next_server;
    use spam::repo_metadata::{Error as E, Role};
    for (e, next, what) in [
        (E::Rollback(Role::Timestamp), true, "an older release"),
        (E::Expired(Role::Timestamp), true, "an expired file"),
        (E::Signature(Role::Timestamp), true, "a bad signature"),
        (E::Malformed(Role::Timestamp), true, "a malformed file"),
        (E::Version(Role::Snapshot), true, "the wrong version"),
        (E::Repository(Role::Targets), true, "another repository's file"),
        (E::RootRotation, true, "a root that does not chain"),
        (E::Transport(Role::Timestamp, FetchError::Io(5)), false, "a transport failure (every server tried)"),
        (E::Missing(Role::Timestamp), false, "a missing file (every server tried)"),
        (E::Binding(Role::Snapshot), false, "a wrong length or SHA-256 (every server tried)"),
        (E::Clock, false, "the local clock"),
        (E::State, false, "the local state"),
        (E::Location, false, "an archive by a full URL (the same signed files everywhere)"),
        (E::TooManyRoots, false, "too many root versions"),
        (E::RepositoryName, false, "the anchor's repository name"),
    ] {
        c.check(next_server(e) == next, &format!("next server: {} {}", what, if next { "moves on" } else { "ends the update" }));
    }
    // 3,600 s + 8 x (15 s + 30 s) for 9 servers; one server: the per-attempt total.
    c.check(repo_http::job_limit_ms(spam::http::Limits::DEFAULT, 9) == 3_960_000, "overall limit: 3,960 s for 9 servers");
    c.check(repo_http::job_limit_ms(spam::http::Limits::DEFAULT, 1) == 3_600_000, "overall limit: the total for 1 server");
    c.check(repo_http::concurrency() == repo_http::CONCURRENCY, "concurrency: 5 unless the test CLI lowers it");
    repo_http::set_concurrency(0);
    c.check(repo_http::concurrency() == 1, "concurrency: 0 is clamped to 1");
    repo_http::set_concurrency(9);
    c.check(repo_http::concurrency() == repo_http::CONCURRENCY, "concurrency: above 5 is clamped to 5");
}

fn urls(c: &mut Checks) {
    for (given, stored) in [
        ("http://example.org/repo", "http://example.org/repo"),
        ("http://Example.ORG:80/Repo/", "http://example.org/Repo"),
        ("HTTP://example.org/repo", "http://example.org/repo"),
        ("http://example.org", "http://example.org/"),
        ("http://example.org/", "http://example.org/"),
        ("http://example.org:8080/a/b", "http://example.org:8080/a/b"),
        ("http://10.0.2.2:8000/srv/repo", "http://10.0.2.2:8000/srv/repo"),
        ("http://[::1]:8000/r", "http://[::1]:8000/r"),
        // Escapes of other characters stay, in upper case (one stored form).
        ("http://h/a%2fb/repo", "http://h/a%2Fb/repo"),
        ("http://h/%20x", "http://h/%20x"),
        // IPv6 in its RFC 5952 form.
        ("http://[0:0:0:0:0:0:0:1]:8000/r", "http://[::1]:8000/r"),
        ("http://[2001:DB8:0:0:1:0:0:1]/r", "http://[2001:db8::1:0:0:1]/r"),
        ("http://[2001:db8:0000:0:0:0:0:01]/r", "http://[2001:db8::1]/r"),
        ("http://[fe80::]/r", "http://[fe80::]/r"),
        // Numbers that some programs read as IPv4 addresses are DNS names here: the
        // URL parser accepts only four decimal parts as an address (D-118 K).
        ("http://0x7f.1/r", "http://0x7f.1/r"),
        ("http://2130706433/r", "http://2130706433/r"),
        ("http://127.000.000.001/r", "http://127.000.000.001/r"),
    ] {
        let got = repo_config::location(given);
        c.check(got.as_deref() == Ok(stored), &format!("http repo: {} is stored as {}", given, stored));
        c.check(
            repo_config::location(stored).as_deref() == Ok(stored),
            &format!("http repo: the stored form {} reads back unchanged", stored),
        );
    }
    for (url, what) in [
        ("http://user@h/r", "user information"),
        ("http://user:pw@h/r", "a password"),
        ("http://h/r?x=1", "a query"),
        ("http://h/r#top", "a fragment"),
        ("http://h/a/./b", "a . segment"),
        ("http://h/a/../b", "a .. segment"),
        ("http://h/..", "a final .. segment"),
        ("http://h/a//b", "an empty segment"),
        ("http://h:0/r", "port 0"),
        ("http://h:65536/r", "port 65536"),
        ("http://h:x/r", "a non-numeric port"),
        ("http://-h/r", "a bad host"),
        ("http:///r", "an empty host"),
        ("http://h/a b", "a space"),
        ("http://h/a\nb", "a line feed"),
        ("http://h/a%zz", "a bad escape"),
        // RFC 3986 §2.3: an escaped unreserved character equals the plain one, so
        // escapes of letters, digits, -._~ are refused (one stored form per place).
        ("http://h/%72epo", "an escaped letter"),
        ("http://h/re%70o", "an escaped letter inside a segment"),
        ("http://h/%7Euser/repo", "an escaped tilde"),
        ("http://h/a%2Db", "an escaped hyphen"),
        ("http://h/a%5fb", "an escaped underscore"),
        ("http://h/v%31", "an escaped digit"),
        ("http://h/x/%2e%2e/r", "an escaped .. segment"),
        ("http://h/x/%2E/r", "an escaped . segment"),
        ("http://h/x/.%2e/r", "a half-escaped .. segment"),
        ("http://[::ffff:127.0.0.1]/r", "an IPv4-mapped IPv6 address"),
        ("http://[::ffff:7f00:1]/r", "an IPv4-mapped IPv6 address in hex"),
        ("http://[0:0:0:0:0:ffff:7f00:1]/r", "an IPv4-mapped IPv6 address written out"),
        ("http://[fe80::1%25eth0]/r", "an IPv6 zone id"),
        ("http://[fe80::1%eth0]/r", "an unescaped IPv6 zone id"),
        ("http://[1:2:3:4:5:6:7:8:9]/r", "nine IPv6 groups"),
        ("http://[1::2::3]/r", "two :: in an IPv6 address"),
        ("http://[12345::1]/r", "a five-digit IPv6 group"),
    ] {
        c.check(
            matches!(repo_config::location(url), Err(Refused::Invalid(_))),
            &format!("http repo: a URL with {} is refused", what),
        );
    }
    // The parsed host of a number-like name is the name itself, never an address
    // (the resolver then looks it up as a name; spam-http-test checks that no
    // connection is made to 127.0.0.1).
    for name in ["0x7f.1", "2130706433", "127.000.000.001"] {
        let url = Url::parse(&format!("http://{}:8000/r", name));
        c.check(
            url.as_ref().is_ok_and(|u| u.host() == name && u.authority() == format!("{}:8000", name)),
            &format!("http repo: {} stays a host name", name),
        );
    }
    // Mirrors that differ from the repository URL only in an escape or an
    // address spelling are refused, not stored as another server.
    for (mirror, what) in [
        ("http://127.0.0.1:8000/%72epo", "an escaped letter"),
        ("http://[::ffff:127.0.0.1]:8000/repo", "an IPv4-mapped address"),
    ] {
        c.check(
            matches!(repo_config::mirrors("http://127.0.0.1:8000/repo", &strings(&[mirror])), Err(Refused::Invalid(_))),
            &format!("mirrors: {} is refused", what),
        );
    }
    c.check(
        matches!(
            repo_config::mirrors("http://[::1]:8000/repo", &strings(&["http://[0:0::1]:8000/repo/"])),
            Err(Refused::Invalid(_))
        ),
        "mirrors: the repository URL in another IPv6 spelling is a duplicate",
    );
    let long = format!("http://h/{}", "a".repeat(repo_config::MAX_URL - 9));
    c.check(long.len() == repo_config::MAX_URL && repo_config::location(&long).is_ok(), "http repo: a 4,095-byte URL is accepted");
    c.check(repo_config::location(&format!("{}a", long)).is_err(), "http repo: a 4,096-byte URL is refused");
    // Stage 8 #13 part 6 (D-120): https:// is a repository URL now (with --ca,
    // which cli.rs requires); https_repo_cases tests its rules.
    c.check(
        repo_config::location("https://h/r").as_deref() == Ok("https://h/r"),
        "http repo: https:// is accepted (D-120; --ca is required by the command line)",
    );
    c.check(repo_config::is_http("Http://h/") && !repo_config::is_http("/srv/http://x"), "http repo: is_http looks at the scheme only");
    // The publisher commands write a local directory: HTTP stays refused there.
    c.check(
        matches!(repo_config::directory("http://h/r"), Err(Refused::Unavailable(_))),
        "http repo: publisher directories refuse http://",
    );
    c.check(repo_config::directory("/srv/r").as_deref() == Ok("/srv/r"), "http repo: publisher directories accept a path");
    for path in ["/", "///"] {
        c.check(matches!(repo_config::directory(path), Err(Refused::Invalid(_))), "publisher refuses the filesystem root");
    }
}

fn strings(items: &[&str]) -> Vec<String> {
    items.iter().map(|s| s.to_string()).collect()
}

fn mirror_rules(c: &mut Checks) {
    let url = "http://a.example/r";
    let ok = repo_config::mirrors(url, &strings(&["http://B.example/r/", "http://c.example:81/x"]));
    c.check(
        ok == Ok(strings(&["http://b.example/r", "http://c.example:81/x"])),
        "mirrors: stored normalised, in the given order",
    );
    c.check(repo_config::mirrors("/srv/r", &[]) == Ok(Vec::new()), "mirrors: none for a local directory");
    c.check(
        matches!(repo_config::mirrors("/srv/r", &strings(&["http://b/r"])), Err(Refused::Invalid(_))),
        "mirrors: a local repository has none",
    );
    c.check(
        matches!(repo_config::mirrors(url, &strings(&["/srv/mirror"])), Err(Refused::Invalid(_))),
        "mirrors: a local directory is not a mirror",
    );
    c.check(
        matches!(repo_config::mirrors(url, &strings(&["https://b/r"])), Err(Refused::Invalid(_))),
        "mirrors: an https:// mirror of an http:// repository is refused (D-120: no mixed schemes)",
    );
    c.check(
        matches!(repo_config::mirrors(url, &strings(&["http://b/r", "http://B/r/"])), Err(Refused::Invalid(_))),
        "mirrors: a duplicate (after normalisation) is refused",
    );
    c.check(
        matches!(repo_config::mirrors(url, &strings(&["http://A.example/r/"])), Err(Refused::Invalid(_))),
        "mirrors: the repository URL itself is refused",
    );
    c.check(
        matches!(repo_config::mirrors(url, &strings(&["http://b/r?x"])), Err(Refused::Invalid(_))),
        "mirrors: the URL rules apply to mirrors",
    );
    let eight: Vec<String> = (0..8).map(|i| format!("http://m{}/r", i)).collect();
    c.check(repo_config::mirrors(url, &eight).map(|m| m.len()) == Ok(8), "mirrors: 8 are accepted");
    let nine: Vec<String> = (0..9).map(|i| format!("http://m{}/r", i)).collect();
    c.check(repo_config::mirrors(url, &nine).is_err(), "mirrors: 9 are refused");
}

fn entry(name: &str, url: &str, mirrors: &[&str], state: u8) -> Entry {
    Entry {
        name: name.to_string(),
        url: url.to_string(),
        mirrors: strings(mirrors),
        ca: None,
        root_sha256: [state; 32],
        state: format!("s-{:032x}", state),
        state_sha256: [state ^ 0x33; 32],
        checked: 1_800_000_000,
        result: repo_config::OK.to_string(),
    }
}

/// The list text with the first entry's fields edited.
fn edited(list: &List, f: impl FnOnce(&mut alloc::collections::BTreeMap<String, Json>)) -> Vec<u8> {
    let mut value = json::parse(&list.encode().unwrap()).unwrap();
    if let Json::Object(top) = &mut value {
        if let Some(Json::Array(items)) = top.get_mut("repositories") {
            if let Some(Json::Object(e)) = items.first_mut() {
                f(e);
            }
        }
    }
    json::to_string(&value).into_bytes()
}

fn lists(c: &mut Checks) {
    // Owners' answer 175.b (2026-12-11), the manager's reading: the list has
    // format 2 only; mirrors and the reserved ca are members of every entry.
    let local = List { entries: vec![entry("main", "/srv/main", &[], 1)], retained: Vec::new() };
    let bytes = local.encode().unwrap();
    let text = String::from_utf8(bytes.clone()).unwrap();
    c.check(
        text.starts_with("{\"format\":2,") && text.contains("\"mirrors\":[]") && text.contains("\"ca\":null"),
        "list format: only local directories: format 2 with mirrors and ca",
    );
    c.check(List::parse(&bytes).as_ref() == Ok(&local), "list format: a local list reads back");
    let remote = List {
        entries: vec![
            entry("web", "http://h/r", &["http://m1/r", "http://m2/r"], 1),
            entry("main", "/srv/main", &[], 2),
        ],
        retained: vec![spam::repo_config::Retained {
            name: "old".to_string(),
            root_sha256: [7; 32],
            state: format!("s-{}", "e".repeat(32)),
            state_sha256: [8; 32],
        }],
    };
    let bytes = remote.encode().unwrap();
    let text = String::from_utf8(bytes.clone()).unwrap();
    c.check(text.starts_with("{\"format\":2,"), "list format: an http:// repository stays format 2");
    c.check(
        text.contains("\"mirrors\":[\"http://m1/r\",\"http://m2/r\"]") && text.contains("\"ca\":null") && text.contains("\"mirrors\":[]"),
        "list format: every entry has mirrors (empty for a directory) and the reserved ca",
    );
    c.check(
        text.contains("\"retained\":[{") && !text[text.find("\"retained\"").unwrap_or(0)..].contains("mirrors"),
        "list format: retained states have no mirrors",
    );
    c.check(List::parse(&bytes).as_ref() == Ok(&remote), "list format: a list with http:// reads back");
    c.check(remote.encode().unwrap() == bytes, "list format: the encoding is deterministic");
    // There is no format 3: refused like any unknown number, with or without
    // an http:// repository.
    let three = |b: &[u8]| String::from_utf8(b.to_vec()).unwrap().replacen("{\"format\":2,", "{\"format\":3,", 1);
    c.check(
        List::parse(three(&bytes).as_bytes()) == Err("unsupported repository list format"),
        "list format: format 3 with an http:// repository is refused as unsupported",
    );
    c.check(
        List::parse(three(&local.encode().unwrap()).as_bytes()) == Err("unsupported repository list format"),
        "list format: format 3 without one is refused as unsupported",
    );
    // A format 2 list without the members (written by #124 alone): read as no
    // mirrors and no CA, written back with them.
    let strip = |list: &List| {
        let mut v = json::parse(&list.encode().unwrap()).unwrap();
        if let Json::Object(top) = &mut v {
            if let Some(Json::Array(items)) = top.get_mut("repositories") {
                for item in items.iter_mut() {
                    if let Json::Object(e) = item {
                        e.remove("mirrors");
                        e.remove("ca");
                    }
                }
            }
        }
        v
    };
    let two_local = List { entries: vec![entry("main", "/srv/main", &[], 1), entry("more", "/srv/more", &[], 2)], retained: remote.retained.clone() };
    let older = json::to_string(&strip(&two_local));
    c.check(!older.contains("mirrors") && !older.contains("\"ca\""), "list format: the #124 fixture has no members");
    let read = List::parse(older.as_bytes());
    c.check(read.as_ref() == Ok(&two_local), "list format: #124's format 2 reads as no mirrors and no CA");
    c.check(
        read.ok().and_then(|l| l.encode().ok()) == Some(two_local.encode().unwrap()),
        "list format: #124's format 2 is written back with the members",
    );
    // One entry with the members and one without: no version writes that.
    let mut mixed = strip(&two_local);
    if let Json::Object(top) = &mut mixed {
        if let Some(Json::Array(items)) = top.get_mut("repositories") {
            if let Some(Json::Object(e)) = items.first_mut() {
                e.insert("mirrors".to_string(), Json::Array(Vec::new()));
                e.insert("ca".to_string(), Json::Null);
            }
        }
    }
    c.check(List::parse(json::to_string(&mixed).as_bytes()).is_err(), "list format: entries with and without the members are refused");
    // An http:// URL in an entry without the members (#124 did not write one)
    // or in format 1 is refused.
    let mut v1 = strip(&local);
    if let Json::Object(top) = &mut v1 {
        if let Some(Json::Array(items)) = top.get_mut("repositories") {
            if let Some(Json::Object(e)) = items.first_mut() {
                e.insert("url".to_string(), Json::String("http://h/r".to_string()));
            }
        }
    }
    c.check(List::parse(json::to_string(&v1).as_bytes()).is_err(), "list format: format 2 without the members with an http:// URL is refused");
    if let Json::Object(top) = &mut v1 {
        top.insert("format".to_string(), Json::from_u64(1));
        top.remove("retained");
    }
    c.check(List::parse(json::to_string(&v1).as_bytes()).is_err(), "list format: format 1 with an http:// URL is refused");
    let mut l1 = strip(&local);
    if let Json::Object(top) = &mut l1 {
        top.insert("format".to_string(), Json::from_u64(1));
        top.remove("retained");
    }
    c.check(List::parse(json::to_string(&l1).as_bytes()).as_ref() == Ok(&local), "list format: format 1 is still read");
    let mut l1m = json::parse(&local.encode().unwrap()).unwrap();
    if let Json::Object(top) = &mut l1m {
        top.insert("format".to_string(), Json::from_u64(1));
        top.remove("retained");
    }
    c.check(List::parse(json::to_string(&l1m).as_bytes()).is_err(), "list format: format 1 with the members is refused");
    let s = |t: &str| Json::String(t.to_string());
    let cases: Vec<(&str, Option<Json>)> = vec![
        ("ca", Some(s("/etc/ca.pem"))),
        ("ca", Some(Json::Bool(false))),
        ("ca", None),
        ("mirrors", None),
        ("mirrors", Some(Json::Null)),
        ("mirrors", Some(s("http://m1/r"))),
        ("mirrors", Some(Json::Array(vec![s("http://m1/r/")]))),
        ("mirrors", Some(Json::Array(vec![s("/srv/mirror")]))),
        ("mirrors", Some(Json::Array(vec![s("https://m1/r")]))),
        ("mirrors", Some(Json::Array(vec![s("http://h/r")]))),
        ("mirrors", Some(Json::Array(vec![s("http://m1/r"), s("http://m1/r")]))),
        ("mirrors", Some(Json::Array((0..9).map(|i| s(&format!("http://m{}/r", i))).collect()))),
        ("mirrors", Some(Json::Array(vec![Json::from_u64(1)]))),
        ("url", Some(s("http://h/r/"))),
        ("url", Some(s("http://H/r"))),
        ("url", Some(s("https://h/r"))),
    ];
    for (field, value) in cases {
        let what = format!("list format: entry field {} = {:?} is refused", field, value);
        let text = edited(&remote, |e| match value {
            Some(v) => {
                e.insert(field.to_string(), v);
            }
            None => {
                e.remove(field);
            }
        });
        c.check(List::parse(&text).is_err(), &what);
    }
    let ca = edited(&remote, |e| {
        e.insert("ca".to_string(), Json::String("/etc/ca.pem".to_string()));
    });
    c.check(
        List::parse(&ca).is_err(),
        "list format: a CA file given as a path is refused (D-120 stores an object naming its own copy)",
    );
    let mirrored_local = edited(&remote, |e| {
        e.insert("url".to_string(), Json::String("/srv/web".to_string()));
    });
    c.check(List::parse(&mirrored_local).is_err(), "list format: a local directory with mirrors is refused");
    // 16 repositories with 9 URLs of 4,000 bytes each do not fit 64 KiB.
    let long = |i: usize| format!("http://m{}/{}", i, "a".repeat(4000));
    let big = List {
        entries: (0..16)
            .map(|i| {
                let mut e = entry(&format!("r{}", i), &long(100 + i), &[], i as u8);
                e.mirrors = (0..8).map(|k| long(i * 10 + k)).collect();
                e
            })
            .collect(),
        retained: Vec::new(),
    };
    c.check(big.encode().is_err(), "list format: a list above 64 KiB is not written");
}

/// A failed download's attempts: each mirror's index and error.
type Attempts = Vec<(usize, H)>;

fn failure(attempts: Attempts) -> Failure {
    Failure { attempts }
}

fn classes(c: &mut Checks) {
    let cases: Vec<(Attempts, FetchError, &str)> = vec![
        (vec![(0, H::Status(404))], FetchError::NotFound, "404"),
        (vec![(0, H::Status(410))], FetchError::NotFound, "410"),
        (vec![(0, H::Connect(111)), (1, H::Status(404))], FetchError::NotFound, "a 404 on any server"),
        (vec![(0, H::Status(404)), (1, H::Connect(111))], FetchError::NotFound, "a 404 before an unreachable mirror"),
        (vec![(0, H::Status(500))], FetchError::Network(Net::Status(500)), "500"),
        (vec![(0, H::Status(42))], FetchError::Network(Net::Status(100)), "a status below 100 (clamped)"),
        (vec![(0, H::Mismatch)], FetchError::Mismatch, "a wrong file"),
        (vec![(0, H::Mismatch), (1, H::Mismatch)], FetchError::Mismatch, "a wrong file on every mirror"),
        (vec![(0, H::TooLarge)], FetchError::TooLarge, "a file above its bound"),
        (vec![(0, H::Mismatch), (1, H::IdleTimeout)], FetchError::Network(Net::Timeout), "the last attempt decides"),
        (vec![(0, H::TotalTimeout)], FetchError::Network(Net::Timeout), "the total limit"),
        (vec![(0, H::ConnectTimeout)], FetchError::Network(Net::Connect), "a connect timeout"),
        (vec![(0, H::Io(104))], FetchError::Network(Net::Connection), "a reset"),
        (vec![(0, H::Protocol(spam::http_response::ParseError::Truncated))], FetchError::Network(Net::Protocol), "a truncated body"),
        (vec![(0, H::BadContentRange)], FetchError::Network(Net::Protocol), "a wrong range"),
        (vec![(0, H::ContentCoding)], FetchError::Network(Net::Protocol), "a content coding"),
        (vec![(0, H::RedirectLoop)], FetchError::Network(Net::Redirect), "a redirect loop"),
        (vec![(0, H::TooManyRedirects)], FetchError::Network(Net::Redirect), "too many redirects"),
        (vec![(0, H::NoTrustAnchors)], FetchError::Network(Net::Https), "a redirect to https:// (no trust anchors)"),
        (vec![(0, H::Url(UrlError::Userinfo))], FetchError::Network(Net::Redirect), "an invalid redirect target"),
        (vec![(0, H::Resolve(ResolveFailure { status: 1, errno: 0 }))], FetchError::Network(Net::Resolve), "an unknown name"),
        (vec![(0, H::Resolve(ResolveFailure { status: 7, errno: 24 }))], FetchError::Io(24), "a local resolver failure"),
        (vec![(0, H::Local(24))], FetchError::Io(24), "a local failure"),
        (vec![(0, H::Sink(0))], FetchError::Io(5), "a sink failure without errno"),
        (vec![(0, H::Invalid("x"))], FetchError::Io(22), "invalid arguments"),
        // A download stopped or never started because another one failed first
        // (D-118 O): ECANCELED, never mistaken for the failure itself.
        (Vec::new(), FetchError::Io(repo_http::STOPPED), "no attempt"),
    ];
    for (attempts, expected, what) in cases {
        c.check(repo_http::classify(&failure(attempts)) == expected, &format!("http class: {}", what));
    }
    let urls = vec![Url::parse("http://a.example/r/f").unwrap(), Url::parse("http://[::1]:8080/r/f").unwrap()];
    let text = repo_http::describe(&urls, &failure(vec![(0, H::Status(503)), (1, H::Connect(111))]));
    c.check(
        text == "a.example:80: server answered 503; [::1]:8080: connection failed (errno 111)",
        &format!("http class: a failure names every server and reason: {}", text),
    );
    c.check(
        repo_http::describe(&urls, &failure(Vec::new())) == "not downloaded: another download failed first",
        "http class: no attempt in words",
    );
}

fn target(url: &str) -> Target {
    Target {
        name: "hello".to_string(),
        version: "1.0.0".to_string(),
        description: "d".to_string(),
        architecture: vec!["x86_64".to_string()],
        url: url.to_string(),
        length: 10,
        sha256: [1; 32],
        keys: vec![[2; 32]],
        runtime: Vec::new(),
        build: Vec::new(),
        optional: Vec::new(),
        provides: Vec::new(),
        conflicts: Vec::new(),
    }
}

fn sources(c: &mut Checks) {
    let web = entry("web", "http://h/r", &["http://m1:81/x", "http://m2/"], 1);
    let local = entry("main", "/srv/main", &[], 2);
    let relative = target("packages/hello-1.0.0.slpkg");
    let texts = |s: ArchiveSource<'_>| match s {
        ArchiveSource::Http(urls) => urls.iter().map(Url::to_text).collect::<Vec<_>>(),
        _ => Vec::new(),
    };
    c.check(
        texts(archive_source(&web, &relative))
            == strings(&[
                "http://h/r/packages/hello-1.0.0.slpkg",
                "http://m1:81/x/packages/hello-1.0.0.slpkg",
                "http://m2/packages/hello-1.0.0.slpkg",
            ]),
        "archive source: a relative path below the URL, then each mirror in order",
    );
    c.check(
        matches!(archive_source(&local, &relative), ArchiveSource::Local("packages/hello-1.0.0.slpkg")),
        "archive source: a relative path in a local directory",
    );
    // Archives come only from the repository's own servers (owners' answer of
    // 2026-12-07) and a local directory causes no network request (review of PR
    // #129, item 7 M): a full URL of any scheme is refused in both kinds.
    for full in ["http://cdn.example/pool/hello.slpkg", "https://cdn.example/h.slpkg"] {
        let absolute = target(full);
        c.check(
            matches!(archive_source(&web, &absolute), ArchiveSource::Unsupported(m) if m.contains("full URL")),
            &format!("archive source: {} in an HTTP repository is refused", full),
        );
        c.check(
            matches!(archive_source(&local, &absolute), ArchiveSource::Unsupported(m) if m.contains("full URL")),
            &format!("archive source: {} in a local repository is refused, no request", full),
        );
    }
    c.check(
        matches!(archive_source(&web, &target("packages/a%zz.slpkg")), ArchiveSource::Unsupported(_)),
        "archive source: a path that is no URL path is unsupported over HTTP",
    );
    let repo = HttpRepository::new("http://h/r", &strings(&["http://m1/x"]), None).unwrap();
    c.check(
        repo.urls("repository.json").map(|u| u.iter().map(Url::to_text).collect::<Vec<_>>())
            == Ok(strings(&["http://h/r/repository.json", "http://m1/x/repository.json"])),
        "http transport: metadata from the URL, then each mirror",
    );
    c.check(repo.urls("../x").is_err(), "http transport: a dot path is refused");
    c.check(HttpRepository::new("https://h/r", &[], None).is_err(), "http transport: https:// without CA certificates is refused");
    let many: Vec<String> = (0..16).map(|i| format!("http://m{}/r", i)).collect();
    c.check(HttpRepository::new("http://h/r", &many, None).is_err(), "http transport: more than 16 URLs are refused");
    c.check(matches!(RepoTransport::open("http://h/r", &[], None), Ok(RepoTransport::Http(_))), "transport: http:// selects HTTP");
    c.check(
        matches!(RepoTransport::open("/nonexistent-spam-repository", &[], None), Err(FetchError::NotFound)),
        "transport: a path selects the local directory",
    );
}

fn renderer(c: &mut Checks) {
    c.check(
        [progress::amount(0), progress::amount(1023), progress::amount(1024), progress::amount(1536), progress::amount(5 * 1024 * 1024 + 104_858)]
            == ["0 B", "1023 B", "1.0 KiB", "1.5 KiB", "5.1 MiB"].map(String::from),
        "progress: amounts",
    );
    let labels = strings(&["hello@1.0.0", "libgreet@1.0.0"]);
    let mut p = Progress::new(&labels, &[2048, 100], 80);
    let line = p.event(&Event::Progress { job: 0, done: 1024, total: Some(2048) });
    c.check(
        line == b"\rhello@1.0.0: 1.0 KiB of 2.0 KiB (50%), 0 of 2 done\x1b[K".to_vec(),
        &format!("progress: an updating line: {:?}", String::from_utf8_lossy(&line)),
    );
    let url = Url::parse("http://h/x").unwrap();
    c.check(p.event(&Event::Attempt { job: 0, mirror: 0, url: &url }).is_empty(), "progress: attempts draw nothing");
    p.event(&Event::Progress { job: 0, done: 2048, total: Some(2048) });
    let done = p.event(&Event::Finished { job: 0 });
    c.check(done == b"\rdownloaded hello@1.0.0 (2.0 KiB)\x1b[K\n".to_vec(), "progress: a finished download keeps its line");
    p.event(&Event::Progress { job: 1, done: 10, total: None });
    let failed = p.event(&Event::Finished { job: 1 });
    c.check(failed == b"\rdownload failed: libgreet@1.0.0\x1b[K\n".to_vec(), "progress: a failed download says so");
    c.check(p.finish().is_empty(), "progress: nothing to clear after the last finished line");
    let mut q = Progress::new(&labels, &[2048, 100], 80);
    q.event(&Event::Progress { job: 1, done: 50, total: Some(100) });
    c.check(q.finish() == b"\r\x1b[K".to_vec(), "progress: an updating line is cleared at the end");
    c.check(q.event(&Event::Progress { job: 9, done: 1, total: None }).is_empty(), "progress: an unknown job draws nothing");
    let mut narrow = Progress::new(&labels, &[2048, 100], 12);
    let cut = narrow.event(&Event::Progress { job: 0, done: 1, total: None });
    c.check(cut == b"\rhello@1.0.0\x1b[K".to_vec(), "progress: a line is cut to the width less one column");
    let mut tiny = Progress::new(&labels, &[2048, 100], 1);
    c.check(tiny.event(&Event::Progress { job: 0, done: 1, total: None }) == b"\r\x1b[K".to_vec(), "progress: a one-column terminal gets no text");
    let mut zero = Progress::new(&labels, &[0, 100], 80);
    c.check(
        zero.event(&Event::Progress { job: 0, done: 0, total: None }).windows(6).any(|w| w == b"(100%)"),
        "progress: an empty file is 100%",
    );
    let hostile = strings(&["evil\x1b[2J\u{202e}@1"]);
    let mut h = Progress::new(&hostile, &[10], 200);
    let shown = String::from_utf8(h.event(&Event::Progress { job: 0, done: 5, total: None })).unwrap();
    c.check(
        shown.starts_with("\revil\\u{1b}[2J\\u{202e}@1: ") && shown.matches('\x1b').count() == 1,
        "progress: names go through the terminal-safe display rule",
    );
}

/// A metadata fetch from a port nothing listens on: a defined network error
/// naming the server, and nothing returned.
fn unreachable(c: &mut Checks) {
    let mut repo = HttpRepository::new("http://127.0.0.1:1/r", &[], None).unwrap();
    let got = repo.fetch("repository.json", 16 * 1024);
    c.check(
        matches!(got, Err(FetchError::Network(Net::Connect)) | Err(FetchError::Network(Net::Connection))),
        &format!("http transport: an unreachable server is a network error: {:?}", got),
    );
    c.check(
        repo.failure().is_some_and(|f| f.starts_with("127.0.0.1:1: ")),
        "http transport: the failure names the server",
    );
    let listed = repo.fetch_listed("metadata/targets/1.json", 0, &[0; 32]);
    c.check(listed == Err(FetchError::TooLarge), "http transport: a listed length of 0 is refused before any request");
    // Owners' answer 170.b: the main address down, the mirrors are not asked
    // (for any metadata file, the root lookup included).
    for path in ["repository.json", "metadata/root/2.json"] {
        let mut repo = HttpRepository::new("http://127.0.0.1:1/r", &strings(&["http://127.0.0.1:2/r"]), None).unwrap();
        let got = repo.fetch(path, 16 * 1024);
        let failure = repo.failure().unwrap_or("");
        c.check(
            matches!(got, Err(FetchError::Network(_))) && failure.starts_with("127.0.0.1:1: ") && !failure.contains("127.0.0.1:2"),
            &format!("http transport: the main address down, {} is not asked of a mirror: {:?} {:?}", path, got, failure),
        );
    }
}

/// Nothing from a server is interpreted before its signatures are checked: a
/// `repository.json` whose document is not even JSON and whose signatures do not
/// match is a signature error, never a parse error (D-091's order; a mutant that
/// parses first survived every other suite).
fn signature_first(c: &mut Checks) {
    use super::repo_fixture::{self as fx, Keys, NAME, NOW};
    use spam::{repo_metadata::Role, repo_trust};
    let keys = Keys::new();
    let (mut repo, _) = fx::standard(&keys);
    let anchor = fx::anchor(&repo, 1);
    let Ok(state) = repo_trust::bootstrap(NAME, &anchor, &mut repo, NOW) else {
        c.check(false, "signature first: fixture bootstrap");
        return;
    };
    let path = spam::repository::TIMESTAMP_PATH.to_string();
    let forged = fx::tamper(&repo.files[&path], Role::Timestamp, |_| "{not json".to_string());
    repo.files.insert(path, forged);
    let update = repo_trust::update(&state, &mut repo, NOW);
    c.check(
        update.result == Err(spam::repo_metadata::Error::Signature(Role::Timestamp)),
        &format!("signature first: a badly signed, malformed timestamp is a signature error: {:?}", update.result),
    );
}
