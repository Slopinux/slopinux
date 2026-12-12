//! Stage 8 #13 part 6 (D-120): `https://` repositories in the commands. URL and
//! mirror rules for `https://`, the list's `ca` field (an object naming the stored
//! CA file and its SHA-256, exactly for `https://` entries), the stored result
//! codes of TLS failures and how the library's TLS errors map to them, archive
//! locations that would leave or enter HTTPS, the transport's rule that CA
//! certificates are given exactly for an `https://` repository, and the CA file
//! error text with its line.
use super::Checks;
use alloc::{
    format,
    rc::Rc,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use sloptls::{AnchorError, AnchorErrorKind, Error as CertError, ErrorKind, Position, Reason, TlsError, TrustAnchors};
use spam::{
    download::Failure,
    http::Error as H,
    json::{self, Json},
    repo_config::{self, Ca, Entry, List, Refused},
    repo_http::{self, HttpRepository},
    repo_metadata::{Error, Role, Target},
    repo_transport::{archive_source, ArchiveSource, RepoTransport},
    repos,
    repository::{FetchError, Net, Tls},
    url::Url,
};

pub(super) fn run(c: &mut Checks) {
    urls(c);
    mirror_rules(c);
    tls_hosts(c);
    lists(c);
    codes(c);
    classes(c);
    precedence(c);
    sources(c);
    transports(c);
    ca_errors(c);
}

fn strings(items: &[&str]) -> Vec<String> {
    items.iter().map(|s| s.to_string()).collect()
}

fn urls(c: &mut Checks) {
    for (given, stored) in [
        ("https://example.org/repo", "https://example.org/repo"),
        ("HTTPS://Example.ORG:443/Repo/", "https://example.org/Repo"),
        ("https://example.org", "https://example.org/"),
        ("https://example.org:8443/a/b", "https://example.org:8443/a/b"),
        ("https://10.0.2.2:8443/", "https://10.0.2.2:8443/"),
        ("https://[::1]:8443/r", "https://[::1]:8443/r"),
    ] {
        let got = repo_config::location(given);
        c.check(got.as_deref() == Ok(stored), &format!("https repo: {} is stored as {} ({:?})", given, stored, got));
        c.check(
            repo_config::location(stored).as_deref() == Ok(stored),
            &format!("https repo: the stored form {} reads back unchanged", stored),
        );
    }
    for (url, what) in [
        ("https://user@h/r", "user information"),
        ("https://h/r?x=1", "a query"),
        ("https://h/r#top", "a fragment"),
        ("https://h/a/./b", "a . segment"),
        ("https://h/a/../b", "a .. segment"),
        ("https://h/a//b", "an empty segment"),
        ("https://h:0/r", "port 0"),
        ("https:///r", "an empty host"),
        ("https://h/a%zz", "a bad escape"),
    ] {
        c.check(
            matches!(repo_config::location(url), Err(Refused::Invalid(_))),
            &format!("https repo: a URL with {} is refused", what),
        );
    }
    c.check(
        repo_config::is_https("HTTPS://h/") && !repo_config::is_https("http://h/") && !repo_config::is_https("/srv/https://x"),
        "https repo: is_https looks at the scheme only",
    );
    c.check(
        repo_config::is_remote("https://h/") && repo_config::is_remote("http://h/") && !repo_config::is_remote("/srv/r"),
        "https repo: is_remote is http:// or https://",
    );
    c.check(
        matches!(repo_config::directory("https://h/r"), Err(Refused::Unavailable(_))),
        "https repo: publisher directories refuse https:// (publishing stays local)",
    );
    c.check(
        matches!(repo_config::location("ftp://h/r"), Err(Refused::Invalid(m)) if m.contains("https://")),
        "https repo: another scheme is refused, naming https:// as accepted",
    );
}

fn mirror_rules(c: &mut Checks) {
    let url = "https://a.example/r";
    c.check(
        repo_config::mirrors(url, &strings(&["https://B.example/r/", "https://c.example:8443/x"]))
            == Ok(strings(&["https://b.example/r", "https://c.example:8443/x"])),
        "https mirrors: stored normalised, in the given order",
    );
    c.check(
        matches!(repo_config::mirrors(url, &strings(&["http://b.example/r"])), Err(Refused::Invalid(m)) if m.contains("https://")),
        "https mirrors: a plain-HTTP mirror of an https:// repository is refused (no mixed schemes)",
    );
    c.check(
        matches!(repo_config::mirrors(url, &strings(&["https://b/r", "http://c/r"])), Err(Refused::Invalid(_))),
        "https mirrors: one http:// mirror among https:// ones is refused",
    );
    c.check(
        matches!(repo_config::mirrors("http://a/r", &strings(&["https://b/r"])), Err(Refused::Invalid(m)) if m.contains("may not mix")),
        "https mirrors: an https:// mirror of an http:// repository is refused",
    );
    c.check(
        matches!(repo_config::mirrors(url, &strings(&["https://A.example/r/"])), Err(Refused::Invalid(_))),
        "https mirrors: the repository URL itself is refused",
    );
    c.check(
        matches!(repo_config::mirrors(url, &strings(&["/srv/mirror"])), Err(Refused::Invalid(_))),
        "https mirrors: a local directory is not a mirror",
    );
    let nine: Vec<String> = (0..9).map(|i| format!("https://m{}/r", i)).collect();
    c.check(repo_config::mirrors(url, &nine).is_err(), "https mirrors: 9 are refused");
}

/// Fix round 1 of PR #130 (R2): an `https://` host must be one sloptls can check
/// a certificate for (`ServerName::parse`), as the main URL, as a mirror and in a
/// stored list; the refusal names the host. The URL rules let through names
/// whose last label is all digits but which are no dotted IPv4 address; TLS reads
/// those as IPv4 and refuses them, so such a repository could never be reached.
/// `http://` keeps #129's rule (they are host names and go to DNS).
fn tls_hosts(c: &mut Checks) {
    for host in [
        "127.000.000.001",
        "1.2.3.4.5",
        "0x7f.0.0.1",
        "1.2.3",
        "01.2.3.4",
        "1.2.3.04",
        "256.1.1.1",
        "1.2.3.256",
        "example.123",
        "123",
        "a.b.0",
    ] {
        let url = format!("https://{}/r", host);
        let names = |r: &Result<String, Refused>| matches!(r, Err(e) if format!("{:?}", e).contains(host));
        c.check(names(&repo_config::location(&url)), &format!("https host: {} is refused, naming the host", url));
        c.check(
            names(&repo_config::mirror(&format!("https://{}:8443/m", host), true)),
            &format!("https host: the mirror https://{}:8443/m is refused, naming the host", host),
        );
        c.check(
            repo_config::mirrors("https://a.example/r", &strings(&[&url])).is_err(),
            &format!("https host: {} among the mirrors is refused", url),
        );
        let plain = format!("http://{}/r", host);
        c.check(
            repo_config::location(&plain).as_deref() == Ok(plain.as_str()),
            &format!("http host: {} keeps #129's rule (a host name for DNS)", plain),
        );
        let list = List { entries: vec![entry("secure", "https://h/r", &[], 1, Some(ca(1)))], retained: Vec::new() };
        let main = edited(&list, 0, |e| {
            e.insert("url".to_string(), Json::String(url.clone()));
        });
        c.check(List::parse(&main).is_err(), &format!("https host: a stored list with the URL {} is refused", url));
        let mirror = edited(&list, 0, |e| {
            e.insert("mirrors".to_string(), Json::Array(vec![Json::String(url.clone())]));
        });
        c.check(List::parse(&mirror).is_err(), &format!("https host: a stored list with the mirror {} is refused", url));
    }
    // What both accept: DNS names (a digit-only label other than the last is
    // fine), dotted IPv4 and bracketed IPv6 in the stored forms.
    for url in [
        "https://repo.example/r",
        "https://1.example/r",
        "https://a.1.example/r",
        "https://xn--bcher-kva.example/r",
        "https://0.0.0.0/r",
        "https://255.255.255.255/r",
        "https://10.0.2.2:8443/r",
        "https://[::1]/r",
        "https://[::]/r",
        "https://[2001:db8::1]:8443/r",
        "https://[1:2:3:4:5:6:7:8]/r",
    ] {
        c.check(
            repo_config::location(url).as_deref() == Ok(url)
                && repo_config::mirrors("https://a.example/r", &strings(&[url])).is_ok(),
            &format!("https host: {} is accepted as URL and mirror", url),
        );
    }
}

fn ca(n: u8) -> Ca {
    Ca { file: format!("c-{:032x}", n), sha256: [n; 32] }
}

fn entry(name: &str, url: &str, mirrors: &[&str], state: u8, ca: Option<Ca>) -> Entry {
    Entry {
        name: name.to_string(),
        url: url.to_string(),
        mirrors: strings(mirrors),
        ca,
        root_sha256: [state; 32],
        state: format!("s-{:032x}", state),
        state_sha256: [state ^ 0x33; 32],
        checked: 1_800_000_000,
        result: repo_config::OK.to_string(),
    }
}

/// The list text with entry `at`'s fields edited.
fn edited(list: &List, at: usize, f: impl FnOnce(&mut alloc::collections::BTreeMap<String, Json>)) -> Vec<u8> {
    let mut value = json::parse(&list.encode().unwrap()).unwrap();
    if let Json::Object(top) = &mut value {
        if let Some(Json::Array(items)) = top.get_mut("repositories") {
            if let Some(Json::Object(e)) = items.get_mut(at) {
                f(e);
            }
        }
    }
    json::to_string(&value).into_bytes()
}

fn lists(c: &mut Checks) {
    c.check(
        repo_config::valid_ca("c-0123456789abcdef0123456789abcdef")
            && !repo_config::valid_ca("s-0123456789abcdef0123456789abcdef")
            && !repo_config::valid_ca("c-0123456789ABCDEF0123456789abcdef")
            && !repo_config::valid_ca("c-0123456789abcdef0123456789abcde")
            && !repo_config::valid_ca("c-../../etc/passwd0123456789abcdef"),
        "ca file names: c- and 32 lowercase hex digits only",
    );
    let list = List {
        retained: Vec::new(),
        entries: vec![
            entry("secure", "https://h/r", &["https://m1/r"], 1, Some(ca(1))),
            entry("web", "http://w/r", &[], 2, None),
            entry("main", "/srv/main", &[], 3, None),
            entry("second", "https://h2/r", &[], 4, Some(ca(4))),
        ],
    };
    let bytes = list.encode().unwrap();
    let text = String::from_utf8(bytes.clone()).unwrap();
    c.check(text.starts_with("{\"format\":2,"), "https list: format 2 with the ca member (175.b: no new format, D-120)");
    c.check(
        text.contains(&format!(
            "\"ca\":{{\"file\":\"c-{:032x}\",\"sha256\":\"{}\"}}",
            1,
            "01".repeat(32)
        )) && text.matches("\"ca\":null").count() == 2,
        &format!("https list: ca is {{file, sha256}} for https:// and null otherwise: {}", text),
    );
    c.check(List::parse(&bytes).as_ref() == Ok(&list), "https list: reads back");
    c.check(list.encode().unwrap() == bytes, "https list: deterministic");
    // One https:// repository alone is format 2 as well (175.b).
    let only = List { entries: vec![entry("secure", "https://h/r", &[], 1, Some(ca(1)))], retained: Vec::new() };
    c.check(
        String::from_utf8(only.encode().unwrap()).unwrap().starts_with("{\"format\":2,"),
        "https list: one https:// repository is format 2",
    );
    // A list of format 2 (local only) still loads, unchanged.
    let local = List { entries: vec![entry("main", "/srv/main", &[], 3, None)], retained: Vec::new() };
    let v1 = local.encode().unwrap();
    c.check(
        v1.starts_with(b"{\"format\":2,") && List::parse(&v1).as_ref() == Ok(&local),
        "https list: format 2 (local directories only) still loads",
    );
    // An http:// list with "ca": null (D-118) still loads.
    let v2 = List { entries: vec![entry("web", "http://w/r", &["http://m/r"], 2, None)], retained: Vec::new() };
    let v2b = v2.encode().unwrap();
    c.check(
        String::from_utf8(v2b.clone()).unwrap().contains("\"ca\":null") && List::parse(&v2b).as_ref() == Ok(&v2),
        "https list: ca null on http:// (D-118) still loads",
    );
    let s = |t: &str| Json::String(t.to_string());
    let obj = |pairs: &[(&str, Json)]| Json::Object(pairs.iter().map(|(k, v)| (k.to_string(), v.clone())).collect());
    let good_file = s(&format!("c-{:032x}", 9));
    let good_sum = s(&"ab".repeat(32));
    // Hostile ca values on the https:// entry (0) and on the http:// one (1).
    let cases: Vec<(usize, Option<Json>, &str)> = vec![
        (0, Some(Json::Null), "an https:// entry without a CA file"),
        (0, None, "an https:// entry without the ca field"),
        (0, Some(s("/etc/ssl/ca.pem")), "a path"),
        (0, Some(Json::Bool(true)), "a boolean"),
        (0, Some(obj(&[("file", good_file.clone())])), "an object without sha256"),
        (0, Some(obj(&[("sha256", good_sum.clone())])), "an object without file"),
        (0, Some(obj(&[("file", good_file.clone()), ("sha256", good_sum.clone()), ("x", Json::Null)])), "an extra field"),
        (0, Some(obj(&[("file", s("c-../x")), ("sha256", good_sum.clone())])), "a file name with a path"),
        (0, Some(obj(&[("file", s("../c-00000000000000000000000000000000")), ("sha256", good_sum.clone())])), "a file outside the directory"),
        (0, Some(obj(&[("file", s(&format!("s-{:032x}", 9))), ("sha256", good_sum.clone())])), "a state file name"),
        (0, Some(obj(&[("file", s(&format!("C-{:032x}", 9))), ("sha256", good_sum.clone())])), "an upper-case prefix"),
        (0, Some(obj(&[("file", good_file.clone()), ("sha256", s(&"AB".repeat(32)))])), "an upper-case digest"),
        (0, Some(obj(&[("file", good_file.clone()), ("sha256", s("ab"))])), "a short digest"),
        (0, Some(obj(&[("file", Json::from_u64(1)), ("sha256", good_sum.clone())])), "a numeric file"),
        (0, Some(obj(&[("file", s(&format!("c-{:032x}", 4))), ("sha256", good_sum.clone())])), "another entry's CA file"),
        (1, Some(obj(&[("file", good_file.clone()), ("sha256", good_sum.clone())])), "a CA file on an http:// entry"),
        (2, Some(obj(&[("file", good_file.clone()), ("sha256", good_sum.clone())])), "a CA file on a local entry"),
    ];
    for (at, value, what) in cases {
        let text = edited(&list, at, |e| match value {
            Some(v) => {
                e.insert("ca".to_string(), v);
            }
            None => {
                e.remove("ca");
            }
        });
        c.check(List::parse(&text).is_err(), &format!("https list: {} is refused", what));
    }
    // An https:// entry with "ca": null is what no version writes: refused.
    let mut v1 = json::parse(&local.encode().unwrap()).unwrap();
    if let Json::Object(top) = &mut v1 {
        if let Some(Json::Array(items)) = top.get_mut("repositories") {
            if let Some(Json::Object(e)) = items.first_mut() {
                e.insert("url".to_string(), s("https://h/r"));
            }
        }
    }
    c.check(List::parse(json::to_string(&v1).as_bytes()).is_err(), "https list: an https:// URL with ca null is refused");
    // #124's format 2 shape (no mirrors, no ca) names local directories only:
    // an https:// URL there is refused like an http:// one (175.b).
    if let Json::Object(top) = &mut v1 {
        if let Some(Json::Array(items)) = top.get_mut("repositories") {
            if let Some(Json::Object(e)) = items.first_mut() {
                e.remove("mirrors");
                e.remove("ca");
            }
        }
    }
    c.check(
        List::parse(json::to_string(&v1).as_bytes()).is_err(),
        "https list: an https:// URL in #124's format 2 shape is refused",
    );
    // Format 3 (this branch before 175.b) is refused like any unknown number.
    let three = text.replacen("{\"format\":2,", "{\"format\":3,", 1);
    c.check(
        List::parse(three.as_bytes()) == Err("unsupported repository list format"),
        "https list: format 3 with ca values is refused as unsupported",
    );
    // Mixed-scheme mirrors in a stored list are refused like at repo add.
    let mixed = edited(&list, 0, |e| {
        e.insert("mirrors".to_string(), Json::Array(vec![s("http://m1/r")]));
    });
    c.check(List::parse(&mixed).is_err(), "https list: an http:// mirror of an https:// entry is refused");
    // A list with this repository's CA file is not encoded with a CA on http://.
    let mut wrong = list.clone();
    wrong.entries[1].ca = Some(ca(2));
    c.check(wrong.encode().is_err(), "https list: encode refuses a CA file on an http:// entry");
    let mut missing = list.clone();
    missing.entries[0].ca = None;
    c.check(missing.encode().is_err(), "https list: encode refuses an https:// entry without a CA file");
    let mut shared = list;
    shared.entries[3].ca = Some(ca(1));
    c.check(shared.encode().is_err(), "https list: two entries cannot share a CA file");
}

fn codes(c: &mut Checks) {
    let all = [
        (Tls::UnknownCa, "net-tls-unknown-ca"),
        (Tls::HostName, "net-tls-host-name"),
        (Tls::Expired, "net-tls-expired"),
        (Tls::NotYetValid, "net-tls-not-yet-valid"),
        (Tls::CaExpired, "net-tls-ca-expired"),
        (Tls::CaNotYetValid, "net-tls-ca-not-yet-valid"),
        (Tls::Certificate, "net-tls-certificate"),
        (Tls::Version, "net-tls-version"),
        (Tls::Truncated, "net-tls-truncated"),
        (Tls::Downgrade, "net-tls-downgrade"),
        (Tls::Other, "net-tls-other"),
    ];
    let mut texts: Vec<String> = Vec::new();
    for (t, code) in all {
        for (e, prefix) in [
            (Error::Transport(Role::Timestamp, FetchError::Network(Net::Tls(t))), "transport:timestamp:"),
            (Error::PackageTransport(FetchError::Network(Net::Tls(t))), "package-transport:"),
        ] {
            let text = repo_config::code(e);
            c.check(text == format!("{}{}", prefix, code), &format!("tls codes: {:?} is {}", t, text));
            c.check(repo_config::parse_code(&text) == Some(e), &format!("tls codes: {} reads back", text));
        }
        let described = repo_config::describe(Error::Transport(Role::Root, FetchError::Network(Net::Tls(t))));
        c.check(
            !described.contains('{') && !described.contains("Tls") && !texts.contains(&described),
            &format!("tls codes: {:?} has its own words: {}", t, described),
        );
        texts.push(described);
    }
    for bad in ["transport:root:net-tls-", "transport:root:net-tls", "transport:root:net-tls-Expired", "transport:root:net-tls-expired-", "package-transport:net-tls-bogus"] {
        c.check(repo_config::parse_code(bad).is_none(), &format!("tls codes: {:?} is refused", bad));
    }
    // #129's stored codes keep reading back; net-https's words now name the cause.
    let https = Error::Transport(Role::Timestamp, FetchError::Network(Net::Https));
    c.check(repo_config::code(https) == "transport:timestamp:net-https", "tls codes: net-https is unchanged");
    c.check(repo_config::describe(https).contains("no CA file"), "tls codes: net-https says the repository has no CA file");
}

fn failure(error: H) -> Failure {
    Failure { attempts: vec![(0, error)] }
}

fn cert(kind: ErrorKind, position: Position) -> H {
    H::Tls { error: TlsError::Certificate(CertError::new(kind, position)), handshake: true }
}

fn classes(c: &mut Checks) {
    let tls = |t| FetchError::Network(Net::Tls(t));
    let cases: Vec<(H, FetchError, &str)> = vec![
        (cert(ErrorKind::UnknownIssuer, Position::Received(0)), tls(Tls::UnknownCa), "an unknown CA"),
        (cert(ErrorKind::HostNameMismatch, Position::Received(0)), tls(Tls::HostName), "a wrong host name"),
        (cert(ErrorKind::Expired, Position::Received(0)), tls(Tls::Expired), "an expired server certificate"),
        (cert(ErrorKind::Expired, Position::Received(1)), tls(Tls::Expired), "an expired intermediate"),
        (cert(ErrorKind::Expired, Position::Anchor), tls(Tls::CaExpired), "an expired CA of the CA file"),
        (cert(ErrorKind::NotYetValid, Position::Received(0)), tls(Tls::NotYetValid), "a server certificate not yet valid"),
        (cert(ErrorKind::NotYetValid, Position::Anchor), tls(Tls::CaNotYetValid), "a CA not yet valid"),
        (cert(ErrorKind::NoSubjectAltName, Position::Received(0)), tls(Tls::Certificate), "no subjectAltName"),
        (cert(ErrorKind::BadSignature, Position::Received(0)), tls(Tls::Certificate), "a bad signature"),
        (H::Tls { error: TlsError::Fatal(Reason::OldVersion), handshake: true }, tls(Tls::Version), "a TLS 1.2 server"),
        (H::Tls { error: TlsError::PeerAlert(70), handshake: true }, tls(Tls::Version), "a protocol_version alert"),
        (H::Tls { error: TlsError::PeerAlert(40), handshake: true }, tls(Tls::Other), "a handshake_failure alert"),
        // Through PR #127: the server's alert read after a reset while the request
        // was sent (answer 145.b), and the client's refusal of a server that does not
        // confirm ALPN (138.a): failures of the server, not answers about the file.
        (H::Tls { error: TlsError::PeerAlert(80), handshake: false }, tls(Tls::Other), "an alert before a reset while sending"),
        (H::Tls { error: TlsError::Fatal(Reason::NoApplicationProtocol), handshake: true }, tls(Tls::Other), "no ALPN confirmed"),
        (H::Tls { error: TlsError::Truncated, handshake: false }, tls(Tls::Truncated), "a truncated response"),
        (H::Tls { error: TlsError::Truncated, handshake: true }, tls(Tls::Truncated), "a cut handshake"),
        (H::Tls { error: TlsError::Random, handshake: true }, FetchError::Io(5), "a failing random source (local)"),
        (H::Downgrade, tls(Tls::Downgrade), "a redirect from https:// to http://"),
        (H::HandshakeTimeout, FetchError::Network(Net::Timeout), "a handshake timeout"),
        (H::TlsName(ErrorKind::InvalidHostName), tls(Tls::Other), "a host TLS cannot name"),
        (H::NoTrustAnchors, FetchError::Network(Net::Https), "https:// without CA certificates"),
    ];
    for (error, expected, what) in cases {
        let got = repo_http::classify(&failure(error));
        c.check(got == expected, &format!("tls class: {} is {:?} ({:?})", what, expected, got));
    }
    // The words of a failure name the server and the library's reason (which
    // never contains certificate subjects, D-119).
    let urls = vec![Url::parse("https://a.example/r/f").unwrap()];
    let text = repo_http::describe(&urls, &failure(cert(ErrorKind::UnknownIssuer, Position::Received(0))));
    c.check(
        text.starts_with("a.example:443: unknown CA") && text.contains("check the CA file"),
        &format!("tls class: a refused certificate in words: {}", text),
    );
    let text = repo_http::describe(&urls, &failure(cert(ErrorKind::Expired, Position::Anchor)));
    c.check(
        text.contains("CA certificate") && text.contains("CA file") && text.contains("expired"),
        &format!("tls class: an expired CA of the CA file in words: {}", text),
    );
}

/// Owners' answer 187.a (2026-12-11, D-120 K): a refused certificate outranks
/// the failures that say a server could not be reached or misbehaved, whatever
/// the order of the servers; a 404 still comes first, and a wrong file, a file
/// above its bound or a local failure as the last attempt still decide. The same
/// order in `classify` (one download over several servers) and in `combine`
/// (several downloads of one fetch, as the main address and the mirrors are
/// asked apart under 170.b).
fn precedence(c: &mut Checks) {
    let tls = |t| FetchError::Network(Net::Tls(t));
    let refused = || cert(ErrorKind::UnknownIssuer, Position::Received(0));
    let others: Vec<(H, &str)> = vec![
        (H::Connect(111), "unreachable"),
        (H::ConnectTimeout, "a connect timeout"),
        (H::Resolve(spam::net::ResolveFailure { status: 1, errno: 0 }), "an unknown name"),
        (H::IdleTimeout, "an idle timeout"),
        (H::JobTimeout, "the overall limit"),
        (H::HandshakeTimeout, "a handshake timeout"),
        (H::Io(104), "a reset"),
        (H::Status(500), "a 500"),
        (H::Protocol(spam::http_response::ParseError::Truncated), "a broken response"),
        (H::TooManyRedirects, "too many redirects"),
        (H::Tls { error: TlsError::PeerAlert(40), handshake: true }, "another TLS failure"),
        (H::Tls { error: TlsError::PeerAlert(70), handshake: true }, "a protocol_version alert"),
        (H::Tls { error: TlsError::Truncated, handshake: true }, "a cut handshake"),
        (H::Tls { error: TlsError::PeerAlert(80), handshake: false }, "an alert before a reset while sending"),
        (H::Tls { error: TlsError::Fatal(Reason::NoApplicationProtocol), handshake: true }, "no ALPN confirmed"),
    ];
    for (other, what) in others {
        let first = Failure { attempts: vec![(0, refused()), (1, other.clone())] };
        let got = repo_http::classify(&first);
        c.check(got == tls(Tls::UnknownCa), &format!("187.a classify: refused, then {}: the certificate ({:?})", what, got));
        let second = Failure { attempts: vec![(0, other), (1, refused())] };
        let got = repo_http::classify(&second);
        c.check(got == tls(Tls::UnknownCa), &format!("187.a classify: {}, then refused: the certificate ({:?})", what, got));
    }
    let stays: Vec<(H, FetchError, &str)> = vec![
        (H::Status(404), FetchError::NotFound, "a 404"),
        (H::Status(410), FetchError::NotFound, "a 410"),
        (H::Mismatch, FetchError::Mismatch, "a wrong file"),
        (H::TooLarge, FetchError::TooLarge, "a file above its bound"),
        (H::Local(24), FetchError::Io(24), "a local failure"),
    ];
    for (other, expected, what) in stays {
        let got = repo_http::classify(&Failure { attempts: vec![(0, refused()), (1, other)] });
        c.check(got == expected, &format!("187.a classify: refused, then {}: {:?} ({:?})", what, expected, got));
    }
    c.check(
        repo_http::classify(&Failure { attempts: vec![(0, H::Status(404)), (1, refused())] }) == FetchError::NotFound,
        "187.a classify: a 404, then refused: still missing",
    );
    // Two refusals: the later one, as before (the last attempt decides).
    c.check(
        repo_http::classify(&Failure {
            attempts: vec![(0, refused()), (1, cert(ErrorKind::HostNameMismatch, Position::Received(0))), (2, H::Connect(111))],
        }) == tls(Tls::HostName),
        "187.a classify: two refusals and an unreachable server: the last refusal",
    );
    // A download that never started is not displaced (no refusal).
    c.check(
        repo_http::classify(&Failure { attempts: Vec::new() }) == FetchError::Io(repo_http::STOPPED),
        "187.a classify: no attempt stays stopped",
    );
    let failed = |e: FetchError, why: &str| (e, why.to_string());
    let connect = FetchError::Network(Net::Connect);
    type Case<'a> = (Vec<(FetchError, String)>, FetchError, &'a str);
    let cases: Vec<Case> = vec![
        (vec![failed(tls(Tls::UnknownCa), "a"), failed(connect, "b")], tls(Tls::UnknownCa), "refused, then unreachable"),
        (vec![failed(connect, "a"), failed(tls(Tls::Expired), "b")], tls(Tls::Expired), "unreachable, then refused"),
        (
            vec![failed(tls(Tls::HostName), "a"), failed(FetchError::Network(Net::Status(503)), "b")],
            tls(Tls::HostName),
            "refused, then a 503",
        ),
        (
            vec![failed(tls(Tls::UnknownCa), "a"), failed(FetchError::Network(Net::Tls(Tls::Other)), "b")],
            tls(Tls::UnknownCa),
            "refused, then another TLS failure",
        ),
        (vec![failed(tls(Tls::UnknownCa), "a"), failed(FetchError::NotFound, "b")], FetchError::NotFound, "refused, then missing"),
        (vec![failed(FetchError::NotFound, "a"), failed(tls(Tls::UnknownCa), "b")], FetchError::NotFound, "missing, then refused"),
        (vec![failed(tls(Tls::UnknownCa), "a"), failed(FetchError::Mismatch, "b")], FetchError::Mismatch, "refused, then a wrong file"),
        (vec![failed(tls(Tls::UnknownCa), "a"), failed(FetchError::Io(24), "b")], FetchError::Io(24), "refused, then a local failure"),
        (vec![failed(FetchError::Mismatch, "a"), failed(connect, "b")], connect, "a wrong file, then unreachable (no refusal)"),
    ];
    for (failures, expected, what) in cases {
        let (got, why) = repo_http::combine(failures);
        c.check(
            got == expected && why == "a; b",
            &format!("187.a combine: {}: {:?} ({:?}, {:?})", what, expected, got, why),
        );
    }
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
    let secure = entry("secure", "https://h/r", &["https://m1:8443/x"], 1, Some(ca(1)));
    let web = entry("web", "http://w/r", &[], 2, None);
    let local = entry("main", "/srv/main", &[], 3, None);
    let texts = |s: ArchiveSource<'_>| match s {
        ArchiveSource::Http(urls) => urls.iter().map(Url::to_text).collect::<Vec<_>>(),
        _ => Vec::new(),
    };
    c.check(
        texts(archive_source(&secure, &target("p/hello.slpkg")))
            == strings(&["https://h/r/p/hello.slpkg", "https://m1:8443/x/p/hello.slpkg"]),
        "https archive source: a relative path below the URL, then each mirror, all https://",
    );
    // Owners' answer of 2026-12-07 (D-118): archives come only from the
    // repository's own servers; a full URL of any scheme is refused in every kind
    // of repository, so an https:// repository can never be led to http:// or to
    // another host by its metadata.
    let unsupported = |s: ArchiveSource<'_>| matches!(s, ArchiveSource::Unsupported(m) if m.contains("full URL"));
    for (e, url, what) in [
        (&secure, "https://cdn.example/hello.slpkg", "an https:// URL in an https:// repository"),
        (&secure, "http://cdn.example/hello.slpkg", "an http:// URL in an https:// repository (no downgrade)"),
        (&web, "https://cdn.example/hello.slpkg", "an https:// URL in an http:// repository"),
        (&local, "https://cdn.example/hello.slpkg", "an https:// URL in a local repository"),
    ] {
        c.check(unsupported(archive_source(e, &target(url))), &format!("https archive source: {} is refused", what));
    }
}

fn transports(c: &mut Checks) {
    let anchors = || Some(Rc::new(TrustAnchors::default()));
    c.check(
        HttpRepository::new("https://h/r", &strings(&["https://m/r"]), anchors()).is_ok(),
        "https transport: an https:// repository with CA certificates",
    );
    c.check(
        HttpRepository::new("https://h/r", &[], None).err() == Some(FetchError::Refused),
        "https transport: an https:// repository without CA certificates is refused",
    );
    c.check(
        HttpRepository::new("http://h/r", &[], anchors()).err() == Some(FetchError::Refused),
        "https transport: CA certificates for an http:// repository are refused",
    );
    c.check(
        HttpRepository::new("https://h/r", &strings(&["http://m/r"]), anchors()).err() == Some(FetchError::Refused),
        "https transport: an http:// mirror of an https:// repository is refused",
    );
    c.check(
        HttpRepository::new("http://h/r", &strings(&["https://m/r"]), None).err() == Some(FetchError::Refused),
        "https transport: an https:// mirror of an http:// repository is refused",
    );
    c.check(
        matches!(RepoTransport::open("https://h/r", &[], anchors()), Ok(RepoTransport::Http(_))),
        "https transport: https:// selects the network transport",
    );
    c.check(
        matches!(RepoTransport::open("https://h/r", &[], None), Err(FetchError::Refused)),
        "https transport: an https:// repository never opens without CA certificates",
    );
    c.check(
        matches!(RepoTransport::open("/srv/main", &[], anchors()), Err(FetchError::Refused)),
        "https transport: CA certificates for a local directory are refused",
    );
}

fn ca_errors(c: &mut Checks) {
    let at = repos::ca_error(&AnchorError { kind: AnchorErrorKind::BadBase64, line: 17 });
    c.check(at.starts_with("line 17: ") && at.contains("base64"), &format!("ca file: an error names its line: {}", at));
    let whole = repos::ca_error(&AnchorError { kind: AnchorErrorKind::NoCertificates, line: 0 });
    c.check(!whole.contains("line") && whole.contains("no certificate"), &format!("ca file: a whole-file error: {}", whole));
    let none = repos::ca_error(&AnchorError { kind: AnchorErrorKind::NoUsableCertificate(ErrorKind::BadSignature), line: 0 });
    c.check(none.contains("no certificate") && none.contains("can be used"), &format!("ca file: no usable certificate: {}", none));
    c.check(repos::MAX_CA == 4 * 1024 * 1024, "ca file: at most sloptls's 4 MiB");
}
