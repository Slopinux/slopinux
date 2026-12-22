//! Stage 8 #11 part 3 (D-133): hand-made recipes, options and cache keys. Every
//! refused recipe gives its defined error; no filesystem access.
use super::Checks;
use alloc::collections::BTreeMap;
use alloc::format;
use alloc::string::{String, ToString};
use alloc::vec::Vec;
use spam::recipe::{self, CacheInput, Error, Origin, Recipe};
use spam::tar::Compression;

const SHA: &str = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
const SHA2: &str = "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";

fn head(arch: &str, build: &str) -> String {
    format!(
        "[package]\nname = \"hello\"\nversion = \"1.2.3\"\ndescription = \"d\"\nlicense = \"MIT\"\nmaintainer = \"m\"\narchitecture = [{}]\n\n[dependencies]\nruntime = []\nbuild = [{}]\noptional = []\n",
        arch, build
    )
}

fn recipe(rest: &str) -> String {
    format!("{}{}", head("\"x86_64\"", ""), rest)
}

const SOURCE: &str = "\n[source]\nfile = \"hello-1.2.3.tar.gz\"\nsha256 = \"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"\n";
const BUILD: &str = "\n[build]\nscript = \"./build.sh\"\n";

fn parse(text: &str) -> Result<Recipe, Error> {
    Recipe::parse(text.as_bytes())
}

fn valid(c: &mut Checks) {
    let r = parse(&recipe(&format!("{}{}", SOURCE, BUILD)));
    c.check(
        matches!(&r, Ok(r) if r.name == "hello" && r.version == "1.2.3" && r.target == "x86_64"
            && r.script == "build.sh" && r.sources.len() == 1
            && r.sources[0].origin == Origin::File("hello-1.2.3.tar.gz".to_string())
            && r.sources[0].compression == Compression::Gzip && r.sources[0].patches.is_empty()
            && r.options.is_empty() && r.build_dependencies.is_empty()),
        "recipe: the specification's shape ([source] table, ./build.sh) parses",
    );
    let many = recipe(&format!(
        "\n[[source]]\nurl = \"http://example.com/dl/a-1.tar\"\nsha256 = \"{}\"\npatches = [\"one.patch\", \"two.diff\"]\n\n[[source]]\nfile = \"b.tar.gz\"\nsha256 = \"{}\"\n{}\n[options]\nGREETING = \"hello world\"\nLEVEL_2 = \"\"\n",
        SHA, SHA2, BUILD
    ));
    let r = parse(&many);
    c.check(
        matches!(&r, Ok(r) if r.sources.len() == 2
            && matches!(&r.sources[0].origin, Origin::Url(u) if u.to_text() == "http://example.com/dl/a-1.tar")
            && r.sources[0].compression == Compression::None
            && r.sources[0].patches == ["one.patch", "two.diff"]
            && r.sources[1].origin == Origin::File("b.tar.gz".to_string())
            && r.options.get("GREETING").map(String::as_str) == Some("hello world")
            && r.options.get("LEVEL_2").map(String::as_str) == Some("")),
        "recipe: [[source]] list with patches in order, url and file, options",
    );
    let query = recipe(&format!("\n[source]\nurl = \"http://h/x.tar.gz?token=1\"\nsha256 = \"{}\"\n{}", SHA, BUILD));
    c.check(parse(&query).is_ok(), "recipe: a query after the file name is allowed");
    c.check(parse(&query.replace("http://", "https://")).is_ok(), "recipe: HTTPS source with a query and digest");
    let plain = recipe(&format!("{}\n[build]\nscript = \"build.sh\"\n", SOURCE));
    c.check(matches!(parse(&plain), Ok(r) if r.script == "build.sh"), "recipe: script without ./");
    let deps = format!("{}{}{}", head("\"x86_64\"", "\"cc@1\""), SOURCE, BUILD);
    c.check(
        matches!(parse(&deps), Ok(r) if r.build_dependencies == ["cc@1"]),
        "recipe: build dependencies are read as declared data",
    );
    let other = format!("{}{}{}", head("\"aarch64\"", ""), SOURCE, BUILD);
    c.check(matches!(parse(&other), Ok(r) if r.target == "aarch64"), "recipe: the one architecture is the target");
}

fn refused(c: &mut Checks) {
    let cases: Vec<(String, Error, &str)> = alloc::vec![
        ("[package\n".to_string(), Error::Toml(spam::toml::parse(b"[package\n").unwrap_err()), "not TOML"),
        (format!("{}{}", SOURCE, BUILD), Error::Metadata(spam::package::Error::Metadata), "no [package]"),
        (recipe(&format!("{}{}\n[install]\nx = 1\n", SOURCE, BUILD)), Error::Table("install".to_string()), "unknown table"),
        (recipe(&format!("{}{}\n[local-build]\ntarget = \"x86_64\"\n", SOURCE, BUILD)), Error::Table("local-build".to_string()), "[local-build] in a recipe"),
        (format!("{}{}{}", head("\"x86_64\", \"aarch64\"", ""), SOURCE, BUILD), Error::Target, "two architectures"),
        (format!("{}{}{}", head("\"x86_64\"", "\"bad name\""), SOURCE, BUILD), Error::Dependency, "a malformed build dependency"),
        (recipe(BUILD), Error::Source(1, "a recipe needs at least one [source] or [[source]]"), "no source"),
        (recipe(&format!("\n[source]\nurl = \"ftp://h/x.tar\"\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "only http:// and https:// URLs are supported"), "ftp"),
        (recipe(&format!("\n[source]\nurl = \"http://u@h/x.tar\"\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "invalid URL"), "user information"),
        (recipe(&format!("\n[source]\nurl = \"http://h/x.zip\"\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "the file name must end in .tar or .tar.gz"), "a .zip URL"),
        (recipe(&format!("\n[source]\nurl = \"http://h/\"\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "the file name must end in .tar or .tar.gz"), "a URL without file name"),
        (recipe(&format!("\n[source]\nfile = \"x.tgz\"\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "the file name must end in .tar or .tar.gz"), ".tgz is not guessed"),
        (recipe(&format!("\n[source]\nfile = \".tar\"\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "file must be one file name in sources/ (letters, digits, . _ + -)"), "a hidden file name"),
        (recipe(&format!("\n[source]\nfile = \"../x.tar\"\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "file must be one file name in sources/ (letters, digits, . _ + -)"), "file with .."),
        (recipe(&format!("\n[source]\nfile = \"a/x.tar\"\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "file must be one file name in sources/ (letters, digits, . _ + -)"), "file with a slash"),
        (recipe(&format!("\n[source]\nfile = \"x.tar\"\nurl = \"http://h/x.tar\"\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "has both url and file"), "url and file"),
        (recipe(&format!("\n[source]\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "needs url or file"), "neither url nor file"),
        (recipe(&format!("\n[source]\nfile = \"x.tar\"\n{}", BUILD)), Error::Source(1, "needs sha256"), "no sha256"),
        (recipe(&format!("\n[source]\nfile = \"x.tar\"\nsha256 = \"{}\"\n{}", SHA.to_uppercase(), BUILD)), Error::Source(1, "sha256 must be 64 lowercase hexadecimal digits"), "uppercase sha256"),
        (recipe(&format!("\n[source]\nfile = \"x.tar\"\nsha256 = \"{}\"\n{}", &SHA[..63], BUILD)), Error::Source(1, "sha256 must be 64 lowercase hexadecimal digits"), "short sha256"),
        (recipe(&format!("\n[source]\nfile = \"x.tar\"\nsha256 = \"{}\"\nmd5 = \"x\"\n{}", SHA, BUILD)), Error::Source(1, "unknown key (a source has url or file, sha256 and patches)"), "unknown source key"),
        (recipe(&format!("\n[source]\nfile = 1\nsha256 = \"{}\"\n{}", SHA, BUILD)), Error::Source(1, "url, file and sha256 must be strings"), "a number as file"),
        (format!("source = \"x\"\n{}{}", recipe(""), BUILD), Error::Source(1, "source must be [source] or [[source]] tables"), "source as a string"),
        (recipe(&format!("\n[[source]]\nfile = \"a.tar\"\nsha256 = \"{}\"\n[[source]]\nfile = \"a.tar\"\nsha256 = \"{}\"\n{}", SHA, SHA2, BUILD)), Error::Source(2, "the same url or file appears twice"), "the same file twice"),
        (recipe(&format!("\n[[source]]\nfile = \"a.tar\"\nsha256 = \"{}\"\n[[source]]\nfile = \"b.tar\"\nsha256 = \"{}\"\n{}", SHA, SHA, BUILD)), Error::Source(2, "the same sha256 appears twice"), "the same sha256 twice"),
        (recipe(&format!("\n[source]\nfile = \"a.tar\"\nsha256 = \"{}\"\npatches = \"p\"\n{}", SHA, BUILD)), Error::Patch(1, "patches must be an array of file names"), "patches as a string"),
        (recipe(&format!("\n[source]\nfile = \"a.tar\"\nsha256 = \"{}\"\npatches = [\"../p\"]\n{}", SHA, BUILD)), Error::Patch(1, "a patch must be one file name in patches/ (letters, digits, . _ + -)"), "patch with .."),
        (recipe(&format!("\n[source]\nfile = \"a.tar\"\nsha256 = \"{}\"\npatches = [\"p\", \"p\"]\n{}", SHA, BUILD)), Error::Patch(1, "the same patch is listed twice"), "a patch twice"),
        (recipe(&format!("\n[[source]]\nfile = \"a.tar\"\nsha256 = \"{}\"\npatches = [\"p\"]\n[[source]]\nfile = \"b.tar\"\nsha256 = \"{}\"\npatches = [\"p\"]\n{}", SHA, SHA2, BUILD)), Error::Patch(1, "the same patch is listed twice"), "a patch for two sources"),
        (recipe(SOURCE), Error::Script("a recipe needs a [build] table with script"), "no [build]"),
        (recipe(&format!("{}\n[build]\n", SOURCE)), Error::Script("missing"), "no script"),
        (recipe(&format!("{}\n[build]\nscript = \"build.sh\"\njobs = 4\n", SOURCE)), Error::Script("unknown key in [build] (it has script only)"), "unknown [build] key"),
        (recipe(&format!("{}\n[build]\nscript = 1\n", SOURCE)), Error::Script("must be a string"), "script as a number"),
        (recipe(&format!("{}\n[build]\nscript = \"../build.sh\"\n", SOURCE)), Error::Script("must be one file name in the recipe directory, optionally starting with ./"), "script with .."),
        (recipe(&format!("{}\n[build]\nscript = \"/bin/sh\"\n", SOURCE)), Error::Script("must be one file name in the recipe directory, optionally starting with ./"), "absolute script"),
        (recipe(&format!("{}\n[build]\nscript = \"./\"\n", SOURCE)), Error::Script("must be one file name in the recipe directory, optionally starting with ./"), "empty script"),
        (recipe(&format!("{}{}\n[options]\ngreeting = \"x\"\n", SOURCE, BUILD)), Error::Option("greeting".to_string(), "names are A-Z, then A-Z, 0-9 or _, at most 64 bytes"), "lower-case option"),
        (recipe(&format!("{}{}\n[options]\n_X = \"x\"\n", SOURCE, BUILD)), Error::Option("_X".to_string(), "names are A-Z, then A-Z, 0-9 or _, at most 64 bytes"), "option starting with _"),
        (recipe(&format!("{}{}\n[options]\nX = 1\n", SOURCE, BUILD)), Error::Option("X".to_string(), "the default must be a string"), "a number as default"),
        (recipe(&format!("{}{}\n[options]\nX = \"a\\tb\"\n", SOURCE, BUILD)), Error::Option("X".to_string(), "values are at most 256 bytes of printable ASCII"), "a tab in a default"),
        (recipe(&format!("{}{}\n[options]\nX = \"\u{e9}\"\n", SOURCE, BUILD)), Error::Option("X".to_string(), "values are at most 256 bytes of printable ASCII"), "non-ASCII default"),
        (recipe(&format!("{}{}\n[options]\nX = \"{}\"\n", SOURCE, BUILD, "v".repeat(257))), Error::Option("X".to_string(), "values are at most 256 bytes of printable ASCII"), "a 257-byte default"),
        (recipe(&format!("{}{}\noptions = 1\n", SOURCE, BUILD)), Error::Script("unknown key in [build] (it has script only)"), "a key after [build] belongs to it"),
        (format!("options = 1\n{}{}", recipe(SOURCE), BUILD), Error::Option("[options]".to_string(), "must be a table"), "options as a number"),
    ];
    for (text, want, label) in cases {
        let got = parse(&text);
        let ok = got.as_ref().err() == Some(&want);
        if !ok {
            let _ = sloplibc::outln!("recipe case {}: got {:?}", label, got.map(|r| r.name));
        }
        c.check(ok, &format!("recipe refused: {}", label));
    }
    // Sizes at the limits.
    let mut sources = String::new();
    for i in 0..17 {
        sources.push_str(&format!("\n[[source]]\nfile = \"s{}.tar\"\nsha256 = \"{:064x}\"\n", i, i));
    }
    c.check(parse(&recipe(&format!("{}{}", sources, BUILD))) == Err(Error::Source(17, "a recipe lists 1 to 16 sources")), "recipe refused: 17 sources");
    let sixteen: String = sources.split("\n[[source]]").take(17).collect::<Vec<_>>().join("\n[[source]]");
    c.check(parse(&recipe(&format!("{}{}", sixteen, BUILD))).map(|r| r.sources.len()) == Ok(16), "recipe: 16 sources");
    let names: Vec<String> = (0..65).map(|i| format!("\"p{}\"", i)).collect();
    let many = recipe(&format!("\n[source]\nfile = \"a.tar\"\nsha256 = \"{}\"\npatches = [{}]\n{}", SHA, names.join(", "), BUILD));
    c.check(parse(&many) == Err(Error::Patch(1, "a recipe has at most 64 patches")), "recipe refused: 65 patches");
    let names64 = names[..64].join(", ");
    let ok = recipe(&format!("\n[source]\nfile = \"a.tar\"\nsha256 = \"{}\"\npatches = [{}]\n{}", SHA, names64, BUILD));
    c.check(parse(&ok).map(|r| r.sources[0].patches.len()) == Ok(64), "recipe: 64 patches");
    let mut options = String::from("\n[options]\n");
    for i in 0..65 {
        options.push_str(&format!("O{} = \"\"\n", i));
    }
    c.check(
        parse(&recipe(&format!("{}{}{}", SOURCE, BUILD, options))) == Err(Error::Option("[options]".to_string(), "a recipe declares at most 64 options")),
        "recipe refused: 65 options",
    );
    let long = format!("{}{}\n# {}\n", recipe(SOURCE), BUILD, "x".repeat(recipe::MAX_RECIPE));
    c.check(parse(&long) == Err(Error::Metadata(spam::package::Error::Limit)), "recipe refused: over 64 KiB");
    let name64 = format!("A{}", "B".repeat(63));
    c.check(parse(&recipe(&format!("{}{}\n[options]\n{} = \"x\"\n", SOURCE, BUILD, name64))).is_ok(), "recipe: a 64-byte option name");
    let name65 = format!("A{}", "B".repeat(64));
    c.check(parse(&recipe(&format!("{}{}\n[options]\n{} = \"x\"\n", SOURCE, BUILD, name65))).is_err(), "recipe refused: a 65-byte option name");
}

fn options(c: &mut Checks) {
    c.check(recipe::parse_option("A=b=c") == Ok(("A".to_string(), "b=c".to_string())), "option: split at the first =");
    c.check(recipe::parse_option("A=") == Ok(("A".to_string(), String::new())), "option: empty value");
    c.check(recipe::parse_option("A").is_err(), "option refused: no =");
    c.check(recipe::parse_option("=x").is_err(), "option refused: empty name");
    c.check(recipe::parse_option("a=x").is_err(), "option refused: lower-case name");
    c.check(recipe::parse_option("A=\u{1b}[2J").is_err(), "option refused: an escape character");
    c.check(recipe::parse_option("A=\n").is_err(), "option refused: a line feed");
    let r = parse(&recipe(&format!("{}{}\n[options]\nA = \"1\"\nB = \"2\"\n", SOURCE, BUILD))).ok();
    let set = |given: &[(&str, &str)]| {
        let given: Vec<(String, String)> = given.iter().map(|(a, b)| (a.to_string(), b.to_string())).collect();
        r.as_ref().map(|r| r.resolve_options(&given))
    };
    let mut want = BTreeMap::new();
    want.insert("A".to_string(), "x".to_string());
    want.insert("B".to_string(), "2".to_string());
    c.check(set(&[("A", "x")]) == Some(Ok(want)), "option: a setting replaces its default, others keep theirs");
    c.check(
        set(&[("C", "x")]) == Some(Err(Error::Option("C".to_string(), "the recipe declares no such option"))),
        "option refused: undeclared",
    );
    c.check(
        set(&[("A", "x"), ("A", "y")]) == Some(Err(Error::Option("A".to_string(), "given twice"))),
        "option refused: given twice",
    );
}

fn metadata(c: &mut Checks) {
    let text = recipe(&format!("{}{}", SOURCE, BUILD));
    let mut opts = BTreeMap::new();
    opts.insert("Q".to_string(), "say \"hi\" \\o/".to_string());
    let m = recipe::built_metadata(&text, "x86_64", &opts);
    let t = spam::toml::parse(m.as_bytes());
    c.check(
        matches!(&t, Ok(t) if t.get("local-build").and_then(|v| v.get("target")).and_then(|v| v.as_str()) == Some("x86_64")
            && t.get("local-build").and_then(|v| v.get("options")).and_then(|v| v.get("Q")).and_then(|v| v.as_str()) == Some("say \"hi\" \\o/")),
        "metadata: [local-build] records the target and the options, quotes escaped",
    );
    c.check(m.starts_with(&text), "metadata: the recipe's text is kept unchanged in front");
    c.check(spam::package::metadata(&m).is_ok(), "metadata: the result is valid package metadata");
    let none = recipe::built_metadata("[package]\nname = \"x\"", "x86_64", &BTreeMap::new());
    c.check(none == "[package]\nname = \"x\"\n\n[local-build]\ntarget = \"x86_64\"\n", "metadata: a missing final newline is added; no options table");
    c.check(recipe::package_file_name("a", "1.0", "x86_64").as_deref() == Some("a-1.0-x86_64.slpkg"), "file name: NAME-VERSION-ARCH.slpkg");
    let long = "n".repeat(128);
    c.check(recipe::package_file_name(&long, &"1".repeat(128), "x86_64").is_none(), "file name: over 255 bytes refused");
}

fn cache(c: &mut Checks) {
    let options = BTreeMap::new();
    let key = [7u8; 32];
    let patches: [&[u8]; 2] = [b"p1", b"p2"];
    let base = CacheInput { package_toml: b"toml", script: b"script", patches: &patches, options: &options, target: "x86_64", public_key: &key, build_dependencies: &[] };
    let k = recipe::cache_key(&base);
    c.check(k.len() == 64 && k == recipe::cache_key(&base), "cache key: 64 hex digits, stable");
    let mut other = BTreeMap::new();
    other.insert("A".to_string(), "1".to_string());
    let swapped: [&[u8]; 2] = [b"p2", b"p1"];
    let joined: [&[u8]; 1] = [b"p1p2"];
    let key2 = [8u8; 32];
    let variants = [
        CacheInput { package_toml: b"tom1", ..base },
        CacheInput { script: b"scripT", ..base },
        CacheInput { patches: &swapped, ..base },
        CacheInput { patches: &joined, ..base },
        CacheInput { options: &other, ..base },
        CacheInput { target: "aarch64", ..base },
        CacheInput { public_key: &key2, ..base },
        CacheInput { package_toml: b"tomlscript", script: b"", ..base },
    ];
    for (i, v) in variants.iter().enumerate() {
        c.check(recipe::cache_key(v) != k, &format!("cache key: input change {} changes the key", i));
    }
    // Build dependencies (D-139). The expected keys were computed independently
    // (Python's hashlib over the documented encoding).
    c.check(k == "5d2f9bfe21aa27369e015a44eca92401cc7e29978c840126832d769ef89ccda0", "cache key: no build dependencies keeps D-133's key");
    let (one, two, changed) = ([1u8; 32], [2u8; 32], [3u8; 32]);
    let pair = [one, two];
    let reversed = [two, one];
    let with = |deps: &[[u8; 32]]| recipe::cache_key(&CacheInput { build_dependencies: deps, ..base });
    c.check(with(&pair) == "659f91a3e4794c801e5cdacf9e1b6e1b3c5dc2e36d9c86add79d9917b99e5bd3", "cache key: two dependencies, sorted and concatenated");
    c.check(with(&reversed) == with(&pair), "cache key: the same dependencies in another order give the same key");
    c.check(with(&pair) == with(&pair), "cache key: the same dependencies give the same key");
    c.check(with(&[one, changed]) != with(&pair), "cache key: a changed dependency changes the key");
    c.check(with(&[one]) != with(&pair), "cache key: a removed dependency changes the key");
    c.check(with(&[one, two, changed]) != with(&pair), "cache key: an added dependency changes the key");
    c.check(with(&[one]) != k, "cache key: one dependency differs from none");
    let mut near = two;
    near[31] ^= 1;
    c.check(with(&[one, near]) != with(&pair), "cache key: one bit of a dependency digest changes the key");
}

pub(super) fn signed_recipe(name: &str, version: &str, seed: &[u8; 32]) -> Vec<u8> {
    use spam::{package, recipe_archive::{prepare, Error as ArchiveError}, repo_metadata::hex};
    let data = b"example source";
    let manifest = recipe(&format!("{}{}", SOURCE, BUILD))
        .replace("hello", name).replace("1.2.3", version)
        .replace(SHA, &hex(&package::sha256(data)));
    prepare::<ArchiveError>(manifest.as_bytes(), |file, _| {
        Ok(if file.directory.is_some() { data.to_vec() } else { b"echo hi".to_vec() })
    }).unwrap().sign(seed)
}

fn archives(c: &mut Checks) {
    use spam::{package, recipe_archive::{prepare, verify, verify_target, Error as ArchiveError}, repo_metadata::{hex, RecipeTarget}};
    let data = b"example source";
    let manifest = recipe(&format!("{}{}", SOURCE, BUILD)).replace(SHA, &hex(&package::sha256(data)));
    let seed = [12; 32];
    let key = package::public_key(&seed);
    let wrong = package::public_key(&[13; 32]);
    let make = || signed_recipe("hello", "1.2.3", &seed);
    let bytes = make();
    c.check(bytes == make(), "slrecipe: deterministic signing");
    let mut target = RecipeTarget {
        name: "hello".to_string(), version: "1.2.3".to_string(), architecture: "x86_64".to_string(),
        length: bytes.len() as u64, sha256: package::sha256(&bytes), keys: alloc::vec![wrong, key],
    };
    let checked = verify_target(&bytes, &target).unwrap();
    c.check(checked.files.len() == 3 && checked.files[0].1 == manifest.as_bytes()
        && checked.files[1].0 == "build.sh" && checked.files[1].1 == b"echo hi"
        && checked.files[2].0 == "sources/hello-1.2.3.tar.gz" && checked.files[2].1 == data,
        "slrecipe: exact inputs, second trusted key");
    target.version.push_str("+other");
    c.check(matches!(verify_target(&bytes, &target), Err(ArchiveError::Target)), "slrecipe: exact target identity");
    target.version = "1.2.3".to_string();
    target.sha256[0] ^= 1;
    c.check(matches!(verify_target(&bytes, &target), Err(ArchiveError::Target)), "slrecipe: wrong target digest");
    c.check(matches!(verify(&bytes, &[wrong]), Err(ArchiveError::Signature)), "slrecipe: wrong publisher");
    c.check(verify(&bytes, &[]).is_err(), "slrecipe: no trust anchors");
    for i in [0, 5, 8, 12, bytes.len() - 65, bytes.len() - 1] {
        let mut changed = bytes.clone();
        changed[i] ^= 1;
        c.check(verify(&changed, &[key]).is_err(), "slrecipe: tampering refused");
        c.check(verify(&bytes[..i], &[key]).is_err(), "slrecipe: truncation refused");
    }
    // A trusted publisher can still produce malformed frames.
    let resign = |mut body: Vec<u8>| {
        let mut msg = b"Slopinux .slrecipe v1\0".to_vec();
        msg.extend_from_slice(&package::sha256(&body));
        let mut signature = [0; 64];
        // SAFETY: fixed-size key and signature, valid message slice.
        unsafe {
            sloplibc::ffi::slop_ed25519_sign(seed.as_ptr(), msg.as_ptr().cast(), msg.len(), signature.as_mut_ptr());
        }
        body.extend_from_slice(&signature);
        body
    };
    let body = &bytes[..bytes.len() - 64];
    let mut huge = body.to_vec();
    huge[8..12].copy_from_slice(&u32::MAX.to_le_bytes());
    c.check(matches!(verify(&resign(huge), &[key]), Err(ArchiveError::Format)), "slrecipe: signed oversized frame");
    let mut trailing = body.to_vec();
    trailing.extend_from_slice(&[0; 4]);
    c.check(matches!(verify(&resign(trailing), &[key]), Err(ArchiveError::Format)), "slrecipe: signed extra frame");
    let mut changed = body.to_vec();
    changed[body.len() - 1] ^= 1;
    c.check(matches!(verify(&resign(changed), &[key]), Err(ArchiveError::Source)), "slrecipe: signed source mismatch");
    let mut extra = bytes;
    extra.push(0);
    c.check(verify(&extra, &[key]).is_err(), "slrecipe: trailing data refused");
    c.check(matches!(prepare::<ArchiveError>(manifest.as_bytes(), |_, _| Ok(Vec::new())),
        Err(ArchiveError::Source)), "slrecipe: mismatched local digest refused before signing");
}

pub fn run(c: &mut Checks) {
    archives(c);
    valid(c);
    refused(c);
    options(c);
    metadata(c);
    cache(c);
}
