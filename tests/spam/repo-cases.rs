//! Stage 8 #9 part 1 (D-091): repository metadata parsing, thresholds, the update
//! workflow's defined results (acceptance criterion 9), trusted state, the local
//! transport, package trust (decision 2) and repository selection (decision 7).
use super::repo_fixture::{self as fx, Keys, Release, Repo, DAY, NAME, NOW, T0};
use super::Checks;
use alloc::{
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    json::{self, Json},
    package,
    repo_metadata::{
        self, hex, Document, Error, Location, MetaRef, Role, Root, Snapshot, Target, Targets, Timestamp,
        MAX_SIGNATURES, MAX_SNAPSHOT, MAX_TARGETS, MAX_TIMESTAMP,
    },
    repo_sign::{self, Envelope},
    repo_trust::{self, TrustedState, CLOCK_SKEW},
    repository::{self, FetchError, LocalDirectory, Transport},
};

pub(super) fn run(c: &mut Checks) {
    let keys = Keys::new();
    documents(c, &keys);
    recipes(c, &keys);
    architectures(c, &keys);
    envelopes(c, &keys);
    thresholds(c, &keys);
    workflow(c, &keys);
    rollback(c, &keys);
    rotation(c, &keys);
    persistence(c, &keys);
    references(c, &keys);
    equal_versions(c, &keys);
    recovery(c, &keys);
    walks(c, &keys);
    clock(c, &keys);
    state(c, &keys);
    state_formats(c, &keys);
    packages(c, &keys);
    mutations(c, &keys);
    local(c, &keys);
}

fn error(result: &Result<TrustedState, Error>) -> Option<Error> {
    result.as_ref().err().copied()
}

/// A trusted state bootstrapped from the hash of root v1 and updated once.
fn trusted(_keys: &Keys, repo: &mut Repo) -> TrustedState {
    let state = repo_trust::bootstrap(NAME, &fx::anchor(repo, 1), repo, NOW).unwrap();
    fx::updated(&state, repo, NOW).unwrap()
}

// ------------------------------------------------------------------ documents

/// Sets (or removes, with `None`) the member at `path`; numeric parts index arrays.
fn edit(text: &str, path: &[&str], value: Option<Json>) -> String {
    fn walk(node: &mut Json, path: &[&str], value: Option<Json>) {
        let Some((first, rest)) = path.split_first() else {
            return;
        };
        match node {
            Json::Object(members) if rest.is_empty() => {
                match value {
                    Some(v) => members.insert(first.to_string(), v),
                    None => members.remove(*first),
                };
            }
            Json::Object(members) => {
                if let Some(child) = members.get_mut(*first) {
                    walk(child, rest, value);
                }
            }
            Json::Array(items) => {
                let i: usize = first.parse().unwrap();
                if rest.is_empty() {
                    match value {
                        Some(v) if i == items.len() => items.push(v),
                        Some(v) => items[i] = v,
                        None => {
                            items.remove(i);
                        }
                    }
                } else {
                    walk(&mut items[i], rest, value);
                }
            }
            _ => {}
        }
    }
    let mut root = json::parse(text.as_bytes()).unwrap();
    walk(&mut root, path, value);
    json::to_string(&root)
}

fn s(text: &str) -> Option<Json> {
    Some(Json::String(text.to_string()))
}

fn n(text: &str) -> Option<Json> {
    Some(Json::Number(json::Number::parse(text).unwrap()))
}

fn malformed<T: Document>(c: &mut Checks, text: &str, cases: &[(&[&str], Option<Json>, &str)]) {
    for (path, value, what) in cases {
        let changed = edit(text, path, value.clone());
        c.check(
            T::parse(&changed).err() == Some(Error::Malformed(T::ROLE)),
            &format!("repo: {} document {} is Malformed", T::ROLE.name(), what),
        );
    }
}

fn common_cases(role: Role) -> Vec<(&'static [&'static str], Option<Json>, &'static str)> {
    let other = if role == Role::Snapshot { "targets" } else { "snapshot" };
    vec![
        (&["type"][..], s(other), "with another role's type"),
        (&["spec"], n("2"), "of an unknown spec"),
        (&["version"], n("0"), "with version 0"),
        (&["version"], n("-1"), "with a negative version"),
        (&["version"], s("1"), "with a string version"),
        (&["version"], n("1.0"), "with a fractional version"),
        (&["version"], n("18446744073709551616"), "with a version beyond 64 bits"),
        (&["issued"], n("1800002592000"), "issued after expiry"),
        (&["repository"], s("../x"), "with an invalid repository name"),
        (&["repository"], s(""), "with an empty repository name"),
        (&["expires"], None, "without expires"),
        (&["mirror"], s("x"), "with an unknown field"),
    ]
}

fn documents(c: &mut Checks, keys: &Keys) {
    let mut repo = Repo::default();
    let root = fx::standard_root(keys, 1);
    let release = Release::new(3, fx::packages(keys, &mut repo));
    let targets = release.targets_doc();
    let snapshot = Snapshot {
        header: fx::header(3, T0, T0 + DAY),
        targets: MetaRef::describe(3, b"targets"),
    };
    let timestamp = Timestamp {
        header: fx::header(3, T0, T0 + DAY),
        snapshot: MetaRef::describe(3, b"snapshot"),
    };
    let texts = [
        root.document().unwrap(),
        timestamp.document().unwrap(),
        snapshot.document().unwrap(),
        targets.document().unwrap(),
    ];
    c.check(Root::parse(&texts[0]).as_ref() == Ok(&root), "repo: root document round trip");
    c.check(Timestamp::parse(&texts[1]).as_ref() == Ok(&timestamp), "repo: timestamp document round trip");
    c.check(Snapshot::parse(&texts[2]).as_ref() == Ok(&snapshot), "repo: snapshot document round trip");
    c.check(Targets::parse(&texts[3]).as_ref() == Ok(&targets), "repo: targets document round trip");
    c.check(
        texts.iter().all(|t| json::to_string(&json::parse(t.as_bytes()).unwrap()) == *t),
        "repo: documents are deterministic compact JSON",
    );
    let issued_after = format!("{}", T0 + 400 * DAY);
    for (role, text) in [Role::Root, Role::Timestamp, Role::Snapshot, Role::Targets].iter().zip(&texts) {
        let mut cases = common_cases(*role);
        for case in cases.iter_mut() {
            if case.2 == "issued after expiry" {
                case.1 = n(&issued_after);
            }
        }
        match role {
            Role::Root => malformed::<Root>(c, text, &cases),
            Role::Timestamp => malformed::<Timestamp>(c, text, &cases),
            Role::Snapshot => malformed::<Snapshot>(c, text, &cases),
            Role::Targets => malformed::<Targets>(c, text, &cases),
        }
    }
    let k = |i: usize| Json::String(hex(&keys.key(i)));
    let many_keys = Some(Json::Array((0..33).map(|i| Json::String(format!("{:064x}", i + 1))).collect()));
    malformed::<Root>(
        c,
        &texts[0],
        &[
            (&["roles", "root", "threshold"], n("0"), "with threshold 0"),
            (&["roles", "root", "threshold"], n("4"), "with a threshold above its key count"),
            (&["roles", "timestamp", "keys"], Some(Json::Array(vec![])), "with a role without keys"),
            (&["roles", "targets", "keys"], Some(Json::Array(vec![k(5), k(5)])), "with a duplicate role key"),
            (&["roles", "snapshot", "keys", "0"], s(&hex(&keys.key(4)).to_uppercase()), "with an uppercase key"),
            (&["roles", "snapshot", "keys", "0"], s(&hex(&keys.key(4))[2..]), "with a short key"),
            (&["roles", "targets"], None, "without the targets role"),
            (&["roles", "mirror"], Some(Json::Object(Default::default())), "with an unknown role"),
            (&["roles", "root", "keys"], many_keys, "with 33 keys in a role"),
            (&["roles", "root", "extra"], n("1"), "with an unknown role field"),
        ],
    );
    let meta_cases = |field: &'static str, max: usize| -> Vec<(&'static [&'static str], Option<Json>, &'static str)> {
        vec![
            (if field == "snapshot" { &["snapshot", "length"][..] } else { &["targets", "length"][..] }, n("0"), "listing length 0"),
            (if field == "snapshot" { &["snapshot", "length"][..] } else { &["targets", "length"][..] }, Some(Json::from_u64(max as u64 + 1)), "listing a file above its bound"),
            (if field == "snapshot" { &["snapshot", "sha256"][..] } else { &["targets", "sha256"][..] }, s("xyz"), "listing a malformed digest"),
            (if field == "snapshot" { &["snapshot", "version"][..] } else { &["targets", "version"][..] }, n("0"), "listing version 0"),
            (if field == "snapshot" { &["snapshot", "url"][..] } else { &["targets", "url"][..] }, s("x"), "listing an unknown field"),
        ]
    };
    malformed::<Timestamp>(c, &texts[1], &meta_cases("snapshot", MAX_SNAPSHOT));
    malformed::<Snapshot>(c, &texts[2], &meta_cases("targets", MAX_TARGETS));
    let entry = json::parse(texts[3].as_bytes()).unwrap();
    let first = entry.get("packages").and_then(Json::as_array).unwrap()[0].clone();
    let nine_keys = Some(Json::Array((0..9).map(k).collect()));
    malformed::<Targets>(
        c,
        &texts[3],
        &[
            (&["packages", "0", "name"], s("-bad"), "with an invalid package name"),
            (&["packages", "0", "version"], s("1..2"), "with an invalid version"),
            (&["packages", "0", "url"], s("../escape.slpkg"), "with a parent-directory location"),
            (&["packages", "0", "url"], s("/absolute.slpkg"), "with an absolute path location"),
            (&["packages", "0", "url"], s("ftp://host/x.slpkg"), "with an unsupported URL scheme"),
            (&["packages", "0", "url"], s("http://host"), "with a URL without a path"),
            (&["packages", "0", "url"], s("http://host/a b.slpkg"), "with a space in a URL"),
            (&["packages", "0", "length"], n("0"), "with length 0"),
            (&["packages", "0", "length"], Some(Json::from_u64(package::MAX_PACKAGE as u64 + 1)), "with a length above the archive bound"),
            (&["packages", "0", "sha256"], s(&"a".repeat(63)), "with a short digest"),
            (&["packages", "0", "keys"], Some(Json::Array(vec![])), "without publisher keys"),
            (&["packages", "0", "keys"], nine_keys, "with nine publisher keys"),
            (&["packages", "0", "architecture"], Some(Json::Array(vec![])), "without architectures"),
            (&["packages", "0", "architecture"], Some(Json::Array(vec![Json::String("x86 64".to_string())])), "with an invalid architecture"),
            (&["packages", "0", "runtime"], Some(Json::Array(vec![Json::String(String::new())])), "with an empty dependency"),
            (&["packages", "0", "provides"], Some(Json::Array(vec![Json::String("a\u{1}".to_string())])), "with a control character in provides"),
            (&["packages", "0", "conflicts"], None, "without conflicts"),
            (&["packages", "0", "description"], None, "without a description"),
            (&["packages", "0", "description"], s(""), "with an empty description"),
            (&["packages", "0", "description"], s("a\u{7}b"), "with a control character in the description"),
            (&["packages", "0", "description"], Some(Json::String("d".repeat(4097))), "with a description above 4,096 bytes"),
            (&["packages", "0", "description"], n("5"), "with a non-string description"),
            (&["packages", "0", "mirror"], s("x"), "with an unknown entry field"),
            (&["packages", "1"], Some(first), "with a duplicate name, version and architecture"),
        ],
    );
    for (kind, what) in [
        (None, "a missing kind"),
        (n("5"), "a non-string kind"),
        (s(""), "an empty kind"),
        (s("re cipe"), "a kind with a space"),
    ] {
        let changed = edit(&texts[3], &["packages", "1", "kind"], kind);
        c.check(Targets::parse(&changed).err() == Some(Error::Malformed(Role::Targets)), &format!("repo: targets entry with {} is Malformed", what));
    }
    // Owner decision (D-091): entries of a kind this version does not read are skipped.
    let recipe = edit(&texts[3], &["packages", "1", "kind"], s("recipe"));
    let parsed = Targets::parse(&recipe);
    c.check(
        parsed.as_ref().map(|t| (t.packages.len(), t.unread.len(), t.unread[0].kind.as_str(), t.unread[0].name.as_deref()))
            == Ok((1, 1, "recipe", Some("fixture"))),
        "repo: a recipe entry is skipped and the rest of the targets file is read",
    );
    c.check(
        parsed.as_ref().map(|t| Targets::parse(&t.document().unwrap()).as_ref() == Ok(t)) == Ok(true),
        "repo: a targets document with a skipped entry re-writes and parses back equal",
    );
    let unknown = edit(&texts[3], &["packages", "1"], Some(json::parse(b"{\"kind\":\"binary\",\"blob\":[1,2]}").unwrap()));
    c.check(
        Targets::parse(&unknown).map(|t| (t.packages.len(), t.unread.len(), t.unread[0].name.clone())) == Ok((1, 1, None)),
        "repo: an unknown kind with unknown fields is skipped",
    );
    let wrong_name = edit(&recipe, &["packages", "1", "name"], s("-bad"));
    c.check(
        Targets::parse(&wrong_name).map(|t| t.unread[0].name.clone()) == Ok(None),
        "repo: a skipped entry's invalid name is not recorded",
    );
    c.check(texts[3].contains("\"kind\":\"package\""), "repo: binary package entries carry kind package");
    let url = edit(&texts[3], &["packages", "0", "url"], s("https://example.org/pkg/fixture-1.0.0.slpkg"));
    let parsed = Targets::parse(&url);
    c.check(
        parsed.as_ref().map(|t| t.packages[0].location()) == Ok(Location::Url("https://example.org/pkg/fixture-1.0.0.slpkg")),
        "repo: targets accept an absolute HTTPS archive URL",
    );
    let mut aarch = targets.clone();
    let mut other = aarch.packages[0].clone();
    other.architecture = vec!["aarch64".to_string()];
    aarch.packages.push(other);
    c.check(Targets::parse(&aarch.document().unwrap()).is_ok(), "repo: one version may have entries for disjoint architectures");
    c.check(
        targets.versions("fixture").iter().map(|t| t.version.as_str()).collect::<Vec<_>>() == ["1.2.3", "1.0.0"],
        "repo: versions are listed newest first",
    );
    let mut bad = root.clone();
    bad.root.threshold = 0;
    c.check(bad.document() == Err(Error::Malformed(Role::Root)), "repo: generation refuses an invalid document");
    c.check(Targets::parse("[]").err() == Some(Error::Malformed(Role::Targets)), "repo: a non-object document is Malformed");
    c.check(Targets::parse("{").err() == Some(Error::Malformed(Role::Targets)), "repo: invalid JSON document is Malformed");
}

// ------------------------------------------------------------------ architecture overlap

extern "C" {
    fn clock_gettime(clock: i32, out: *mut sloplibc::ffi::Timespec) -> i32;
}

/// Monotonic milliseconds (CLOCK_MONOTONIC = 1).
fn millis() -> u64 {
    let mut t = sloplibc::ffi::Timespec { tv_sec: 0, tv_nsec: 0 };
    // SAFETY: `t` is a writable timespec of the C ABI's layout.
    if unsafe { clock_gettime(1, &mut t) } != 0 {
        return 0;
    }
    t.tv_sec as u64 * 1000 + t.tv_nsec as u64 / 1_000_000
}

/// Parses a targets document with `entries` (bypassing the writer's own check) and
/// the skipped entries `unread` (JSON texts) appended.
fn parse_entries(base: &Targets, entries: &[Target], unread: &[&str]) -> Result<Targets, Error> {
    let mut t = base.clone();
    t.packages = entries.to_vec();
    t.unread = Vec::new();
    let mut value = t.to_json();
    if let Json::Object(members) = &mut value {
        if let Some(Json::Array(items)) = members.get_mut("packages") {
            items.extend(unread.iter().map(|u| json::parse(u.as_bytes()).unwrap()));
        }
    }
    Targets::parse(&json::to_string(&value))
}

/// Review of PR #109 (P2): for one name and version (versions compared as versions),
/// the architecture sets of all `package` entries are pairwise disjoint, and `any`
/// overlaps every architecture, `any` included.
fn architectures(c: &mut Checks, keys: &Keys) {
    let mut repo = Repo::default();
    let packages = fx::packages(keys, &mut repo);
    let base = Release::new(1, packages.clone()).targets_doc();
    let entry = |version: &str, arch: &[&str]| {
        let mut t = packages[0].clone();
        t.version = version.to_string();
        t.architecture = arch.iter().map(|a| a.to_string()).collect();
        t
    };
    let malformed = Err(Error::Malformed(Role::Targets));
    let cases: Vec<(Vec<Target>, bool, &str)> = vec![
        (vec![entry("1.0.0", &["any"]), entry("1.0.0", &["x86_64"])], false, "any before x86_64"),
        (vec![entry("1.0.0", &["x86_64"]), entry("1.0.0", &["any"])], false, "x86_64 before any"),
        (vec![entry("1.0.0", &["aarch64", "x86_64"]), entry("1.0.0", &["any"])], false, "any after a two-architecture entry"),
        (vec![entry("1.0.0", &["any"]), entry("1.0.0", &["any"])], false, "any twice"),
        (vec![entry("1.0.0", &["x86_64"]), entry("1.0.0", &["aarch64"]), entry("1.0.0", &["riscv64", "x86_64"])], false, "the first and third entry overlapping"),
        (vec![entry("1.0.0", &["x86_64"]), entry("1.0.0", &["any"]), entry("1.0.0", &["aarch64"])], false, "any between two concrete entries"),
        (vec![entry("1.0.0", &["any", "x86_64"])], false, "one entry listing any and x86_64"),
        (vec![entry("1.0.0", &["x86_64", "any"])], false, "one entry listing x86_64 and any"),
        (vec![entry("1.0.0", &["x86_64", "x86_64"])], false, "one entry listing x86_64 twice"),
        (vec![entry("1.0.0+a", &["x86_64"]), entry("1.0.0+b", &["x86_64"])], false, "versions equal but for build metadata"),
        (vec![entry("1.0.0+a", &["any"]), entry("1.0.0", &["aarch64"])], false, "any against a build-metadata twin"),
        (vec![entry("1.0.0", &["x86_64"]), entry("1.0.0", &["aarch64"]), entry("1.0.0", &["riscv64"])], true, "three disjoint architectures"),
        (vec![entry("1.0.0", &["x86_64", "aarch64"]), entry("1.0.0", &["riscv64"])], true, "disjoint multi-architecture entries"),
        (vec![entry("1.0.0", &["any"]), entry("1.2.3", &["x86_64"])], true, "any and x86_64 for different versions"),
        (vec![entry("1.0.0+a", &["x86_64"]), entry("1.0.0+b", &["aarch64"])], true, "build-metadata twins for disjoint architectures"),
        (vec![entry("1.0.0", &["any"])], true, "a single any entry"),
    ];
    for (entries, ok, what) in &cases {
        let got = parse_entries(&base, entries, &[]);
        let expected_ok = got.as_ref().map(|t| t.packages.len()) == Ok(entries.len());
        c.check(
            if *ok { expected_ok } else { got == malformed },
            &format!("repo: targets with {} {} (got {:?})", what, if *ok { "are accepted" } else { "are Malformed" }, got.as_ref().map(|t| t.packages.len())),
        );
    }
    let mut other = entry("1.0.0", &["x86_64"]);
    other.name = "other".to_string();
    c.check(
        parse_entries(&base, &[entry("1.0.0", &["any"]), other], &[]).is_ok(),
        "repo: any for one name does not overlap another name",
    );
    // The writer refuses what the reader refuses.
    let mut overlap = base.clone();
    overlap.packages = vec![entry("1.0.0", &["any"]), entry("1.0.0", &["x86_64"])];
    c.check(overlap.document() == malformed.clone().map(|_: Targets| String::new()), "repo: the writer refuses overlapping architectures");
    c.check(
        repo_sign::sign(&overlap, &[fx::seed(5)]) == Err(Error::Malformed(Role::Targets)),
        "repo: signing refuses a targets document with overlapping architectures",
    );
    // Skipped entries (kinds this version does not read) take no part in the rule:
    // they are never installable, so they cannot shadow a package entry.
    let recipe = r#"{"kind":"recipe","name":"fixture","version":"1.0.0","architecture":["x86_64"]}"#;
    let mixed = parse_entries(&base, &[entry("1.0.0", &["x86_64"])], &[recipe, recipe]);
    c.check(
        mixed.as_ref().map(|t| (t.packages.len(), t.unread.len())) == Ok((1, 2)),
        "repo: a skipped recipe with the same name, version and architecture is no overlap",
    );
    if let Ok(t) = &mixed {
        let picked = repository::select(&[repository::Source::Verified(t)], "fixture", "x86_64");
        c.check(
            matches!(&picked, repository::Selection::Found(0, v) if v.len() == 1),
            "repo: selection next to a skipped twin returns the one package entry",
        );
    }
    // Parse level at 256 entries of one name and version, each its own
    // architecture: accepted; with the last overlapping the first: refused. (A whole
    // 16,384-entry document is not parsed here: sloplibc's allocator walks every
    // block on each allocation, so building and parsing one is quadratic in the
    // entries whatever this check does; see STATUS.md.)
    let many: Vec<Target> = (0..256).map(|i| entry("1.0.0", &[format!("a{}", i).as_str()])).collect();
    let mut clash = many.clone();
    clash.last_mut().unwrap().architecture = vec!["a0".to_string()];
    c.check(parse_entries(&base, &many, &[]).map(|t| t.packages.len()) == Ok(256), "repo: 256 disjoint entries of one version are accepted");
    c.check(parse_entries(&base, &clash, &[]) == malformed, "repo: 256 entries with the last overlapping the first are refused");
    // The check itself at the format's 16,384 entries, in bounded time: a pairwise
    // comparison would make 134 million comparisons.
    let version = spam::version::Version::parse("1.0.0").unwrap();
    let names: Vec<String> = (0..repo_metadata::MAX_PACKAGES).map(|i| format!("a{}", i)).collect();
    let first = vec!["a0".to_string()];
    let any = vec!["any".to_string()];
    let start = millis();
    let disjoint = repo_metadata::disjoint_architectures(names.iter().map(|a| ("fixture", &version, core::slice::from_ref(a))));
    let last_clashes = repo_metadata::disjoint_architectures(
        names.iter().take(repo_metadata::MAX_PACKAGES - 1).map(|a| ("fixture", &version, core::slice::from_ref(a))).chain([("fixture", &version, first.as_slice())]),
    );
    let last_any = repo_metadata::disjoint_architectures(
        names.iter().take(repo_metadata::MAX_PACKAGES - 1).map(|a| ("fixture", &version, core::slice::from_ref(a))).chain([("fixture", &version, any.as_slice())]),
    );
    let took = millis() - start;
    c.check(disjoint && !last_clashes && !last_any, "repo: the architecture rule over 16,384 entries (disjoint; last equal to first; last any)");
    c.check(took < ARCHITECTURE_BOUND_MS, &format!("repo: three 16,384-entry architecture checks within {} ms (took {} ms)", ARCHITECTURE_BOUND_MS, took));
}

fn recipes(c: &mut Checks, keys: &Keys) {
    let mut repo = Repo::default();
    let mut doc = Release::new(1, fx::packages(keys, &mut repo)).targets_doc();
    let r = repo_metadata::RecipeTarget {
        name: "fixture".to_string(),
        version: "1.0.0".to_string(),
        architecture: "x86_64".to_string(),
        length: 123,
        sha256: [7; 32],
        keys: vec![[8; 32]],
    };
    doc.packages.truncate(1);
    doc.recipes.push(r.clone());
    let raw = doc.document().unwrap();
    c.check(Targets::parse(&raw).as_ref() == Ok(&doc), "recipe target: deterministic round trip");
    c.check(doc.recipe_for("fixture", "1.0.0", "x86_64") == Some(&r)
        && doc.recipe_for("fixture", "1.0.0", "aarch64").is_none()
        && doc.recipe_for("fixture", "1.0.1", "x86_64").is_none(), "recipe target: exact lookup");
    malformed::<Targets>(c, &raw, &[
        (&["packages","1","version"], s("1..2"), "invalid recipe version"),
        (&["packages","1","name"], s("../bad"), "invalid recipe name"),
        (&["packages","1","length"], n("0"), "empty recipe"),
        (&["packages","1","length"], n("134217729"), "oversized recipe"),
        (&["packages","1","url"], s("../archive"), "recipe path traversal"),
        (&["packages","1","sha256"], s(&hex(&[9; 32])), "recipe digest differs from path"),
        (&["packages","1","keys"], None, "missing recipe publisher keys"),
        (&["packages","1","keys","1"], s(&hex(&[8; 32])), "duplicate recipe publisher key"),
        (&["packages","1","architecture","1"], s("aarch64"), "multiple recipe targets"),
        (&["packages","1","extra"], n("1"), "unknown recipe member"),
        (&["packages","1","recipe_format"], n("0"), "invalid recipe format"),
    ]);
    let future = edit(&raw, &["packages", "1", "recipe_format"], n("2"));
    c.check(Targets::parse(&future).is_ok_and(|t| t.recipes.is_empty() && t.unread.len() == 1
        && t.document().as_ref() == Ok(&future)), "recipe target: future format stays opaque");
    let mut other = r.clone();
    other.architecture = "aarch64".to_string();
    doc.recipes.push(other);
    c.check(doc.document().is_ok(), "recipe target: distinct architectures");
    doc.recipes[1].architecture = "any".to_string();
    c.check(repo_sign::sign(&doc, &[fx::seed(5)]) == Err(Error::Malformed(Role::Targets)),
        "recipe target: signing refuses overlapping architectures");
    doc.recipes[1].architecture = r.architecture;
    doc.recipes[1].version = "1.0.0+build".to_string();
    c.check(doc.document().is_err(), "recipe target: build metadata cannot hide duplicate");
}

/// Measured 2026-12-07 for the three 16,384-entry checks under Rosetta: 18 ms
/// (sort-based) against 9,055 ms for a correct but pairwise check (about 400 million
/// comparisons). QEMU TCG is about ten times slower than Rosetta here.
const ARCHITECTURE_BOUND_MS: u64 = 1_000;

// ------------------------------------------------------------------ envelopes

fn envelopes(c: &mut Checks, keys: &Keys) {
    let doc = Timestamp {
        header: fx::header(1, T0, T0 + DAY),
        snapshot: MetaRef::describe(1, b"snapshot"),
    };
    let bytes = fx::sign(&doc, &[3]);
    let envelope = Envelope::parse(&bytes, Role::Timestamp).unwrap();
    c.check(envelope.document == doc.document().unwrap(), "repo: envelope carries the exact document text");
    c.check(envelope.to_bytes() == bytes, "repo: envelope re-encodes to the same bytes");
    c.check(bytes.ends_with(b"}\n"), "repo: metadata files end with a newline");
    let sig = hex(&envelope.signatures[0].sig);
    let key = hex(&envelope.signatures[0].key);
    let text = core::str::from_utf8(&bytes).unwrap().to_string();
    let doc_json = Json::String(envelope.document.clone());
    let cases: Vec<(Vec<u8>, &str)> = vec![
        (Vec::new(), "empty input"),
        (b"not json".to_vec(), "not JSON"),
        (b"[]".to_vec(), "an array"),
        (text.replacen("{\"signatures\"", "{\"extra\":1,\"signatures\"", 1).into_bytes(), "an extra field"),
        (format!("{{\"signatures\":[],\"signed\":{}}}", 5).into_bytes(), "a non-string document"),
        (format!("{{\"signatures\":{{}},\"signed\":{}}}", json::to_string(&doc_json)).into_bytes(), "signatures as an object"),
        (format!("{{\"signatures\":[{{\"key\":\"{}\"}}],\"signed\":{}}}", key, json::to_string(&doc_json)).into_bytes(), "a signature without sig"),
        (text.replace(&sig, &sig[2..]).into_bytes(), "a short signature"),
        (text.replace(&key, &key.to_uppercase()).into_bytes(), "an uppercase key"),
        (text.replace(&key, &format!("{}00", key)).into_bytes(), "a long key"),
        ({
            let mut b = bytes.clone();
            b.insert(1, 0xff);
            b
        }, "non-UTF-8 bytes"),
        ({
            let mut b = bytes.clone();
            b.resize(MAX_TIMESTAMP + 1, b' ');
            b
        }, "a file above the role's bound"),
        ({
            let entry = format!("{{\"key\":\"{}\",\"sig\":\"{}\"}}", key, sig);
            let list = vec![entry; MAX_SIGNATURES + 1].join(",");
            format!("{{\"signatures\":[{}],\"signed\":{}}}", list, json::to_string(&doc_json)).into_bytes()
        }, "65 signatures"),
    ];
    for (input, what) in cases {
        c.check(
            Envelope::parse(&input, Role::Timestamp).err() == Some(Error::Malformed(Role::Timestamp)),
            &format!("repo: envelope with {} is Malformed", what),
        );
    }
    let two = repo_sign::add_signature(&bytes, Role::Timestamp, &fx::seed(8)).unwrap();
    let parsed = Envelope::parse(&two, Role::Timestamp).unwrap();
    c.check(
        parsed.signatures.len() == 2 && parsed.signed_by(Role::Timestamp, &keys.key(8)) && parsed.signed_by(Role::Timestamp, &keys.key(3)),
        "repo: add_signature appends a second valid signature",
    );
    c.check(
        repo_sign::add_signature(&two, Role::Timestamp, &fx::seed(8)).err() == Some(Error::Malformed(Role::Timestamp)),
        "repo: a key cannot sign the same file twice",
    );
    c.check(
        repo_sign::sign(&doc, &[fx::seed(3), fx::seed(3)]).err() == Some(Error::Malformed(Role::Timestamp)),
        "repo: generation refuses a repeated signing key",
    );
    let message = repo_sign::message(Role::Timestamp, &envelope.document);
    let mut expected = b"Slopinux repository metadata v1\0timestamp\0".to_vec();
    expected.extend_from_slice(&package::sha256(envelope.document.as_bytes()));
    c.check(message == expected, "repo: signed message is domain, role and SHA-256 of the document");
}

// ------------------------------------------------------------------ thresholds

fn thresholds(c: &mut Checks, keys: &Keys) {
    let doc = fx::Release::new(1, Vec::new()).targets_doc();
    let role = |idx: &[usize], t: u64| keys.role(idx, t);
    let signed = |signers: &[usize]| Envelope::parse(&fx::sign(&doc, signers), Role::Targets).unwrap();
    let both = signed(&[5, 6]);
    let one = signed(&[5]);
    c.check(both.meets(Role::Targets, &role(&[5, 6], 2)), "repo: threshold met by two distinct keys");
    c.check(!one.meets(Role::Targets, &role(&[5, 6], 2)), "repo: M-1 valid signatures fail the threshold");
    let mut dup = one.clone();
    dup.signatures.push(dup.signatures[0].clone());
    c.check(!dup.meets(Role::Targets, &role(&[5, 6], 2)), "repo: a duplicate key is counted once");
    c.check(signed(&[9, 5]).meets(Role::Targets, &role(&[5, 6], 1)), "repo: an unknown key is ignored");
    c.check(!signed(&[9]).meets(Role::Targets, &role(&[5, 6], 1)), "repo: only unknown keys fail the threshold");
    c.check(signed(&[9, 5, 6]).meets(Role::Targets, &role(&[5, 6], 2)), "repo: unknown keys do not disturb counting");
    let mut corrupt = both.clone();
    corrupt.signatures[1].sig[10] ^= 1;
    c.check(!corrupt.meets(Role::Targets, &role(&[5, 6], 2)), "repo: an invalid signature by a listed key does not count");
    c.check(corrupt.meets(Role::Targets, &role(&[5, 6], 1)), "repo: one valid listed signature meets threshold 1");
    let mut retry = one.clone();
    retry.signatures.insert(0, corrupt.signatures[1].clone());
    retry.signatures[0].key = keys.key(5);
    c.check(retry.meets(Role::Targets, &role(&[5], 1)), "repo: a key with one invalid and one valid signature counts");
    c.check(!both.meets(Role::Snapshot, &role(&[5, 6], 1)), "repo: a signature for one role is invalid for another");
    // Through the workflow: targets threshold 2, release signed by one targets key.
    let mut repo = Repo::default();
    let mut root = fx::standard_root(keys, 1);
    root.targets.threshold = 2;
    fx::put_root(&mut repo, &root, &fx::ROOT_SIGNERS);
    let mut release = Release::new(1, fx::packages(keys, &mut repo));
    release.publish(&mut repo);
    let state = repo_trust::bootstrap(NAME, &fx::anchor(&repo, 1), &mut repo, NOW).unwrap();
    c.check(
        error(&fx::updated(&state, &mut repo, NOW)) == Some(Error::Signature(Role::Targets)),
        "repo: update refuses targets one signature short of the threshold",
    );
    release.signers[2] = vec![5, 6];
    release.publish(&mut repo);
    c.check(fx::updated(&state, &mut repo, NOW).is_ok(), "repo: update accepts targets meeting threshold 2");
    release.signers[2] = vec![5, 9, 6];
    release.publish(&mut repo);
    c.check(fx::updated(&state, &mut repo, NOW).is_ok(), "repo: update ignores an unknown key among valid ones");
    let mut fewer = Repo::default();
    fx::put_root(&mut fewer, &fx::standard_root(keys, 1), &[0]);
    c.check(
        repo_trust::bootstrap(NAME, &fx::anchor(&fewer, 1), &mut fewer, NOW).err() == Some(Error::Signature(Role::Root)),
        "repo: bootstrap refuses a root below its own threshold",
    );
}

// ------------------------------------------------------------------ workflow

fn workflow(c: &mut Checks, keys: &Keys) {
    let (mut repo, release) = fx::standard(keys);
    let hash = fx::anchor(&repo, 1);
    c.check(
        repo_trust::bootstrap(NAME, &[7; 32], &mut repo, NOW).err() == Some(Error::Anchor),
        "repo: a hash of no root file is no anchor",
    );
    // A forged root v1 listing only one real root key and signed by it alone meets
    // its own threshold, but its hash is not the one the user was given.
    let mut forged = repo.clone();
    let mut fake = fx::standard_root(keys, 1);
    fake.root = keys.role(&[0], 1);
    fake.timestamp = keys.role(&[9], 1);
    fx::put_root(&mut forged, &fake, &[0]);
    c.check(
        repo_trust::bootstrap(NAME, &hash, &mut forged, NOW).err() == Some(Error::Anchor),
        "repo: a forged root signed by one real root key is refused",
    );
    // A genuine root file served under another version's path is refused.
    let mut moved = Repo::default();
    let mut v2 = fx::standard_root(keys, 2);
    v2.header.issued = T0 - 9 * DAY;
    fx::put_root(&mut moved, &v2, &fx::ROOT_SIGNERS);
    let v2_bytes = moved.files.remove(&repository::root_path(2)).unwrap();
    moved.files.insert(repository::root_path(1), v2_bytes.clone());
    c.check(
        repo_trust::bootstrap(NAME, &package::sha256(&v2_bytes), &mut moved, NOW).err() == Some(Error::Version(Role::Root)),
        "repo: the hashed root under another version's path gives Version(Root)",
    );
    // Another repository signed with the same root keys is not the one configured.
    let mut other = Repo::default();
    let mut renamed = fx::standard_root(keys, 1);
    renamed.header.repository = "other-repo".to_string();
    fx::put_root(&mut other, &renamed, &fx::ROOT_SIGNERS);
    release.publish(&mut other);
    let other_hash = fx::anchor(&other, 1);
    c.check(
        repo_trust::bootstrap(NAME, &other_hash, &mut other, NOW).err() == Some(Error::RepositoryName),
        "repo: bootstrap refuses an anchor naming another repository than expected",
    );
    c.check(
        repo_trust::bootstrap("other-repo", &other_hash, &mut other, NOW).map(|s| s.repository().to_string()) == Ok("other-repo".to_string()),
        "repo: bootstrap accepts the anchor of the expected repository",
    );
    let state = repo_trust::bootstrap(NAME, &hash, &mut repo, NOW).unwrap();
    c.check(state.current().is_none() && state.repository() == NAME, "repo: bootstrap trusts only the root");
    c.check(state.targets(NOW).err() == Some(Error::NoMetadata), "repo: no targets before the first update");
    let updated = fx::updated(&state, &mut repo, NOW);
    c.check(updated.is_ok(), "repo: update of a valid repository succeeds");
    let Ok(updated) = updated else {
        return;
    };
    let targets = updated.targets(NOW);
    c.check(
        targets.map(|t| t.packages == release.packages).unwrap_or(false),
        "repo: updated state lists the signed packages",
    );
    c.check(
        [Role::Timestamp, Role::Snapshot, Role::Targets].iter().all(|r| updated.floor(*r).version == 1),
        "repo: floors record the accepted versions",
    );
    c.check(
        repo_trust::bootstrap(NAME, &hash, &mut Repo::default(), NOW).err() == Some(Error::Anchor),
        "repo: bootstrap of an empty repository finds no anchor",
    );
    // Bootstrap at the bound: 1,024 root files without the hash give TooManyRoots.
    let mut many = Repo::default();
    for v in 1..=repo_trust::MAX_ROOT_STEPS {
        let root = fx::standard_root(keys, v);
        let unsigned = Envelope { document: root.document().unwrap(), signatures: Vec::new() };
        many.files.insert(repository::root_path(v), unsigned.to_bytes());
    }
    c.check(
        repo_trust::bootstrap(NAME, &hash, &mut many, NOW).err() == Some(Error::TooManyRoots),
        "repo: no matching root within 1,024 versions gives TooManyRoots",
    );
    let last = fx::anchor(&many, repo_trust::MAX_ROOT_STEPS);
    c.check(
        repo_trust::bootstrap(NAME, &last, &mut many, NOW).err() == Some(Error::Signature(Role::Root)),
        "repo: the hash of root 1,024 is found and its own threshold checked",
    );
    // An expired anchor is allowed; the walk to the current root decides (TUF 5.3).
    let mut walk = Repo::default();
    let mut v1 = fx::standard_root(keys, 1);
    v1.header.expires = T0 - 5 * DAY;
    fx::put_root(&mut walk, &v1, &fx::ROOT_SIGNERS);
    release.publish(&mut walk);
    let old_anchor = repo_trust::bootstrap(NAME, &fx::anchor(&walk, 1), &mut walk, NOW).unwrap();
    c.check(
        error(&fx::updated(&old_anchor, &mut walk, NOW)) == Some(Error::Expired(Role::Root)),
        "repo: an expired anchor with no newer root gives Expired(Root)",
    );
    fx::put_root(&mut walk, &fx::standard_root(keys, 2), &fx::ROOT_SIGNERS);
    fx::put_root(&mut walk, &fx::standard_root(keys, 3), &fx::ROOT_SIGNERS);
    c.check(
        fx::updated(&old_anchor, &mut walk, NOW).map(|s| s.root().header.version) == Ok(3),
        "repo: an expired anchor walks forward to the current root v3",
    );
    let check = |c: &mut Checks, repo: &Repo, expected: Error, what: &str| {
        let mut repo = repo.clone();
        let got = error(&fx::updated(&state, &mut repo, NOW));
        c.check(got == Some(expected), &format!("repo: {} gives {:?} (got {:?})", what, expected, got));
    };
    // Tampered metadata (criterion 9).
    for (role, path) in [
        (Role::Timestamp, repository::TIMESTAMP_PATH.to_string()),
        (Role::Snapshot, repository::snapshot_path(1)),
        (Role::Targets, repository::targets_path(1)),
    ] {
        let mut bad = repo.clone();
        let bytes = bad.files[&path].clone();
        bad.files.insert(path.clone(), fx::tamper(&bytes, role, |d| d.replace("slopinux-test", "slopinux-tesu")));
        let expected = if role == Role::Timestamp { Error::Signature(role) } else { Error::Binding(role) };
        check(c, &bad, expected, &format!("tampered {} metadata", role.name()));
    }
    // A tampered targets file re-listed by holders of the snapshot and timestamp keys.
    let mut relisted = repo.clone();
    let bytes = relisted.files[&repository::targets_path(1)].clone();
    let forged = fx::tamper(&bytes, Role::Targets, |d| d.replace("1.2.3", "9.9.9"));
    relist(&mut relisted, forged, 1);
    check(c, &relisted, Error::Signature(Role::Targets), "tampered targets with a valid snapshot listing");
    // A tampered snapshot re-listed by the holder of the timestamp key.
    let mut relisted = repo.clone();
    let bytes = relisted.files[&repository::snapshot_path(1)].clone();
    let issued = format!("\"issued\":{}", T0);
    let earlier = format!("\"issued\":{}", T0 - 1);
    let forged = fx::tamper(&bytes, Role::Snapshot, |d| d.replace(issued.as_str(), earlier.as_str()));
    c.check(forged != bytes, "repo: the snapshot tamper changed the document");
    let timestamp = fx::sign(
        &Timestamp {
            header: fx::header(1, T0, T0 + DAY),
            snapshot: MetaRef::describe(1, &forged),
        },
        &[3],
    );
    relisted.files.insert(repository::snapshot_path(1), forged);
    relisted.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp);
    check(c, &relisted, Error::Signature(Role::Snapshot), "tampered snapshot with a valid timestamp listing");
    // Expired metadata for each role.
    for (i, role) in [Role::Timestamp, Role::Snapshot, Role::Targets].iter().enumerate() {
        let mut bad = repo.clone();
        let mut r = release.clone();
        r.timestamp = 2;
        r.snapshot = 2;
        r.targets = 2;
        r.expires[i] = NOW;
        r.publish(&mut bad);
        check(c, &bad, Error::Expired(*role), &format!("expired {} metadata", role.name()));
        // A trusted state whose only document to expire first is this role's.
        let mut short = release.clone();
        short.expires = [T0 + 30 * DAY; 3];
        short.expires[i] = T0 + DAY;
        let mut own = Repo::default();
        fx::put_root(&mut own, &fx::standard_root(keys, 1), &fx::ROOT_SIGNERS);
        own.files.extend(repo.files.iter().filter(|(p, _)| p.starts_with("packages/")).map(|(p, b)| (p.clone(), b.clone())));
        short.publish(&mut own);
        let held = trusted(keys, &mut own);
        c.check(
            held.targets(T0 + DAY - 1).is_ok() && held.targets(T0 + DAY).err() == Some(Error::Expired(*role)),
            &format!("repo: trusted {} metadata is unusable from its expiry on", role.name()),
        );
    }
    let mut old_root = Repo::default();
    let mut root = fx::standard_root(keys, 1);
    root.header.expires = NOW;
    fx::put_root(&mut old_root, &root, &fx::ROOT_SIGNERS);
    release.publish(&mut old_root);
    let anchored = repo_trust::bootstrap(NAME, &fx::anchor(&old_root, 1), &mut old_root, NOW).unwrap();
    c.check(
        error(&fx::updated(&anchored, &mut old_root, NOW)) == Some(Error::Expired(Role::Root)),
        "repo: expired root metadata gives Expired(Root)",
    );
    // Unknown key: every role file signed only by a key the root does not list.
    for (i, role) in [Role::Timestamp, Role::Snapshot, Role::Targets].iter().enumerate() {
        let mut bad = repo.clone();
        let mut r = release.clone();
        r.timestamp = 2;
        r.snapshot = 2;
        r.targets = 2;
        r.signers[i] = vec![9];
        r.publish(&mut bad);
        check(c, &bad, Error::Signature(*role), &format!("{} signed by an unknown key", role.name()));
    }
    // Missing files, wrong versions and names.
    let mut bad = repo.clone();
    bad.files.remove(repository::TIMESTAMP_PATH);
    check(c, &bad, Error::Missing(Role::Timestamp), "a missing timestamp");
    let mut bad = repo.clone();
    bad.files.remove(&repository::snapshot_path(1));
    check(c, &bad, Error::Missing(Role::Snapshot), "a missing snapshot");
    let mut bad = repo.clone();
    bad.files.remove(&repository::targets_path(1));
    check(c, &bad, Error::Missing(Role::Targets), "a missing targets file");
    let mut bad = repo.clone();
    let snap = Snapshot {
        header: fx::header(3, T0, T0 + DAY),
        targets: MetaRef::describe(1, &repo.files[&repository::targets_path(1)]),
    };
    let snap_bytes = fx::sign(&snap, &[4]);
    bad.files.insert(repository::snapshot_path(2), snap_bytes.clone());
    let ts = Timestamp {
        header: fx::header(2, T0, T0 + DAY),
        snapshot: MetaRef::describe(2, &snap_bytes),
    };
    bad.files.insert(repository::TIMESTAMP_PATH.to_string(), fx::sign(&ts, &[3]));
    check(c, &bad, Error::Version(Role::Snapshot), "a snapshot whose version differs from its listing");
    let mut bad = repo.clone();
    let mut other = release.targets_doc();
    other.header.repository = "another".to_string();
    other.header.version = 2;
    relist(&mut bad, fx::sign(&other, &[5]), 2);
    check(c, &bad, Error::Repository(Role::Targets), "targets of another repository");
    let mut bad = repo.clone();
    let mut big = release.clone();
    big.timestamp = 2;
    big.snapshot = 2;
    big.targets = 2;
    big.publish(&mut bad);
    let path = repository::snapshot_path(2);
    let mut longer = bad.files[&path].clone();
    longer.push(b' ');
    bad.files.insert(path, longer);
    check(c, &bad, Error::Binding(Role::Snapshot), "a snapshot longer than its listing");
    // A signed targets file with a recipe entry is accepted; its packages stay usable.
    let mut with_recipe = repo.clone();
    let mut doc = release.targets_doc();
    doc.header.version = 2;
    let text = edit(&doc.document().unwrap(), &["packages", "2"], Some(json::parse(b"{\"kind\":\"recipe\",\"name\":\"fixture\",\"steps\":[]}").unwrap()));
    let doc = Targets::parse(&text).unwrap();
    relist(&mut with_recipe, fx::sign(&doc, &[5]), 2);
    let got = fx::updated(&state, &mut with_recipe, NOW);
    c.check(
        got.as_ref().map(|s| s.targets(NOW).map(|t| (t.packages.len(), t.unread.len()))) == Ok(Ok((2, 1))),
        "repo: an update accepts targets with a skipped recipe entry",
    );
    let bytes = with_recipe.files[&repository::targets_path(2)].clone();
    with_recipe.files.insert(repository::targets_path(2), fx::tamper(&bytes, Role::Targets, |d| d.replace("\"steps\":[]", "\"steps\":[1]")));
    check(c, &with_recipe, Error::Binding(Role::Targets), "a tampered skipped entry");
    // Repeating the same metadata is not a rollback.
    let mut same = repo.clone();
    c.check(fx::updated(&updated, &mut same, NOW).is_ok(), "repo: an unchanged repository updates again");
}

/// Writes `targets` as targets version `version` with matching snapshot and
/// timestamp version `version` signed by their legitimate keys.
fn relist(repo: &mut Repo, targets: Vec<u8>, version: u64) {
    let snapshot = fx::sign(
        &Snapshot {
            header: fx::header(version, T0, T0 + DAY),
            targets: MetaRef::describe(version, &targets),
        },
        &[4],
    );
    let timestamp = fx::sign(
        &Timestamp {
            header: fx::header(version, T0, T0 + DAY),
            snapshot: MetaRef::describe(version, &snapshot),
        },
        &[3],
    );
    repo.files.insert(repository::targets_path(version), targets);
    repo.files.insert(repository::snapshot_path(version), snapshot);
    repo.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp);
}

// ------------------------------------------------------------------ rollback

fn rollback(c: &mut Checks, keys: &Keys) {
    let (mut repo, release) = fx::standard(keys);
    let mut r2 = release.clone();
    r2.timestamp = 2;
    r2.snapshot = 2;
    r2.targets = 2;
    let old = repo.clone();
    r2.publish(&mut repo);
    let state = trusted(keys, &mut repo);
    c.check(state.floor(Role::Targets).version == 2, "repo: rollback fixture trusts version 2");
    let mut back = old.clone();
    c.check(
        error(&fx::updated(&state, &mut back, NOW)) == Some(Error::Rollback(Role::Timestamp)),
        "repo: an older timestamp gives Rollback(Timestamp)",
    );
    let mut r = release.clone();
    r.timestamp = 3;
    let mut bad = old.clone();
    r.publish(&mut bad);
    c.check(
        error(&fx::updated(&state, &mut bad, NOW)) == Some(Error::Rollback(Role::Snapshot)),
        "repo: a newer timestamp listing an older snapshot gives Rollback(Snapshot)",
    );
    let mut r = release.clone();
    r.timestamp = 3;
    r.snapshot = 3;
    let mut bad = old.clone();
    r.publish(&mut bad);
    c.check(
        error(&fx::updated(&state, &mut bad, NOW)) == Some(Error::Rollback(Role::Targets)),
        "repo: a newer snapshot listing older targets gives Rollback(Targets)",
    );
    // An older root served as the next root version.
    let mut bad = repo.clone();
    let v1 = bad.files[&repository::root_path(1)].clone();
    bad.files.insert(repository::root_path(2), v1);
    c.check(
        error(&fx::updated(&state, &mut bad, NOW)) == Some(Error::Version(Role::Root)),
        "repo: an older root served as the next version gives Version(Root)",
    );
    let mut r3 = release.clone();
    r3.timestamp = 3;
    r3.snapshot = 3;
    r3.targets = 3;
    let mut fwd = repo.clone();
    r3.publish(&mut fwd);
    let newer = fx::updated(&state, &mut fwd, NOW);
    c.check(
        newer.as_ref().map(|s| s.floor(Role::Timestamp).version) == Ok(3),
        "repo: newer versions are accepted after a rollback attempt",
    );
}

// ------------------------------------------------------------------ rotation and revocation

fn rotation(c: &mut Checks, keys: &Keys) {
    let (repo, release) = fx::standard(keys);
    let mut base = repo.clone();
    let state = trusted(keys, &mut base);
    // Successful rotation: root keys {0,1,2} -> {1,2,8}, timestamp 3 -> 10.
    let mut v2 = fx::standard_root(keys, 2);
    v2.root = keys.role(&[1, 2, 8], 2);
    v2.timestamp = keys.role(&[10], 1);
    let mut rotated = repo.clone();
    fx::put_root(&mut rotated, &v2, &[0, 1, 8]);
    let mut r2 = release.clone();
    r2.timestamp = 2;
    r2.snapshot = 2;
    r2.targets = 2;
    r2.signers[0] = vec![10];
    r2.publish(&mut rotated);
    let result = fx::updated(&state, &mut rotated, NOW);
    c.check(
        result.as_ref().map(|s| s.root().header.version) == Ok(2),
        "repo: a key rotation signed by the old and new thresholds is accepted",
    );
    let Ok(after) = result else {
        return;
    };
    // Revoked keys: timestamp key 3 and root key 0 no longer count.
    let mut revoked = rotated.clone();
    let mut r3 = r2.clone();
    r3.timestamp = 3;
    r3.signers[0] = vec![3];
    r3.publish(&mut revoked);
    c.check(
        error(&fx::updated(&after, &mut revoked, NOW)) == Some(Error::Signature(Role::Timestamp)),
        "repo: a timestamp signed by a revoked key gives Signature(Timestamp)",
    );
    let mut v3 = v2.clone();
    v3.header.version = 3;
    let mut bad = rotated.clone();
    fx::put_root(&mut bad, &v3, &[0, 1]);
    c.check(
        error(&fx::updated(&after, &mut bad, NOW)) == Some(Error::RootRotation),
        "repo: a root signed with a revoked root key misses the old threshold",
    );
    // Rotation missing the old threshold, or its own.
    let mut v2b = fx::standard_root(keys, 2);
    v2b.root = keys.role(&[8, 11], 2);
    let mut bad = repo.clone();
    fx::put_root(&mut bad, &v2b, &[8, 11]);
    let got = repo_trust::update(&state, &mut bad, NOW);
    c.check(
        got.result == Err(Error::RootRotation) && got.state == state,
        "repo: a rotation without the old root threshold gives RootRotation and the unchanged state",
    );
    let mut bad = repo.clone();
    fx::put_root(&mut bad, &v2b, &[0, 1, 8]);
    c.check(
        error(&fx::updated(&state, &mut bad, NOW)) == Some(Error::Signature(Role::Root)),
        "repo: a rotation without its own threshold gives Signature(Root)",
    );
    let mut bad = repo.clone();
    let mut renamed = fx::standard_root(keys, 2);
    renamed.header.repository = "another".to_string();
    fx::put_root(&mut bad, &renamed, &fx::ROOT_SIGNERS);
    c.check(
        error(&fx::updated(&state, &mut bad, NOW)) == Some(Error::Repository(Role::Root)),
        "repo: a root naming another repository gives Repository(Root)",
    );
    // Bootstrap with the hash of root v2 anchors there, skipping v1 unparsed.
    let mut fresh = rotated.clone();
    let anchored = repo_trust::bootstrap(NAME, &fx::anchor(&rotated, 2), &mut fresh, NOW);
    c.check(
        anchored.as_ref().map(|s| s.root().header.version) == Ok(2),
        "repo: bootstrap with the hash of root v2 anchors at v2",
    );
    let mut older = repo.clone();
    c.check(
        repo_trust::bootstrap(NAME, &fx::anchor(&rotated, 2), &mut older, NOW).err() == Some(Error::Anchor),
        "repo: a repository serving only the older genuine root gives Anchor for the hash of v2",
    );
    // Progress survives a later failure: the new root is kept.
    let mut partial = rotated.clone();
    partial.files.remove(repository::TIMESTAMP_PATH);
    let failed = repo_trust::update(&state, &mut partial, NOW);
    c.check(
        failed.result == Err(Error::Missing(Role::Timestamp))
            && failed.state.root().header.version == 2
            && failed.state.floor(Role::Timestamp).version == 0,
        "repo: a failure after rotation returns the new root to persist, with the recovery reset",
    );
    // Fast-forward recovery: an attacker with timestamp key 3 published version 50.
    let mut attack = repo.clone();
    let mut evil = release.clone();
    evil.timestamp = 50;
    evil.publish(&mut attack);
    let attacked = fx::updated(&state, &mut attack, NOW).unwrap();
    c.check(attacked.floor(Role::Timestamp).version == 50, "repo: fast-forwarded timestamp was trusted");
    let mut stuck = repo.clone();
    r2.signers[0] = vec![3];
    r2.publish(&mut stuck);
    c.check(
        error(&fx::updated(&attacked, &mut stuck, NOW)) == Some(Error::Rollback(Role::Timestamp)),
        "repo: without a key rotation the fast-forwarded version blocks updates",
    );
    let mut recovered = rotated.clone();
    let got = fx::updated(&attacked, &mut recovered, NOW);
    c.check(
        got.as_ref().map(|s| s.floor(Role::Timestamp).version) == Ok(2),
        "repo: rotating the timestamp key recovers from a fast-forward attack",
    );
    // Rotating only the targets keys keeps the floors.
    let mut v2t = fx::standard_root(keys, 2);
    v2t.targets = keys.role(&[11], 1);
    let mut tgt = repo.clone();
    fx::put_root(&mut tgt, &v2t, &fx::ROOT_SIGNERS);
    let mut back = release.clone();
    back.signers[2] = vec![11];
    back.publish(&mut tgt);
    c.check(
        error(&fx::updated(&attacked, &mut tgt, NOW)) == Some(Error::Rollback(Role::Timestamp)),
        "repo: rotating only the targets keys keeps the rollback floors",
    );
}

// ------------------------------------------------------------------ persisted progress

/// Release `v` of the standard fixture (all three roles at version `v`).
fn release_at(release: &Release, v: u64) -> Release {
    let mut r = release.clone();
    r.timestamp = v;
    r.snapshot = v;
    r.targets = v;
    r
}

/// Review of PR #109 (P1): an accepted timestamp and snapshot are persisted even if
/// targets then fail, so replaying the older release is refused after a reload.
fn persistence(c: &mut Checks, keys: &Keys) {
    let (mut repo, release) = fx::standard(keys);
    let v1 = repo.clone();
    let state = trusted(keys, &mut repo);
    release_at(&release, 2).publish(&mut repo);
    let complete = repo.clone();
    repo.files.remove(&repository::targets_path(2));
    let failed = repo_trust::update(&state, &mut repo, NOW);
    let floors = |s: &TrustedState| [Role::Timestamp, Role::Snapshot, Role::Targets].map(|r| s.floor(r).version);
    c.check(
        failed.result == Err(Error::Missing(Role::Targets)) && floors(&failed.state) == [2, 2, 1],
        &format!("repo: a targets failure keeps the accepted timestamp and snapshot (floors {:?})", floors(&failed.state)),
    );
    c.check(
        failed.state.current().is_none()
            && failed.state.targets(NOW).err() == Some(Error::NoMetadata)
            && failed.state.last_targets().map(|t| t.header.version) == Some(1),
        "repo: partial progress has no usable targets but remembers the last targets",
    );
    let reloaded = TrustedState::load(&failed.state.to_bytes());
    c.check(reloaded.as_ref() == Ok(&failed.state), "repo: partial progress serialises and reloads identically");
    let Ok(reloaded) = reloaded else {
        return;
    };
    c.check(
        error(&fx::updated(&reloaded, &mut v1.clone(), NOW)) == Some(Error::Rollback(Role::Timestamp)),
        "repo: replaying release 1 after a reloaded partial update gives Rollback(Timestamp)",
    );
    let mut later = complete.clone();
    later.fetches = 0;
    let done = fx::updated(&reloaded, &mut later, NOW);
    c.check(
        done.as_ref().map(floors) == Ok([2, 2, 2]) && later.fetches == 3,
        &format!("repo: the next update completes from the persisted snapshot ({} fetches)", later.fetches),
    );
    // A snapshot failure still keeps the accepted timestamp.
    let mut bad = v1.clone();
    let mut r2 = release_at(&release, 2);
    r2.signers[1] = vec![9];
    r2.publish(&mut bad);
    let failed = repo_trust::update(&state, &mut bad, NOW);
    c.check(
        failed.result == Err(Error::Signature(Role::Snapshot)) && floors(&failed.state) == [2, 1, 1],
        "repo: a snapshot failure keeps the accepted timestamp",
    );
    let reloaded = TrustedState::load(&failed.state.to_bytes());
    c.check(
        reloaded.and_then(|r| fx::updated(&r, &mut v1.clone(), NOW)).err() == Some(Error::Rollback(Role::Timestamp)),
        "repo: replaying release 1 after a snapshot failure gives Rollback(Timestamp)",
    );
    // A persisted complete state refuses a rollback after reload too.
    let full = fx::updated(&state, &mut complete.clone(), NOW).unwrap();
    let reloaded = TrustedState::load(&full.to_bytes()).unwrap();
    c.check(
        reloaded.current().is_some() && error(&fx::updated(&reloaded, &mut v1.clone(), NOW)) == Some(Error::Rollback(Role::Timestamp)),
        "repo: a reloaded state with current files refuses the older release",
    );
    // A failed timestamp leaves nothing to persist.
    let mut bad = v1.clone();
    let mut r2 = release_at(&release, 2);
    r2.expires[0] = NOW;
    r2.publish(&mut bad);
    let failed = repo_trust::update(&state, &mut bad, NOW);
    c.check(
        failed.result == Err(Error::Expired(Role::Timestamp)) && failed.state == state,
        "repo: an expired timestamp leaves the state unchanged",
    );
}

// ------------------------------------------------------------------ child references

/// A transport that fails reading one path with an I/O error (an unreadable file).
struct Failing {
    repo: Repo,
    path: String,
}

impl Transport for Failing {
    fn fetch(&mut self, path: &str, max: usize) -> Result<Vec<u8>, FetchError> {
        if path == self.path {
            return Err(FetchError::Io(5));
        }
        self.repo.fetch(path, max)
    }
}

/// A timestamp of `version` naming `snapshot` as snapshot version `listed`.
fn timestamp_naming(version: u64, snapshot: &[u8], listed: u64, expires: u64, signer: usize) -> Vec<u8> {
    fx::sign(
        &Timestamp {
            header: fx::header(version, T0, expires),
            snapshot: MetaRef::describe(listed, snapshot),
        },
        &[signer],
    )
}

/// A snapshot of `version` naming `targets` as targets version `listed`.
fn snapshot_naming(version: u64, targets: &[u8], listed: u64) -> Vec<u8> {
    fx::sign(
        &Snapshot {
            header: fx::header(version, T0, T0 + 7 * DAY),
            targets: MetaRef::describe(listed, targets),
        },
        &[4],
    )
}

/// How the child of an accepted parent fails to arrive.
#[derive(Clone, Copy, Debug)]
enum Interruption {
    Missing,
    Unreadable,
    Hash,
    Signature,
}

/// PR #109 review (P1): TUF 5.4.3.2 and 5.5.5 compare the child reference a new
/// parent names with the one the TRUSTED parent names, not only with the version of
/// the last downloaded child. An update interrupted after accepting a parent keeps
/// that parent (and its reference); a replay naming an older child must then be
/// refused, also after the state was saved and reloaded.
fn references(c: &mut Checks, keys: &Keys) {
    let (mut repo, release) = fx::standard(keys);
    let v1 = repo.clone();
    let state = trusted(keys, &mut repo);
    let sn1 = v1.files[&repository::snapshot_path(1)].clone();
    let tg1 = v1.files[&repository::targets_path(1)].clone();
    let floors = |s: &TrustedState| [Role::Timestamp, Role::Snapshot, Role::Targets].map(|r| s.floor(r).version);
    // Release 2 published, then its snapshot (or targets) does not arrive.
    let interrupted = |role: Role, how: Interruption| -> (repo_trust::Update, Repo) {
        let mut r2 = release_at(&release, 2);
        if let Interruption::Signature = how {
            r2.signers[if role == Role::Snapshot { 1 } else { 2 }] = vec![9];
        }
        let mut repo2 = v1.clone();
        r2.publish(&mut repo2);
        let full = repo2.clone();
        let path = if role == Role::Snapshot { repository::snapshot_path(2) } else { repository::targets_path(2) };
        let update = match how {
            Interruption::Missing => {
                repo2.files.remove(&path);
                repo_trust::update(&state, &mut repo2, NOW)
            }
            Interruption::Unreadable => repo_trust::update(&state, &mut Failing { repo: repo2, path }, NOW),
            Interruption::Hash => {
                let bytes = repo2.files[&path].clone();
                repo2.files.insert(path, fx::tamper(&bytes, role, |d| d.replace("\"version\":2", "\"version\":2 ")));
                repo_trust::update(&state, &mut repo2, NOW)
            }
            Interruption::Signature => repo_trust::update(&state, &mut repo2, NOW),
        };
        (update, full)
    };
    for role in [Role::Snapshot, Role::Targets] {
        for how in [Interruption::Missing, Interruption::Unreadable, Interruption::Hash, Interruption::Signature] {
            let (failed, _) = interrupted(role, how);
            let want = if role == Role::Snapshot { [2, 1, 1] } else { [2, 2, 1] };
            c.check(
                failed.result.is_err() && floors(&failed.state) == want,
                &format!("repo: {:?} {:?} after its parent was accepted keeps the parent ({:?}, floors {:?})", role, how, failed.result, floors(&failed.state)),
            );
            let reloaded = TrustedState::load(&failed.state.to_bytes());
            c.check(reloaded.as_ref() == Ok(&failed.state), &format!("repo: the state after a {:?} {:?} reloads identically", role, how));
            let Ok(reloaded) = reloaded else {
                continue;
            };
            // Replay: a newer timestamp naming the old snapshot 1 again.
            let mut replay = v1.clone();
            replay.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp_naming(3, &sn1, 1, T0 + DAY, 3));
            c.check(
                error(&fx::updated(&reloaded, &mut replay, NOW)) == Some(Error::Rollback(Role::Snapshot)),
                &format!("repo: after a {:?} {:?}, a newer timestamp naming snapshot 1 gives Rollback(Snapshot)", role, how),
            );
            if role == Role::Targets {
                // Replay: a newer timestamp and snapshot naming the old targets 1 again.
                let mut replay = v1.clone();
                let sn3 = snapshot_naming(3, &tg1, 1);
                replay.files.insert(repository::snapshot_path(3), sn3.clone());
                replay.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp_naming(3, &sn3, 3, T0 + DAY, 3));
                c.check(
                    error(&fx::updated(&reloaded, &mut replay, NOW)) == Some(Error::Rollback(Role::Targets)),
                    &format!("repo: after a {:?} {:?}, a newer snapshot naming targets 1 gives Rollback(Targets)", role, how),
                );
            }
        }
    }
    // Neighbours, from a state that kept timestamp 2 (snapshot 2 missing) or
    // timestamp and snapshot 2 (targets 2 missing).
    let (ts_only, full2) = interrupted(Role::Snapshot, Interruption::Missing);
    let ts_only = ts_only.state;
    let (ts_sn, _) = interrupted(Role::Targets, Interruption::Missing);
    let ts_sn = ts_sn.state;
    let sn2 = full2.files[&repository::snapshot_path(2)].clone();
    let tg2 = full2.files[&repository::targets_path(2)].clone();
    // The reference going up further: release 3 is accepted.
    let mut up = v1.clone();
    release_at(&release, 3).publish(&mut up);
    c.check(fx::updated(&ts_only, &mut up, NOW).map(|s| floors(&s)) == Ok([3, 3, 3]), "repo: after an interruption a release naming newer children is accepted");
    // The same reference again: the child download is retried and succeeds.
    let mut again = full2.clone();
    again.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp_naming(3, &sn2, 2, T0 + DAY, 3));
    c.check(fx::updated(&ts_only, &mut again, NOW).map(|s| floors(&s)) == Ok([3, 2, 2]), "repo: a newer timestamp naming the same snapshot retries its download");
    let mut again = full2.clone();
    let sn3 = snapshot_naming(3, &tg2, 2);
    again.files.insert(repository::snapshot_path(3), sn3.clone());
    again.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp_naming(3, &sn3, 3, T0 + DAY, 3));
    c.check(fx::updated(&ts_sn, &mut again, NOW).map(|s| floors(&s)) == Ok([3, 3, 2]), "repo: a newer snapshot naming the same targets retries its download");
    // The same version with another file is no forward step either.
    let mut other = full2.clone();
    let mut doc = Snapshot::parse(&Envelope::parse(&sn2, Role::Snapshot).unwrap().document).unwrap();
    doc.header.expires += 1;
    let sn2b = fx::sign(&doc, &[4]);
    other.files.insert(repository::snapshot_path(2), sn2b.clone());
    other.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp_naming(3, &sn2b, 2, T0 + DAY, 3));
    c.check(
        error(&fx::updated(&ts_only, &mut other, NOW)) == Some(Error::Rollback(Role::Snapshot)),
        "repo: a newer timestamp naming another file as the same snapshot version gives Rollback(Snapshot)",
    );
    let mut other = full2.clone();
    let mut doc = Targets::parse(&Envelope::parse(&tg2, Role::Targets).unwrap().document).unwrap();
    doc.header.expires += 1;
    let tg2b = fx::sign(&doc, &[5]);
    other.files.insert(repository::targets_path(2), tg2b.clone());
    let sn3 = snapshot_naming(3, &tg2b, 2);
    other.files.insert(repository::snapshot_path(3), sn3.clone());
    other.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp_naming(3, &sn3, 3, T0 + DAY, 3));
    c.check(
        error(&fx::updated(&ts_sn, &mut other, NOW)) == Some(Error::Rollback(Role::Targets)),
        "repo: a newer snapshot naming another file as the same targets version gives Rollback(Targets)",
    );
    // An expired retained parent still bounds the references (TUF uses the trusted
    // file for the rollback check whatever its expiry).
    let late = T0 + DAY + 1;
    let mut replay = v1.clone();
    replay.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp_naming(3, &sn1, 1, T0 + 5 * DAY, 3));
    c.check(
        error(&fx::updated(&ts_only, &mut replay, late)) == Some(Error::Rollback(Role::Snapshot)),
        "repo: an expired retained timestamp still refuses a replay naming snapshot 1",
    );
    // A root that only adds a timestamp key keeps the retained parent: still refused.
    let mut added = v1.clone();
    let mut root = fx::standard_root(keys, 2);
    root.timestamp = keys.role(&[3, 10], 1);
    fx::put_root(&mut added, &root, &fx::ROOT_SIGNERS);
    added.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp_naming(3, &sn1, 1, T0 + DAY, 10));
    c.check(
        error(&fx::updated(&ts_only, &mut added, NOW)) == Some(Error::Rollback(Role::Snapshot)),
        "repo: after a root that only adds a timestamp key, the replay is still refused",
    );
    // A root that removes the timestamp key resets the trusted files and floors (TUF
    // 5.3.11, D-091 recovery): the old reference is gone and snapshot 1 is accepted.
    let mut removed = v1.clone();
    let mut root = fx::standard_root(keys, 2);
    root.timestamp = keys.role(&[10], 1);
    fx::put_root(&mut removed, &root, &fx::ROOT_SIGNERS);
    removed.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp_naming(3, &sn1, 1, T0 + DAY, 10));
    c.check(
        fx::updated(&ts_only, &mut removed, NOW).map(|s| floors(&s)) == Ok([3, 1, 1]),
        "repo: after a root that removes the timestamp key, the reset lets snapshot 1 be named again",
    );
    raised_thresholds(c, keys, &v1, &ts_only, &ts_sn, &full2);
}

/// PR #109 re-review (P2): a root that raises the timestamp or snapshot threshold
/// without removing a key drops the stored parent file (it no longer meets the
/// threshold) but is no recovery reset, so the reference that parent named must
/// still bound the next parent: within the same update and after the state was saved
/// and reloaded between the root change and the replay. `ts_only` kept timestamp 2
/// (snapshot 2 never arrived), `ts_sn` timestamp and snapshot 2 (targets 2 never
/// arrived); `full2` holds release 2 complete.
fn raised_thresholds(c: &mut Checks, keys: &Keys, v1: &Repo, ts_only: &TrustedState, ts_sn: &TrustedState, full2: &Repo) {
    let floors = |s: &TrustedState| [Role::Timestamp, Role::Snapshot, Role::Targets].map(|r| s.floor(r).version);
    let sn1 = v1.files[&repository::snapshot_path(1)].clone();
    let tg1 = v1.files[&repository::targets_path(1)].clone();
    let sn2 = full2.files[&repository::snapshot_path(2)].clone();
    let timestamp = |snapshot: &[u8], listed: u64, signers: &[usize]| {
        fx::sign(
            &Timestamp {
                header: fx::header(3, T0, T0 + DAY),
                snapshot: MetaRef::describe(listed, snapshot),
            },
            signers,
        )
    };
    // Root 2: the timestamp role {3} threshold 1 becomes {3,10} threshold 2 (key 3
    // stays, so no recovery reset), or the snapshot role {4} becomes {4,11} threshold 2.
    let raised = |role: Role, base: &Repo| {
        let mut repo = base.clone();
        let mut root = fx::standard_root(keys, 2);
        if role == Role::Snapshot {
            root.timestamp = keys.role(&[3, 10], 2);
        } else {
            root.snapshot = keys.role(&[4, 11], 2);
        }
        fx::put_root(&mut repo, &root, &fx::ROOT_SIGNERS);
        repo.files.remove(repository::TIMESTAMP_PATH);
        repo
    };
    // The root change alone (no timestamp served): the update fails after the walk and
    // its state, without the dropped parent file, is saved and reloaded.
    let saved = |c: &mut Checks, state: &TrustedState, role: Role| -> Option<TrustedState> {
        let update = repo_trust::update(state, &mut raised(role, v1), NOW);
        let ok = update.result == Err(Error::Missing(Role::Timestamp)) && update.state.root().header.version == 2;
        c.check(ok, &format!("repo: a root raising the {:?} parent's threshold is kept when no timestamp follows ({:?})", role, update.result));
        TrustedState::load(&update.state.to_bytes()).ok()
    };

    // Snapshot: a timestamp meeting the raised threshold names snapshot 1 again.
    let mut replay = raised(Role::Snapshot, v1);
    replay.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp(&sn1, 1, &[3, 10]));
    let result = fx::updated(ts_only, &mut replay.clone(), NOW);
    c.check(
        error(&result) == Some(Error::Rollback(Role::Snapshot)),
        &format!("repo: after a root raising the timestamp threshold, a newer timestamp naming snapshot 1 gives Rollback(Snapshot) ({:?})", result.map(|s| floors(&s))),
    );
    let result = saved(c, ts_only, Role::Snapshot).map(|s| fx::updated(&s, &mut replay.clone(), NOW));
    c.check(
        result.as_ref().is_some_and(|r| error(r) == Some(Error::Rollback(Role::Snapshot))),
        &format!(
            "repo: a reloaded state after a root raising the timestamp threshold refuses a timestamp naming snapshot 1 ({:?})",
            result.map(|r| r.map(|s| floors(&s)))
        ),
    );
    // Neighbour: the same reference again retries the snapshot download.
    let mut again = raised(Role::Snapshot, full2);
    again.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp(&sn2, 2, &[3, 10]));
    c.check(
        fx::updated(ts_only, &mut again, NOW).map(|s| floors(&s)) == Ok([3, 2, 2]),
        "repo: after a root raising the timestamp threshold, a timestamp naming the same snapshot 2 is accepted",
    );

    // Targets: a snapshot meeting the raised threshold names targets 1 again.
    let mut replay = raised(Role::Targets, v1);
    let sn3 = fx::sign(
        &Snapshot {
            header: fx::header(3, T0, T0 + 7 * DAY),
            targets: MetaRef::describe(1, &tg1),
        },
        &[4, 11],
    );
    replay.files.insert(repository::snapshot_path(3), sn3.clone());
    replay.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp(&sn3, 3, &[3]));
    let result = fx::updated(ts_sn, &mut replay.clone(), NOW);
    c.check(
        error(&result) == Some(Error::Rollback(Role::Targets)),
        &format!("repo: after a root raising the snapshot threshold, a newer snapshot naming targets 1 gives Rollback(Targets) ({:?})", result.map(|s| floors(&s))),
    );
    let result = saved(c, ts_sn, Role::Targets).map(|s| fx::updated(&s, &mut replay.clone(), NOW));
    c.check(
        result.as_ref().is_some_and(|r| error(r) == Some(Error::Rollback(Role::Targets))),
        &format!(
            "repo: a reloaded state after a root raising the snapshot threshold refuses a snapshot naming targets 1 ({:?})",
            result.map(|r| r.map(|s| floors(&s)))
        ),
    );

    // Review P3-4: the replay names ANOTHER file under the version the dropped parent
    // named (one version of a role is one file), same update and after save and reload.
    let mut doc = Snapshot::parse(&Envelope::parse(&sn2, Role::Snapshot).unwrap().document).unwrap();
    doc.header.expires += 1;
    let sn2b = fx::sign(&doc, &[4]);
    let mut replay = raised(Role::Snapshot, full2);
    replay.files.insert(repository::snapshot_path(2), sn2b.clone());
    replay.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp(&sn2b, 2, &[3, 10]));
    let tg2 = full2.files[&repository::targets_path(2)].clone();
    let mut doc = Targets::parse(&Envelope::parse(&tg2, Role::Targets).unwrap().document).unwrap();
    doc.header.expires += 1;
    let tg2b = fx::sign(&doc, &[5]);
    let sn3 = fx::sign(
        &Snapshot {
            header: fx::header(3, T0, T0 + 7 * DAY),
            targets: MetaRef::describe(2, &tg2b),
        },
        &[4, 11],
    );
    let mut replay_targets = raised(Role::Targets, full2);
    replay_targets.files.insert(repository::targets_path(2), tg2b);
    replay_targets.files.insert(repository::snapshot_path(3), sn3.clone());
    replay_targets.files.insert(repository::TIMESTAMP_PATH.to_string(), timestamp(&sn3, 3, &[3]));
    for (state, repo, role, what) in [(ts_only, &replay, Role::Snapshot, "timestamp"), (ts_sn, &replay_targets, Role::Targets, "snapshot")] {
        let result = fx::updated(state, &mut repo.clone(), NOW);
        c.check(
            error(&result) == Some(Error::Rollback(role)),
            &format!("repo: after a root raising the {} threshold, another file as {:?} 2 gives Rollback({:?}) ({:?})", what, role, role, result.map(|s| floors(&s))),
        );
        let result = saved(c, state, role).map(|s| fx::updated(&s, &mut repo.clone(), NOW));
        c.check(
            result.as_ref().is_some_and(|r| error(r) == Some(Error::Rollback(role))),
            &format!(
                "repo: a reloaded state after a root raising the {} threshold refuses another file as {:?} 2 ({:?})",
                what,
                role,
                result.map(|r| r.map(|s| floors(&s)))
            ),
        );
    }
}

// ------------------------------------------------------------------ equal versions

/// TUF 5.4.3: a timestamp with the trusted version is no change; the trusted
/// timestamp (and the snapshot and targets it binds) stay.
fn equal_versions(c: &mut Checks, keys: &Keys) {
    let (mut repo, release) = fx::standard(keys);
    let state = trusted(keys, &mut repo);
    let mut same = repo.clone();
    same.fetches = 0;
    let again = repo_trust::update(&state, &mut same, NOW);
    c.check(
        again.result.is_ok() && again.state == state && same.fetches == 2,
        &format!("repo: an identical timestamp is no change and nothing else is read ({} fetches)", same.fetches),
    );
    // A different, validly signed timestamp with the same version 1 lists release 2.
    let mut other = repo.clone();
    let mut r = release_at(&release, 2);
    r.timestamp = 1;
    r.publish(&mut other);
    let got = repo_trust::update(&state, &mut other, NOW);
    let kept = got.state.current().map(|c| c.timestamp.bytes.clone());
    c.check(
        got.result.is_ok() && got.state == state && kept == state.current().map(|c| c.timestamp.bytes.clone()),
        "repo: a different timestamp with the trusted version is not adopted",
    );
    // Expiry still applies to the kept timestamp: no refresh under the same version.
    let late = T0 + DAY;
    let mut fresh = repo.clone();
    let mut r = release.clone();
    r.expires = [T0 + 5 * DAY, T0 + 7 * DAY, T0 + 30 * DAY];
    r.publish(&mut fresh);
    c.check(
        error(&fx::updated(&state, &mut fresh, late)) == Some(Error::Expired(Role::Timestamp)),
        "repo: an expired trusted timestamp is not refreshed by a new file of the same version",
    );
    c.check(
        state.current().map(|c| c.timestamp.doc.header.expires) == Some(T0 + DAY),
        "repo: the equal-version fixture's trusted timestamp expires first",
    );
}

// ------------------------------------------------------------------ recovery

/// Fast-forward recovery resets the floors only when a timestamp or snapshot key is
/// removed, compared between the recovery reference and the final, unexpired root.
fn recovery(c: &mut Checks, keys: &Keys) {
    let (repo, release) = fx::standard(keys);
    let mut base = repo.clone();
    let state = trusted(keys, &mut base);
    // The attacker's fast-forward (timestamp key 3) is trusted: version 50.
    let mut attack = repo.clone();
    let mut evil = release.clone();
    evil.timestamp = 50;
    evil.publish(&mut attack);
    let attacked = fx::updated(&state, &mut attack, NOW).unwrap();
    let ts = |s: &TrustedState| s.floor(Role::Timestamp).version;
    let with_root = |root: &Root, signers: &[usize]| {
        let mut r = repo.clone();
        fx::put_root(&mut r, root, &fx::ROOT_SIGNERS);
        let mut rel = release_at(&release, 2);
        rel.signers[0] = signers.to_vec();
        rel.publish(&mut r);
        r
    };
    // Adding a timestamp key or a snapshot key resets nothing.
    let mut added = fx::standard_root(keys, 2);
    added.timestamp = keys.role(&[3, 10], 1);
    c.check(
        error(&fx::updated(&attacked, &mut with_root(&added, &[10]), NOW)) == Some(Error::Rollback(Role::Timestamp)),
        "repo: adding a timestamp key keeps the rollback floors",
    );
    let mut added = fx::standard_root(keys, 2);
    added.snapshot = keys.role(&[4, 11], 1);
    c.check(
        error(&fx::updated(&attacked, &mut with_root(&added, &[3]), NOW)) == Some(Error::Rollback(Role::Timestamp)),
        "repo: adding a snapshot key keeps the rollback floors",
    );
    // Removing one resets them.
    let mut removed = fx::standard_root(keys, 2);
    removed.snapshot = keys.role(&[11], 1);
    let mut r = repo.clone();
    fx::put_root(&mut r, &removed, &fx::ROOT_SIGNERS);
    let mut rel = release_at(&release, 2);
    rel.signers[1] = vec![11];
    rel.publish(&mut r);
    c.check(
        fx::updated(&attacked, &mut r, NOW).as_ref().map(ts) == Ok(2),
        "repo: removing a snapshot key resets the rollback floors",
    );
    // First and final root of a walk are compared: removed then re-added is no removal.
    let mut v2 = fx::standard_root(keys, 2);
    v2.timestamp = keys.role(&[10], 1);
    let mut v3 = fx::standard_root(keys, 3);
    v3.timestamp = keys.role(&[3, 10], 1);
    let mut r = repo.clone();
    fx::put_root(&mut r, &v2, &fx::ROOT_SIGNERS);
    fx::put_root(&mut r, &v3, &fx::ROOT_SIGNERS);
    release_at(&release, 2).publish(&mut r);
    c.check(
        error(&fx::updated(&attacked, &mut r, NOW)) == Some(Error::Rollback(Role::Timestamp)),
        "repo: a key removed and re-added within one walk resets nothing",
    );
    // Added in one step, removed in the next: the final root lacks key 3.
    let mut v2 = fx::standard_root(keys, 2);
    v2.timestamp = keys.role(&[3, 10], 1);
    let mut v3 = fx::standard_root(keys, 3);
    v3.timestamp = keys.role(&[10], 1);
    let mut r = repo.clone();
    fx::put_root(&mut r, &v2, &fx::ROOT_SIGNERS);
    fx::put_root(&mut r, &v3, &fx::ROOT_SIGNERS);
    let mut rel = release_at(&release, 2);
    rel.signers[0] = vec![10];
    rel.publish(&mut r);
    c.check(
        fx::updated(&attacked, &mut r, NOW).as_ref().map(ts) == Ok(2),
        "repo: a key removed over a three-root walk resets the floors",
    );
    // The reset waits for an unexpired final root and is not lost when it fails.
    let mut v2 = fx::standard_root(keys, 2);
    v2.timestamp = keys.role(&[10], 1);
    v2.header.expires = NOW;
    let mut r = repo.clone();
    fx::put_root(&mut r, &v2, &fx::ROOT_SIGNERS);
    let failed = repo_trust::update(&attacked, &mut r, NOW);
    c.check(
        failed.result == Err(Error::Expired(Role::Root)) && failed.state.root().header.version == 2 && ts(&failed.state) == 50,
        "repo: an expired final root keeps the new root but does not reset the floors",
    );
    let reloaded = TrustedState::load(&failed.state.to_bytes()).unwrap();
    let mut v3 = fx::standard_root(keys, 3);
    v3.timestamp = keys.role(&[10], 1);
    fx::put_root(&mut r, &v3, &fx::ROOT_SIGNERS);
    let mut rel = release_at(&release, 2);
    rel.signers[0] = vec![10];
    rel.publish(&mut r);
    c.check(
        fx::updated(&reloaded, &mut r, NOW).as_ref().map(ts) == Ok(2),
        "repo: the removal is still recovered from on the next update after a reload",
    );
}

// ------------------------------------------------------------------ root walks

fn walks(c: &mut Checks, keys: &Keys) {
    let (repo, release) = fx::standard(keys);
    let mut base = repo.clone();
    let state = trusted(keys, &mut base);
    // v2 and v3 expired, v4 valid: only the final root's expiry counts.
    let mut r = repo.clone();
    for v in 2..=4 {
        let mut root = fx::standard_root(keys, v);
        if v < 4 {
            root.header.expires = NOW;
        }
        fx::put_root(&mut r, &root, &fx::ROOT_SIGNERS);
    }
    release_at(&release, 2).publish(&mut r);
    c.check(
        fx::updated(&state, &mut r, NOW).as_ref().map(|s| s.root().header.version) == Ok(4),
        "repo: a walk over expired intermediate roots to a valid root v4 succeeds",
    );
    let mut root = fx::standard_root(keys, 5);
    root.header.expires = NOW;
    fx::put_root(&mut r, &root, &fx::ROOT_SIGNERS);
    let got = repo_trust::update(&state, &mut r, NOW);
    c.check(
        got.result == Err(Error::Expired(Role::Root)) && got.state.root().header.version == 5,
        "repo: an expired final root v5 fails but is kept",
    );
    // Current files are re-checked under a new root.
    let mut v2 = fx::standard_root(keys, 2);
    v2.targets = keys.role(&[11], 1);
    let mut r = repo.clone();
    fx::put_root(&mut r, &v2, &fx::ROOT_SIGNERS);
    let got = repo_trust::update(&state, &mut r, NOW);
    c.check(
        got.result == Err(Error::Signature(Role::Targets))
            && got.state.last_targets().is_none()
            && got.state.floor(Role::Targets).version == 1,
        "repo: trusted targets that fail the new root's threshold are dropped, floors kept",
    );
    let mut v2 = fx::standard_root(keys, 2);
    v2.targets = keys.role(&[5, 6, 11], 1);
    let mut r = repo.clone();
    fx::put_root(&mut r, &v2, &fx::ROOT_SIGNERS);
    r.fetches = 0;
    let got = repo_trust::update(&state, &mut r, NOW);
    c.check(
        got.result.is_ok() && got.state.current().is_some() && r.fetches == 3,
        "repo: trusted files that still verify under a new root are kept",
    );
    // TooManyRoots at its bound: 1,024 new roots are walked, 1,025 are refused.
    let mut chain = Repo::default();
    let mut root = fx::standard_root(keys, 1);
    root.root = keys.role(&[0], 1);
    fx::put_root(&mut chain, &root, &[0]);
    release.publish(&mut chain);
    let start = fx::updated(&repo_trust::bootstrap(NAME, &fx::anchor(&chain, 1), &mut chain, NOW).unwrap(), &mut chain, NOW).unwrap();
    for v in 2..=repo_trust::MAX_ROOT_STEPS + 1 {
        root.header.version = v;
        fx::put_root(&mut chain, &root, &[0]);
    }
    c.check(
        fx::updated(&start, &mut chain, NOW).as_ref().map(|s| s.root().header.version) == Ok(repo_trust::MAX_ROOT_STEPS + 1),
        "repo: an update walks exactly 1,024 new roots",
    );
    root.header.version = repo_trust::MAX_ROOT_STEPS + 2;
    fx::put_root(&mut chain, &root, &[0]);
    let got = repo_trust::update(&start, &mut chain, NOW);
    c.check(
        got.result == Err(Error::TooManyRoots) && got.state.root().header.version == repo_trust::MAX_ROOT_STEPS + 1,
        "repo: a 1,025th new root gives TooManyRoots and keeps the 1,024 accepted",
    );
}

// ------------------------------------------------------------------ clock

fn clock(c: &mut Checks, keys: &Keys) {
    let (mut repo, release) = fx::standard(keys);
    let state = trusted(keys, &mut repo);
    let early = T0 - CLOCK_SKEW - 1;
    let got = repo_trust::update(&state, &mut repo.clone(), early);
    c.check(
        got.result == Err(Error::Clock) && got.state == state,
        "repo: a clock before trusted time gives Clock",
    );
    c.check(state.targets(early).err() == Some(Error::Clock), "repo: trusted targets refuse a clock before trusted time");
    c.check(state.targets(T0 - CLOCK_SKEW).is_ok(), "repo: a clock within the skew tolerance is accepted");
    let mut future = repo.clone();
    // All three roles at version 2: naming another file as snapshot 1 would be a
    // Rollback(Snapshot) before the clock is checked.
    let mut r = release_at(&release, 2);
    r.issued = NOW + CLOCK_SKEW + 1;
    r.expires = [NOW + 2 * DAY; 3];
    r.publish(&mut future);
    c.check(
        error(&fx::updated(&state, &mut future, NOW)) == Some(Error::Clock),
        "repo: metadata issued after now plus the tolerance gives Clock",
    );
    let fresh = repo_trust::bootstrap(NAME, &fx::anchor(&repo, 1), &mut repo, NOW).unwrap();
    c.check(
        repo_trust::bootstrap(NAME, &fx::anchor(&repo, 1), &mut repo, T0 - 20 * DAY).err() == Some(Error::Clock),
        "repo: bootstrap refuses a clock before the root was issued",
    );
    c.check(
        error(&fx::updated(&fresh, &mut repo, T0 - 20 * DAY)) == Some(Error::Clock),
        "repo: update refuses a clock before the trusted root was issued",
    );
}

// ------------------------------------------------------------------ trusted state

fn state(c: &mut Checks, keys: &Keys) {
    let (mut repo, _) = fx::standard(keys);
    let root_only = repo_trust::bootstrap(NAME, &fx::anchor(&repo, 1), &mut repo, NOW).unwrap();
    let full = fx::updated(&root_only, &mut repo, NOW).unwrap();
    for (state, what) in [(&root_only, "root-only"), (&full, "complete")] {
        let bytes = state.to_bytes();
        let loaded = TrustedState::load(&bytes);
        c.check(loaded.as_ref() == Ok(state), &format!("repo: {} trusted state round trip", what));
        c.check(loaded.map(|s| s.to_bytes()) == Ok(bytes), &format!("repo: {} trusted state re-serialises identically", what));
    }
    let bytes = full.to_bytes();
    let text = core::str::from_utf8(&bytes).unwrap();
    let value = json::parse(&bytes).unwrap();
    let mut variants: Vec<(String, &str)> = vec![
        (String::new(), "empty input"),
        (text.replace("spam-repository-state", "spam-repository-stat"), "a wrong type"),
        (edit(text, &["spec"], n("2")), "an unknown spec"),
        (edit(text, &["floors", "timestamp", "version"], n("2")), "a floor not matching current"),
        (edit(text, &["floors", "snapshot", "issued"], n("1")), "an issued floor below current"),
        (edit(text, &["files", "targets"], s("{}")), "a malformed stored file"),
        (edit(text, &["files", "targets"], n("1")), "a stored file that is not a string"),
        (edit(text, &["extra"], n("1")), "an unknown field"),
        (edit(text, &["files"], None), "a missing files field"),
        (edit(text, &["recovery"], None), "a missing recovery field"),
        (edit(text, &["recovery", "timestamp"], Some(Json::Array(vec![]))), "an empty recovery key list"),
        (edit(text, &["recovery", "snapshot"], Some(Json::Array(vec![Json::String(hex(&keys.key(4))), Json::String(hex(&keys.key(4)))]))), "a duplicate recovery key"),
        (edit(text, &["recovery", "snapshot", "0"], s("zz")), "a malformed recovery key"),
    ];
    let root_text = value.get("root").and_then(Json::as_str).unwrap().to_string();
    let snapshot_text = value.get("files").and_then(|c| c.get("snapshot")).and_then(Json::as_str).unwrap().to_string();
    variants.push((edit(text, &["root"], s(&root_text.replacen("slopinux-test", "slopinux-tesu", 1))), "a tampered root"));
    variants.push((edit(text, &["files", "targets"], s(&snapshot_text)), "swapped stored files"));
    variants.push((
        edit(&root_only.to_bytes().iter().map(|&b| b as char).collect::<String>(), &["floors", "targets", "issued"], n("5")),
        "an issued time without a version",
    ));
    for (input, what) in variants {
        c.check(
            TrustedState::load(input.as_bytes()).err() == Some(Error::State),
            &format!("repo: trusted state with {} gives State", what),
        );
    }
    let mut huge = bytes.clone();
    huge.resize(repo_trust::MAX_STATE + 1, b' ');
    c.check(TrustedState::load(&huge).err() == Some(Error::State), "repo: trusted state above its bound gives State");
}

/// The `references` member of a state as JSON text per child (`None` for `null`).
fn named_references(state: &TrustedState) -> [Option<String>; 2] {
    let value = json::parse(&state.to_bytes()).unwrap();
    ["snapshot", "targets"].map(|r| {
        let reference = value.get("references").and_then(|v| v.get(r)).unwrap();
        (*reference != Json::Null).then(|| json::to_string(reference))
    })
}

/// A state as an earlier build wrote it: no `references`.
fn without_references(state: &TrustedState) -> String {
    let text = String::from_utf8(state.to_bytes()).unwrap();
    edit(&text, &["references"], None)
}

/// The trusted state's named references (PR #109 re-review P2; owner answer to
/// question 193: format 1, the member always written, a state without it read as
/// having the references its stored parent files name): round trips, states written
/// by earlier builds, hostile reference values and the recovery reset.
fn state_formats(c: &mut Checks, keys: &Keys) {
    let (mut repo, release) = fx::standard(keys);
    let root_only = repo_trust::bootstrap(NAME, &fx::anchor(&repo, 1), &mut repo, NOW).unwrap();
    let full = fx::updated(&root_only, &mut repo, NOW).unwrap();
    release_at(&release, 2).publish(&mut repo);
    let full2 = fx::updated(&full, &mut repo, NOW).unwrap();
    let sn2 = repo.files[&repository::snapshot_path(2)].clone();
    let tg2 = repo.files[&repository::targets_path(2)].clone();
    // Release 2 interrupted at targets: timestamp 2 and snapshot 2 (naming targets 2)
    // stored, targets 1 still the stored targets file.
    let mut no_targets = repo.clone();
    no_targets.files.remove(&repository::targets_path(2));
    let interrupted = repo_trust::update(&full, &mut no_targets, NOW).state;
    // A root raising the timestamp threshold drops timestamp 2; snapshot 2 stays.
    let rooted = |timestamp: &[usize], threshold: u64, version: u64, base: &Repo| {
        let mut repo = base.clone();
        let mut root = fx::standard_root(keys, version);
        root.timestamp = keys.role(timestamp, threshold);
        fx::put_root(&mut repo, &root, &fx::ROOT_SIGNERS);
        repo.files.remove(repository::TIMESTAMP_PATH);
        repo
    };
    let raised = rooted(&[3, 10], 2, 2, &repo);
    let dropped = repo_trust::update(&full2, &mut raised.clone(), NOW);
    c.check(dropped.result == Err(Error::Missing(Role::Timestamp)), "repo: a root raising the timestamp threshold without a timestamp is kept");
    let dropped = dropped.state;
    c.check(
        dropped.current().is_none() && named_references(&full2) == named_references(&dropped),
        "repo: the named references outlive the dropped timestamp file",
    );

    // Round trips; the state is written as spec 1 with `references` always present.
    let floors = |s: &TrustedState| [Role::Timestamp, Role::Snapshot, Role::Targets].map(|r| s.floor(r).version);
    c.check(floors(&interrupted) == [2, 2, 1], "repo: release 2 interrupted at targets keeps timestamp and snapshot 2");
    for (state, what) in [(&root_only, "root-only"), (&full2, "complete"), (&interrupted, "interrupted"), (&dropped, "dropped-parent")] {
        let bytes = state.to_bytes();
        let loaded = TrustedState::load(&bytes);
        c.check(
            loaded.as_ref() == Ok(state) && loaded.map(|s| s.to_bytes()) == Ok(bytes.clone()),
            &format!("repo: {} state with references round trip", what),
        );
        let value = json::parse(&bytes).unwrap();
        c.check(
            value.get("spec") == Some(&Json::from_u64(1)) && value.get("references").is_some(),
            &format!("repo: a {} state is written as spec 1 with references", what),
        );
    }
    c.check(named_references(&root_only) == [None, None], "repo: a root-only state names no references");
    // A state without `references` (an earlier build) is read with the references the
    // stored parent files name and written back with the member, same trusted content.
    for (state, what) in [(&root_only, "root-only"), (&full, "complete"), (&full2, "release-2")] {
        let loaded = TrustedState::load(without_references(state).as_bytes());
        c.check(
            loaded.as_ref() == Ok(state) && loaded.map(|s| s.to_bytes()) == Ok(state.to_bytes()),
            &format!("repo: a {} state without references loads and is rewritten with them", what),
        );
    }
    // Without a stored timestamp file such a state has no snapshot reference.
    let earlier = TrustedState::load(without_references(&dropped).as_bytes());
    c.check(
        earlier.as_ref().map(named_references) == Ok([None, named_references(&dropped)[1].clone()]),
        "repo: a state without references or a stored timestamp loads with no snapshot reference",
    );
    // The derived references are checked like stored ones (review P3-1): a release-2
    // state with release 1's timestamp (naming snapshot 1, below the snapshot floor 2),
    // or with release 1's snapshot (naming targets 1, below the targets floor 2), is
    // refused at once instead of loading and then failing after the next save.
    let release_1 = json::parse(&full.to_bytes()).unwrap();
    for role in ["timestamp", "snapshot"] {
        let file = release_1.get("files").and_then(|f| f.get(role)).cloned();
        let floor = release_1.get("floors").and_then(|f| f.get(role)).cloned();
        let mixed = edit(&edit(&without_references(&full2), &["files", role], file), &["floors", role], floor);
        let loaded = TrustedState::load(mixed.as_bytes());
        c.check(
            loaded.as_ref().err() == Some(&Error::State),
            &format!(
                "repo: a state without references with release 1's {} below the child floor gives State (load {:?}, reload {:?})",
                role,
                loaded.as_ref().map(|_| ()),
                loaded.as_ref().map(|s| TrustedState::load(&s.to_bytes()).map(|_| ()))
            ),
        );
    }

    // Hostile values of `references`: every one gives State.
    let text = |s: &TrustedState| String::from_utf8(s.to_bytes()).unwrap();
    let reference = |version: u64, length: u64, sha256: &str| {
        Some(json::parse(format!("{{\"version\":{},\"length\":{},\"sha256\":\"{}\"}}", version, length, sha256).as_bytes()).unwrap())
    };
    let sha = hex(&package::sha256(&sn2));
    let other = hex(&[0x11; 32]);
    let len = sn2.len() as u64;
    let refs = ["references", "snapshot"];
    let d = text(&dropped);
    let f = text(&full2);
    let r = text(&root_only);
    let variants: Vec<(String, &str)> = vec![
        (edit(&d, &["spec"], n("2")), "spec 2"),
        (edit(&d, &["spec"], n("0")), "spec 0"),
        (edit(&d, &["spec"], s("2")), "spec as a string"),
        (edit(&d, &["spec"], n("2.0")), "spec as a fraction"),
        (edit(&d, &["references"], Some(Json::Null)), "null references"),
        (edit(&d, &["references"], Some(Json::Array(vec![]))), "references as an array"),
        (edit(&d, &["references", "extra"], Some(Json::Null)), "an unknown reference"),
        (edit(&d, &["references", "targets"], None), "a missing targets reference"),
        (edit(&d, &refs, n("2")), "a reference as a number"),
        (edit(&d, &refs, s(&sha)), "a reference as a string"),
        (edit(&d, &refs, Some(Json::Array(vec![]))), "a reference as an array"),
        (edit(&d, &["references", "snapshot", "sha256"], None), "a reference without its digest"),
        (edit(&d, &["references", "snapshot", "extra"], n("1")), "a reference with an unknown field"),
        (edit(&d, &["references", "snapshot", "version"], s("2")), "a reference version as a string"),
        (edit(&d, &["references", "snapshot", "version"], n("-1")), "a negative reference version"),
        (edit(&d, &["references", "snapshot", "version"], n("18446744073709551616")), "a reference version above u64"),
        (edit(&d, &refs, reference(0, len, &sha)), "a reference version 0"),
        (edit(&d, &refs, reference(3, 0, &sha)), "a reference length 0"),
        (edit(&d, &refs, reference(3, MAX_SNAPSHOT as u64 + 1, &sha)), "a snapshot reference above the snapshot bound"),
        (edit(&d, &["references", "targets", "length"], n(&(MAX_TARGETS as u64 + 1).to_string())), "a targets reference above the targets bound"),
        (edit(&d, &refs, reference(3, len, &sha[1..])), "a short reference digest"),
        (edit(&d, &refs, reference(3, len, &sha.to_uppercase())), "an upper-case reference digest"),
        (edit(&d, &refs, reference(3, len, &format!("{}zz", &sha[2..]))), "a reference digest that is not hex"),
        (edit(&d, &refs, reference(1, len, &sha)), "a reference below the snapshot floor"),
        (edit(&d, &refs, reference(2, len, &other)), "a reference naming another file at the stored snapshot's version"),
        (edit(&d, &refs, reference(2, len + 1, &sha)), "a reference with another length at the stored snapshot's version"),
        (edit(&f, &refs, Some(Json::Null)), "no reference although a timestamp is stored"),
        (edit(&f, &refs, reference(3, len, &other)), "a reference the stored timestamp does not name"),
        (edit(&f, &["references", "targets"], Some(Json::Null)), "no targets reference although a snapshot is stored"),
        (edit(&r, &refs, reference(1, len, &sha)), "a snapshot reference without a timestamp floor"),
        // Review P3-3: the stored snapshot names targets 2, the stored targets file is
        // version 1, so only the comparison with the parent's reference refuses these.
        (edit(&text(&interrupted), &["references", "targets"], reference(2, tg2.len() as u64, &other)), "a targets reference with the named version and another digest"),
        (edit(&text(&interrupted), &["references", "targets"], reference(2, tg2.len() as u64 + 1, &hex(&package::sha256(&tg2)))), "a targets reference with the named version and another length"),
        (edit(&r, &["references", "targets"], reference(1, len, &sha)), "a targets reference without a snapshot floor"),
    ];
    for (input, what) in variants {
        c.check(TrustedState::load(input.as_bytes()).err() == Some(Error::State), &format!("repo: trusted state with {} gives State", what));
    }
    // Values that describe a reachable state load: a reference above the stored
    // snapshot (an interrupted refresh), or none at all (a state an earlier build
    // wrote after its timestamp file was dropped).
    for (input, what) in [(edit(&d, &refs, reference(3, len, &other)), "a reference above the stored snapshot"), (edit(&d, &refs, Some(Json::Null)), "no reference and no stored timestamp")] {
        let loaded = TrustedState::load(input.as_bytes());
        c.check(loaded.map(|s| s.to_bytes()) == Ok(format!("{}\n", input).into_bytes()), &format!("repo: trusted state with {} loads", what));
    }

    // The reset: a later root that only adds a timestamp key keeps the references; one
    // that removes a timestamp key (recovery, TUF 5.3.11) forgets them with the floors.
    let added = repo_trust::update(&dropped, &mut rooted(&[3, 10, 12], 2, 3, &raised), NOW).state;
    c.check(
        added.root().header.version == 3 && named_references(&added) == named_references(&dropped) && floors(&added) == [2, 2, 2],
        "repo: a root adding a timestamp key keeps the named references",
    );
    let removed = repo_trust::update(&dropped, &mut rooted(&[10], 1, 3, &raised), NOW).state;
    c.check(
        removed.root().header.version == 3 && named_references(&removed) == [None, None] && floors(&removed) == [0, 0, 0],
        "repo: a root removing a timestamp key forgets the named references with the floors",
    );
}

// ------------------------------------------------------------------ packages and selection

fn packages(c: &mut Checks, keys: &Keys) {
    let (mut repo, _) = fx::standard(keys);
    let state = trusted(keys, &mut repo);
    let targets = state.targets(NOW).unwrap();
    let entry = targets.versions("fixture")[0].clone();
    let archive = repo.files[&fx::package_path("1.2.3")].clone();
    let ok = repository::check_package(&entry, &archive);
    c.check(
        ok.as_ref().map(|(p, k)| p.metadata().contains("1.2.3") && *k == keys.key(fx::PUBLISHER)).unwrap_or(false),
        "repo: a listed archive signed by its publisher key is trusted",
    );
    c.check(repository::fetch_package(&mut repo, &entry).is_ok(), "repo: fetch_package reads and checks an archive");
    let mut flipped = archive.clone();
    let at = flipped.len() / 2;
    flipped[at] ^= 1;
    c.check(
        repository::check_package(&entry, &flipped).err() == Some(Error::PackageDigest),
        "repo: a tampered package (digest mismatch) gives PackageDigest",
    );
    let mut longer = archive.clone();
    longer.push(0);
    c.check(
        repository::check_package(&entry, &longer).err() == Some(Error::PackageLength),
        "repo: a tampered package (size mismatch) gives PackageLength",
    );
    let mut bigger = repo.clone();
    bigger.files.insert(fx::package_path("1.2.3"), longer);
    c.check(
        repository::fetch_package(&mut bigger, &entry).err() == Some(Error::PackageLength),
        "repo: fetching an oversized archive gives PackageLength",
    );
    let foreign = fx::archive("1.2.3", 9);
    let mut listed = entry.clone();
    listed.length = foreign.len() as u64;
    listed.sha256 = package::sha256(&foreign);
    c.check(
        repository::check_package(&listed, &foreign).err() == Some(Error::PackageKey),
        "repo: a package signed by a key the metadata does not name gives PackageKey",
    );
    let mut two = listed.clone();
    two.keys = vec![keys.key(fx::PUBLISHER), keys.key(9)];
    c.check(repository::check_package(&two, &foreign).is_ok(), "repo: any of the named publisher keys may sign");
    let mut mismatch = entry.clone();
    mismatch.runtime = vec!["libgreet@>=2.0.0".to_string()];
    c.check(
        repository::check_package(&mismatch, &archive).err() == Some(Error::PackageMismatch),
        "repo: dependency information differing from the package gives PackageMismatch",
    );
    // D-114: the entry repeats the package's description (for `spam search`).
    c.check(entry.description == "Test package", "repo: describe copies the package description");
    let mut described = entry.clone();
    described.description = "Another description".to_string();
    c.check(
        repository::check_package(&described, &archive).err() == Some(Error::PackageMismatch),
        "repo: a description differing from the package gives PackageMismatch",
    );
    let mut renamed = entry.clone();
    renamed.version = "1.2.4".to_string();
    c.check(
        repository::check_package(&renamed, &archive).err() == Some(Error::PackageMismatch),
        "repo: a version differing from the package gives PackageMismatch",
    );
    let mut garbage = vec![0u8; 200];
    garbage[..8].copy_from_slice(package::MAGIC);
    let mut junk = entry.clone();
    junk.length = 200;
    junk.sha256 = package::sha256(&garbage);
    c.check(
        matches!(repository::check_package(&junk, &garbage), Err(Error::Package(_)) | Err(Error::PackageKey)),
        "repo: a listed but invalid archive is refused",
    );
    let mut remote = entry.clone();
    remote.url = "https://example.org/pkg/fixture.slpkg".to_string();
    c.check(
        repository::fetch_package(&mut repo, &remote).err() == Some(Error::Location),
        "repo: a path transport refuses an absolute URL with Location",
    );
    let mut missing = entry.clone();
    missing.url = "packages/none.slpkg".to_string();
    c.check(
        repository::fetch_package(&mut repo, &missing).err() == Some(Error::PackageTransport(FetchError::NotFound)),
        "repo: a missing archive gives PackageTransport(NotFound)",
    );
    // Decision 7: the first repository with the name wins entirely.
    let mut a = targets.clone();
    a.packages.retain(|t| t.version == "1.0.0");
    let mut b = targets.clone();
    let mut world = b.packages[0].clone();
    world.name = "world".to_string();
    b.packages.push(world);
    let empty = Targets {
        header: targets.header.clone(),
        packages: Vec::new(),
        recipes: Vec::new(),
        unread: Vec::new(),
        removed: Vec::new(),
    };
    use repository::{Selection, Source};
    let order = [Source::Verified(&empty), Source::Verified(&a), Source::Verified(&b)];
    let picked = repository::select(&order, "fixture", "x86_64");
    c.check(
        matches!(&picked, Selection::Found(1, v) if v.iter().map(|t| t.version.as_str()).collect::<Vec<_>>() == ["1.0.0"]),
        "repo: the first repository with the name wins and versions are not mixed",
    );
    c.check(matches!(repository::select(&order, "world", "x86_64"), Selection::Found(2, _)), "repo: a name only a later repository has comes from it");
    c.check(repository::select(&order, "absent", "x86_64") == Selection::Absent, "repo: an absent name selects no repository");
    // Owner decision (D-091): a repository counts only if it lists the name for the
    // architecture being installed for ("any" fits every architecture).
    let only = |arch: &str, versions: &[&str]| {
        let mut t = targets.clone();
        t.packages.retain(|p| versions.contains(&p.version.as_str()));
        for p in t.packages.iter_mut() {
            p.architecture = vec![arch.to_string()];
        }
        t
    };
    let arm = only("aarch64", &["1.0.0", "1.2.3"]);
    let old = only("x86_64", &["1.0.0"]);
    let new = only("x86_64", &["1.2.3"]);
    let any = only("any", &["1.0.0"]);
    let mut both = only("aarch64", &["1.0.0"]);
    both.packages[0].architecture.push("x86_64".to_string());
    let versions = |sel: &Selection| match sel {
        Selection::Found(i, v) => Some((*i, v.iter().map(|t| t.version.clone()).collect::<Vec<_>>())),
        _ => None,
    };
    c.check(
        versions(&repository::select(&[Source::Verified(&arm), Source::Verified(&new)], "fixture", "x86_64")) == Some((1, vec!["1.2.3".to_string()])),
        "repo: a repository with the name only for another architecture is skipped",
    );
    c.check(
        versions(&repository::select(&[Source::Verified(&both), Source::Verified(&new)], "fixture", "x86_64")) == Some((0, vec!["1.0.0".to_string()])),
        "repo: a repository with the name for both architectures wins entirely over a newer later one",
    );
    c.check(
        versions(&repository::select(&[Source::Verified(&old), Source::Verified(&new)], "fixture", "x86_64")) == Some((0, vec!["1.0.0".to_string()])),
        "repo: the first repository usable on the architecture wins even with an older version",
    );
    c.check(
        versions(&repository::select(&[Source::Verified(&arm), Source::Verified(&arm), Source::Verified(&any)], "fixture", "x86_64")) == Some((2, vec!["1.0.0".to_string()])),
        "repo: repositories without the architecture are skipped and an any-architecture entry fits",
    );
    c.check(
        repository::select(&[Source::Verified(&arm)], "fixture", "x86_64") == Selection::Absent,
        "repo: a name listed for no usable architecture is absent",
    );
    let mut mixed = arm.clone();
    mixed.packages.extend(new.packages.iter().cloned());
    c.check(
        versions(&repository::select(&[Source::Verified(&mixed)], "fixture", "x86_64")) == Some((0, vec!["1.2.3".to_string()])),
        "repo: the winner returns only its entries usable on the architecture",
    );
    // An unavailable earlier repository is never silently skipped.
    let down = Source::Unavailable { reason: Error::Expired(Role::Timestamp), last: None };
    let order = [Source::Verified(&empty), down, Source::Verified(&b)];
    c.check(
        repository::select(&order, "fixture", "x86_64") == Selection::Unavailable(1, Error::Expired(Role::Timestamp)),
        "repo: an unavailable repository without last metadata blocks a name a later one has",
    );
    c.check(
        repository::select(&order, "absent", "x86_64") == Selection::Unavailable(1, Error::Expired(Role::Timestamp)),
        "repo: an unavailable repository without last metadata blocks an absent name",
    );
    // Owner decision (D-091): with last trusted metadata, an unavailable repository
    // blocks only the names it listed (for the architecture); it never supplies them.
    let down_old = Source::Unavailable { reason: Error::Missing(Role::Targets), last: Some(&old) };
    let order = [down_old, Source::Verified(&b)];
    c.check(
        repository::select(&order, "fixture", "x86_64") == Selection::Unavailable(0, Error::Missing(Role::Targets)),
        "repo: an unavailable repository blocks a name its last metadata listed",
    );
    c.check(
        matches!(repository::select(&order, "world", "x86_64"), Selection::Found(1, _)),
        "repo: an unavailable repository lets a later one supply a name it never listed",
    );
    let order = [Source::Unavailable { reason: Error::Expired(Role::Targets), last: Some(&arm) }, Source::Verified(&new)];
    c.check(
        matches!(repository::select(&order, "fixture", "x86_64"), Selection::Found(1, _)),
        "repo: an unavailable repository that listed the name only for another architecture does not block it",
    );
    // A name listed only in a skipped entry is an error, not a fall-through, and a
    // skipped entry never shadows a package entry of the same name.
    let text = targets.document().unwrap();
    let mut recipe_only = Targets::parse(&edit(&text, &["packages", "1", "kind"], s("recipe"))).unwrap();
    recipe_only.packages.clear();
    let shadowed = Targets::parse(&edit(&text, &["packages", "2"], Some(json::parse(b"{\"kind\":\"recipe\",\"name\":\"fixture\"}").unwrap()))).unwrap();
    c.check(
        repository::select(&[Source::Verified(&recipe_only), Source::Verified(&b)], "fixture", "x86_64") == Selection::Unsupported(0),
        "repo: a name listed only as a recipe gives Unsupported, not a later repository",
    );
    c.check(
        versions(&repository::select(&[Source::Verified(&shadowed)], "fixture", "x86_64")).map(|v| v.1.len()) == Some(2),
        "repo: a recipe entry does not shadow package entries of the same name",
    );
    c.check(
        repository::select(&[Source::Unavailable { reason: Error::Clock, last: Some(&recipe_only) }, Source::Verified(&b)], "fixture", "x86_64")
            == Selection::Unavailable(0, Error::Clock),
        "repo: an unavailable repository that listed the name as a recipe blocks it",
    );
    let order = [Source::Verified(&a), down];
    c.check(matches!(repository::select(&order, "fixture", "x86_64"), Selection::Found(0, _)), "repo: an unavailable repository after the winner is not consulted");
    // describe() reproduces the entry the fixture listed.
    let described = repository::describe(&archive, &entry.url, &entry.keys);
    c.check(described.as_ref() == Ok(&entry), "repo: describe builds the listed entry from the archive");
    c.check(
        repository::describe(&archive, &entry.url, &[keys.key(9)]).err() == Some(Error::PackageKey),
        "repo: describe refuses an archive the keys did not sign",
    );
}

// ------------------------------------------------------------------ mutation

/// Single-bit mutation of signed metadata never verifies: every 7th byte here (the
/// generated-input program flips one bit in every byte of every role's file).
fn mutations(c: &mut Checks, keys: &Keys) {
    let (state, files) = fx::mutation_fixture(keys);
    let mut accepted = 0;
    let mut tried = 0;
    for (repo, path) in &files {
        c.check(fx::updated(&state, &mut repo.clone(), NOW).is_ok(), &format!("repo: mutation fixture for {} verifies", path));
        let original = repo.files[path].clone();
        for at in (0..original.len()).step_by(7) {
            let mut bad = repo.clone();
            let mut bytes = original.clone();
            bytes[at] ^= 1 << (at % 8);
            bad.files.insert(path.clone(), bytes);
            tried += 1;
            if fx::updated(&state, &mut bad, NOW).is_ok() {
                accepted += 1;
            }
        }
    }
    c.check(accepted == 0 && tried > 100, &format!("repo: {} single-bit mutations of signed metadata, {} verified", tried, accepted));
    // The same for snapshot and targets with every listing above re-signed, so the
    // hash binding cannot catch the change and only their own signatures can.
    let mut accepted = 0;
    let mut tried = 0;
    let mut signature = 0;
    for (repo, path) in files.iter().skip(2) {
        let original = repo.files[path].clone();
        let unchanged = fx::relisted(repo, path, original.clone());
        c.check(fx::updated(&state, &mut unchanged.clone(), NOW).is_ok(), &format!("repo: re-listed fixture for {} verifies", path));
        for at in (0..original.len()).step_by(7) {
            let mut bytes = original.clone();
            bytes[at] ^= 1 << (at % 8);
            let mut bad = fx::relisted(repo, path, bytes);
            tried += 1;
            match fx::updated(&state, &mut bad, NOW) {
                Ok(_) => accepted += 1,
                Err(Error::Signature(_)) => signature += 1,
                Err(_) => {}
            }
        }
    }
    c.check(
        accepted == 0 && signature > 50,
        &format!("repo: {} re-listed snapshot/targets mutations, {} verified, {} refused by signature", tried, accepted, signature),
    );
}

// ------------------------------------------------------------------ local directory

extern "C" {
    fn link(old: *const core::ffi::c_char, new: *const core::ffi::c_char) -> i32;
    fn mknod(path: *const core::ffi::c_char, mode: u32, dev: u64) -> i32;
}

fn local(c: &mut Checks, keys: &Keys) {
    let (repo, _) = fx::standard(keys);
    let mut cwd = [0u8; 4096];
    // SAFETY: the buffer is writable for exactly its length; getcwd terminates it.
    if unsafe { sloplibc::ffi::getcwd(cwd.as_mut_ptr().cast(), cwd.len()) }.is_null() {
        c.check(false, "repo: getcwd for the local repository test");
        return;
    }
    let end = cwd.iter().position(|&b| b == 0).unwrap_or(0);
    let cwd = core::str::from_utf8(&cwd[..end]).unwrap().trim_end_matches('/').to_string();
    let top = format!("{}/repo-local", cwd);
    let dot = spam::fs::cstr(".").unwrap();
    // SAFETY: dot is terminated; the descriptor is owned by the Fd below.
    let fd = unsafe { sloplibc::ffi::openat(sloplibc::ffi::AT_FDCWD, dot.as_ptr(), sloplibc::ffi::O_DIRECTORY) };
    if fd < 0 {
        c.check(false, "repo: open the scratch directory");
        return;
    }
    let scratch = spam::fs::Fd(fd);
    let root = scratch.mkdir("repo-local").unwrap();
    for (path, bytes) in &repo.files {
        let mut dir = root.dir(".").unwrap();
        let mut parts: Vec<&str> = path.split('/').collect();
        let leaf = parts.pop().unwrap();
        for part in parts {
            dir = match dir.dir(part) {
                Ok(d) => d,
                Err(_) => dir.mkdir(part).unwrap(),
            };
        }
        dir.write_new(leaf, bytes).unwrap();
    }
    let mut local = match LocalDirectory::open(&top) {
        Ok(l) => l,
        Err(e) => {
            c.check(false, &format!("repo: open a local repository directory ({:?})", e));
            return;
        }
    };
    let state = repo_trust::bootstrap(NAME, &fx::anchor(&repo, 1), &mut local, NOW);
    let updated = state.and_then(|s| fx::updated(&s, &mut local, NOW));
    c.check(updated.is_ok(), "repo: bootstrap and update from a local directory");
    if let Ok(s) = &updated {
        let entry = s.targets(NOW).unwrap().versions("fixture")[0].clone();
        c.check(repository::fetch_package(&mut local, &entry).is_ok(), "repo: local archive fetch and check");
    }
    c.check(local.fetch("absent.json", 10).err() == Some(FetchError::NotFound), "repo: local missing file is NotFound");
    c.check(local.fetch("metadata/none/1.json", 10).err() == Some(FetchError::NotFound), "repo: local missing directory is NotFound");
    c.check(local.fetch("../repo-local/repository.json", 1 << 20).err() == Some(FetchError::Refused), "repo: local parent path is Refused");
    c.check(local.fetch("/etc/passwd", 1 << 20).err() == Some(FetchError::Refused), "repo: local absolute path is Refused");
    c.check(local.fetch("repository.json", 10).err() == Some(FetchError::TooLarge), "repo: local file above the bound is TooLarge");
    c.check(local.fetch("metadata", 1 << 20).err() == Some(FetchError::Refused), "repo: local directory as file is Refused");
    // Owner decision (D-091): hard-linked files are read (their content is verified).
    let name = |t: &str| spam::fs::cstr(&format!("repo-local/{}", t)).unwrap();
    // SAFETY: both paths are terminated strings; the call creates one directory entry.
    let linked = unsafe { link(name("repository.json").as_ptr(), name("hard.json").as_ptr()) };
    c.check(linked == 0, "repo: create a hard link in the local repository");
    c.check(
        local.fetch("hard.json", 1 << 20).as_ref().map(Vec::len) == Ok(repo.files[repository::TIMESTAMP_PATH].len()),
        "repo: a hard-linked file in a local repository is read",
    );
    c.check(
        local.fetch("repository.json", 1 << 20).is_ok() && fx::updated(&updated.clone().unwrap(), &mut local, NOW).is_ok(),
        "repo: the hard-linked original still updates",
    );
    // SAFETY: the path is terminated; S_IFIFO with permission bits creates a FIFO.
    let fifo = unsafe { mknod(name("fifo.json").as_ptr(), 0o010_600, 0) };
    c.check(fifo == 0, "repo: create a FIFO in the local repository");
    c.check(local.fetch("fifo.json", 1 << 20).err() == Some(FetchError::Refused), "repo: a local FIFO is Refused without blocking");
    let big = vec![b' '; 4097];
    root.write_new("big.json", &big).unwrap();
    c.check(local.fetch("big.json", 4096).err() == Some(FetchError::TooLarge), "repo: a local file one byte above the bound is TooLarge");
    c.check(local.fetch("big.json", 4097).map(|b| b.len()) == Ok(4097), "repo: a local file exactly at the bound is read");
    root.link("linked.json", "repository.json").unwrap();
    c.check(local.fetch("linked.json", 1 << 20).err() == Some(FetchError::Refused), "repo: local final symlink is Refused");
    root.link("meta", "metadata").unwrap();
    c.check(local.fetch("meta/root/1.json", 1 << 20).err() == Some(FetchError::Refused), "repo: local directory symlink is Refused");
    scratch.link("repo-link", "repo-local").unwrap();
    c.check(
        LocalDirectory::open(&format!("{}/repo-link", cwd)).err() == Some(FetchError::Refused),
        "repo: a symlink in the repository path is Refused",
    );
    c.check(LocalDirectory::open("repo-local").err() == Some(FetchError::Refused), "repo: a relative repository path is Refused");
    c.check(
        LocalDirectory::open(&format!("{}/../repo-local", cwd)).err() == Some(FetchError::Refused),
        "repo: a repository path with .. is Refused",
    );
    c.check(
        LocalDirectory::open(&format!("{}/absent", cwd)).err() == Some(FetchError::NotFound),
        "repo: a missing repository directory is NotFound",
    );
}
