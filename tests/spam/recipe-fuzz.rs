//! Stage 8 #11 part 3 (D-133): generated inputs for build recipes, `--option`
//! arguments and recipe file names (criterion 3). Half the inputs come from a
//! grammar, half are mutations.
//!
//! Recipes: parsing is deterministic, and an accepted recipe keeps every bound and
//! rule independently of how it was written: 1-16 sources with distinct origins and
//! checksums, at most 64 patches with distinct names, only HTTP or HTTPS URLs, a
//! compression that matches the file name, file names, script and options that the
//! oracles below accept. Its built metadata parses as package metadata, carries the
//! target and the options back unchanged, and is itself refused as a recipe; the
//! options resolve to the defaults; the cache key is 64 hex digits and changes with
//! the target and with every option value.
//!
//! Options: `parse_option` accepts exactly what an independent oracle accepts, and
//! an accepted value survives the TOML quoting of the built metadata.
//!
//! Names: `valid_file_name` and `compression` agree with independent oracles; an
//! accepted name is never `.`, `..`, empty, longer than 255 bytes or a path.
use super::{hex, mutate, Rng};
use alloc::collections::BTreeMap;
use alloc::format;
use alloc::string::{String, ToString};
use alloc::vec::Vec;
use spam::package;
use spam::recipe::{
    self, built_metadata, cache_key, compression, parse_option, valid_file_name, CacheInput, Error, Origin, Recipe,
    BUILT_TABLE, MAX_OPTIONS, MAX_PATCHES, MAX_SOURCES,
};
use spam::tar::Compression;
use spam::toml::{self, Value};

const NAMES: &[&str] = &[
    "a.tar", "src-1.0.tar.gz", "x.tar.gz", ".tar", ".tar.gz", "a.tgz", "a.tar.bz2", "-a.tar", ".a.tar", "a/b.tar",
    "../a.tar", "a b.tar", "a\\b.tar", "\u{e9}.tar", "fix.patch", "0001-fix.patch", "p+q_r.diff", "..", ".", "",
    "a\0.tar", "build.sh", "./build.sh", "./", "A.TAR", "a.tar.", "a..tar",
];

const GOOD_NAMES: &[&str] = &["a.tar", "src-1.0.tar.gz", "x.tar.gz", "b_2+c.tar", "Z.tar"];

fn gen_name(rng: &mut Rng) -> String {
    let list = if rng.chance(70) { GOOD_NAMES } else { NAMES };
    let mut s = String::from(*rng.pick(list));
    if rng.chance(10) {
        let long = rng.below(300);
        s = core::iter::repeat_n('n', long).collect::<String>() + ".tar";
    }
    if rng.chance(25) {
        s.insert_str(0, rng.pick(&["v", "1", "_", "+", "~", "%41", "q", "r"]));
    }
    s
}

const OPTION_NAMES: &[&str] = &["A", "LEVEL", "WITH_X11", "A1", "_A", "1A", "a", "Ab", "A-B", "A B", "", "\u{c9}"];
const OPTION_VALUES: &[&str] = &["", "1", "yes", "a b", "\"", "\\", "\\\"", "'", "=", "#", "\t", "\u{1b}", "\u{e9}", "x\ny", "~"];

fn gen_option_name(rng: &mut Rng) -> String {
    if rng.chance(5) {
        let n = 60 + rng.below(10);
        return core::iter::repeat_n('A', n).collect();
    }
    let mut s = String::from(*rng.pick(OPTION_NAMES));
    if rng.chance(30) {
        s.push_str(rng.pick(&["_2", "B", "x"]));
    }
    s
}

fn gen_option_value(rng: &mut Rng) -> String {
    if rng.chance(5) {
        let n = 250 + rng.below(10);
        return core::iter::repeat_n('v', n).collect();
    }
    let mut s = String::new();
    for _ in 0..rng.below(4) {
        s.push_str(rng.pick(OPTION_VALUES));
    }
    s
}

/// A TOML basic string of arbitrary text (escapes for what must be escaped).
fn toml_string(text: &str) -> String {
    let mut out = String::from("\"");
    for c in text.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 || c == '\u{7f}' => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out.push('"');
    out
}

fn gen_sha(rng: &mut Rng) -> String {
    let mut s = String::new();
    for _ in 0..32 {
        s.push_str(&format!("{:02x}", rng.below(256)));
    }
    match rng.below(40) {
        0 => s.to_uppercase(),
        1 => s[..63].to_string(),
        2 => s + "0",
        3 => s.replace('a', "g"),
        _ => s,
    }
}

fn gen_recipe(rng: &mut Rng) -> String {
    let mut t = String::new();
    t.push_str("[package]\n");
    t.push_str(&format!("name = \"{}\"\n", if rng.chance(85) { "hello" } else { rng.pick(&["x", "Bad Name", "", "a-b"]) }));
    t.push_str(&format!("version = \"{}\"\n", if rng.chance(85) { "1.0" } else { rng.pick(&["2.3.4-rc1", "1~2", "", "1 0"]) }));
    for key in ["description", "license", "maintainer"] {
        if rng.chance(97) {
            t.push_str(&format!("{} = \"x\"\n", key));
        }
    }
    t.push_str(&format!(
        "architecture = {}\n",
        if rng.chance(85) {
            "[\"x86_64\"]"
        } else {
            rng.pick(&["[\"aarch64\"]", "[\"x86_64\", \"aarch64\"]", "[]", "\"x86_64\""])
        }
    ));
    t.push_str("\n[dependencies]\nruntime = []\n");
    t.push_str(&format!("build = {}\n", if rng.chance(90) { "[]" } else { "[\"cc >= 1\"]" }));
    t.push_str("optional = []\n");
    let list = rng.chance(70);
    let count = if !list { 1 } else if rng.chance(90) { 1 + rng.below(4) } else { rng.below(19) };
    let mut patch_names = 0;
    for _ in 0..count {
        t.push_str(if list { "\n[[source]]\n" } else { "\n[source]\n" });
        match rng.below(20) {
            0..=11 => t.push_str(&format!("file = {}\n", toml_string(&gen_name(rng)))),
            12..=17 => t.push_str(&format!(
                "url = \"{}://{}/{}\"\n",
                if rng.chance(85) { "http" } else { rng.pick(&["https", "ftp"]) },
                if rng.chance(85) { "127.0.0.1:8080" } else { rng.pick(&["example.com", "[::1]", "bad host"]) },
                gen_name(rng)
            )),
            18 => t.push_str("url = \"http://h/a.tar\"\nfile = \"a.tar\"\n"),
            _ => {}
        }
        if rng.chance(97) {
            t.push_str(&format!("sha256 = \"{}\"\n", gen_sha(rng)));
        }
        if rng.chance(50) {
            let n = if rng.chance(5) { 60 + rng.below(10) } else { rng.below(4) };
            let mut names = Vec::new();
            for _ in 0..n {
                patch_names += 1;
                names.push(if rng.chance(80) {
                    format!("\"p{}.patch\"", if rng.chance(90) { patch_names } else { 1 })
                } else {
                    toml_string(&gen_name(rng))
                });
            }
            t.push_str(&format!("patches = [{}]\n", names.join(", ")));
        }
        if rng.chance(3) {
            t.push_str("extra = 1\n");
        }
    }
    if rng.chance(95) {
        t.push_str(&format!(
            "\n[build]\nscript = {}\n",
            toml_string(if rng.chance(85) { "./build.sh" } else { rng.pick(&["build.sh", "../build.sh", "/bin/sh", "", "./", "b+1.sh"]) })
        ));
    }
    if rng.chance(60) {
        t.push_str("\n[options]\n");
        let n = if rng.chance(3) { 65 } else { rng.below(5) };
        for i in 0..n {
            let name = if n > 5 { format!("O{}", i) } else { gen_option_name(rng) };
            t.push_str(&format!("{} = {}\n", toml_string(&name), toml_string(&gen_option_value(rng))));
        }
    }
    if rng.chance(3) {
        t.push_str(rng.pick(&["\n[local-build]\ntarget = \"x86_64\"\n", "\n[install]\nx = 1\n"]));
    }
    t
}

/// The file-name rule, written independently of `valid_file_name`.
fn name_oracle(name: &str) -> bool {
    let ok_byte = |c: u8| matches!(c, b'a'..=b'z' | b'A'..=b'Z' | b'0'..=b'9' | b'.' | b'_' | b'+' | b'-');
    match name.as_bytes().first() {
        None | Some(b'.') | Some(b'-') => false,
        Some(_) => name.len() <= 255 && name.bytes().all(ok_byte),
    }
}

fn option_name_oracle(name: &str) -> bool {
    let mut bytes = name.bytes();
    matches!(bytes.next(), Some(b'A'..=b'Z'))
        && name.len() <= 64
        && bytes.all(|c| matches!(c, b'A'..=b'Z' | b'0'..=b'9' | b'_'))
}

fn option_value_oracle(value: &str) -> bool {
    value.len() <= 256 && value.bytes().all(|c| (b' '..=b'~').contains(&c))
}

fn compression_oracle(name: &str) -> Option<Compression> {
    if name.len() > ".tar.gz".len() && name.ends_with(".tar.gz") {
        Some(Compression::Gzip)
    } else if name.len() > ".tar".len() && name.ends_with(".tar") {
        Some(Compression::None)
    } else {
        None
    }
}

fn check_recipe(text: &str, r: &Recipe) -> Result<(), String> {
    if r.sources.is_empty() || r.sources.len() > MAX_SOURCES {
        return Err(format!("{} sources accepted", r.sources.len()));
    }
    let mut patches = Vec::new();
    for (i, s) in r.sources.iter().enumerate() {
        let name = match &s.origin {
            Origin::File(f) => {
                if !name_oracle(f) {
                    return Err(format!("source file {:?} accepted", f));
                }
                f.clone()
            }
            Origin::Url(u) => {
                let shown = u.to_text();
                let expected = if u.is_https() { "https://" } else { "http://" };
                if !shown.starts_with(expected) {
                    return Err(format!("url {:?} accepted", shown));
                }
                let path = shown.split('?').next().unwrap_or("");
                path.rsplit('/').next().unwrap_or("").to_string()
            }
        };
        if compression_oracle(&name) != Some(s.compression) {
            return Err(format!("source {:?} has compression {:?}", name, s.compression));
        }
        for other in &r.sources[..i] {
            if other.origin == s.origin || other.sha256 == s.sha256 {
                return Err("two sources share an origin or a checksum".to_string());
            }
        }
        for p in &s.patches {
            if !name_oracle(p) || patches.contains(p) {
                return Err(format!("patch {:?} accepted", p));
            }
            patches.push(p.clone());
        }
    }
    if patches.len() > MAX_PATCHES {
        return Err(format!("{} patches accepted", patches.len()));
    }
    if !name_oracle(&r.script) {
        return Err(format!("script {:?} accepted", r.script));
    }
    if r.options.len() > MAX_OPTIONS
        || r.options.iter().any(|(k, v)| !option_name_oracle(k) || !option_value_oracle(v))
    {
        return Err("an option outside the rules was accepted".to_string());
    }
    if !r.build_dependencies.is_empty() && !text.contains("cc >= 1") {
        return Err("build dependencies that were not declared".to_string());
    }
    // The built metadata: valid package metadata that carries target and options back.
    let built = built_metadata(text, &r.target, &r.options);
    package::metadata(&built).map_err(|e| format!("built metadata refused: {:?}", e))?;
    let table = toml::parse(built.as_bytes()).map_err(|e| format!("built metadata unparseable: {:?}", e))?;
    let local = table.get(BUILT_TABLE).and_then(Value::as_table).ok_or("no [local-build] table")?;
    if local.get("target").and_then(Value::as_str) != Some(r.target.as_str()) {
        return Err("[local-build] target differs".to_string());
    }
    let back: BTreeMap<String, String> = local
        .get("options")
        .and_then(Value::as_table)
        .map(|t| t.iter().map(|(k, v)| (k.clone(), v.as_str().unwrap_or("\u{0}").to_string())).collect())
        .unwrap_or_default();
    if back != r.options {
        return Err("[local-build.options] differ from the options".to_string());
    }
    match Recipe::parse(built.as_bytes()) {
        Err(Error::Table(t)) if t == BUILT_TABLE => {}
        other => return Err(format!("built metadata as a recipe: {:?}", other.map(|_| ()))),
    }
    if r.resolve_options(&[]).as_ref() != Ok(&r.options) {
        return Err("defaults do not resolve to themselves".to_string());
    }
    // The cache key.
    let key = [7u8; 32];
    let input = |target: &str, options: &BTreeMap<String, String>| {
        cache_key(&CacheInput {
            package_toml: text.as_bytes(),
            script: b"script",
            patches: &[],
            options,
            target,
            public_key: &key,
            build_dependencies: &[],
        })
    };
    let k = input(&r.target, &r.options);
    if k.len() != 64 || !k.bytes().all(|c| c.is_ascii_hexdigit() && !c.is_ascii_uppercase()) {
        return Err(format!("cache key {:?}", k));
    }
    if input("other", &r.options) == k || input(&r.target, &r.options) != k {
        return Err("the cache key ignores the target or is not deterministic".to_string());
    }
    for name in r.options.keys() {
        let mut changed = r.options.clone();
        changed.insert(name.clone(), format!("{}!", r.options[name]));
        if input(&r.target, &changed) == k {
            return Err(format!("the cache key ignores option {}", name));
        }
    }
    Ok(())
}

pub fn recipes(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let mut input = gen_recipe(rng).into_bytes();
        if i % 2 == 1 {
            mutate(rng, &mut input);
        }
        let first = Recipe::parse(&input);
        if first != Recipe::parse(&input) {
            return Err(format!("recipe parse not deterministic: {}", hex(&input)));
        }
        if let Ok(r) = first {
            *accepted += 1;
            let text = core::str::from_utf8(&input).map_err(|_| format!("non-UTF-8 recipe accepted: {}", hex(&input)))?;
            check_recipe(text, &r).map_err(|e| format!("{}: {}", e, hex(&input)))?;
            dependency_key(rng, text, &r).map_err(|e| format!("{}: {}", e, hex(&input)))?;
        }
    }
    Ok(())
}

/// The cache key over random sets of build-dependency digests (D-139): any order
/// of one set gives one key; a flipped bit, a dropped or an added digest gives
/// another.
fn dependency_key(rng: &mut Rng, text: &str, r: &Recipe) -> Result<(), String> {
    let mut digests: Vec<[u8; 32]> = Vec::new();
    for _ in 0..rng.below(8) {
        let mut d = [0u8; 32];
        for b in d.iter_mut() {
            *b = rng.below(256) as u8;
        }
        if !digests.contains(&d) {
            digests.push(d);
        }
    }
    let key = [9u8; 32];
    let with = |deps: &[[u8; 32]]| {
        cache_key(&CacheInput {
            package_toml: text.as_bytes(),
            script: b"script",
            patches: &[],
            options: &r.options,
            target: &r.target,
            public_key: &key,
            build_dependencies: deps,
        })
    };
    let k = with(&digests);
    let mut shuffled = digests.clone();
    for i in (1..shuffled.len()).rev() {
        let j = rng.below(i + 1);
        shuffled.swap(i, j);
    }
    if with(&shuffled) != k {
        return Err("the order of the build dependencies changes the cache key".to_string());
    }
    if !digests.is_empty() {
        let at = rng.below(digests.len());
        let mut flipped = digests.clone();
        flipped[at][rng.below(32)] ^= 1 << rng.below(8);
        if with(&flipped) == k {
            return Err("a changed build dependency keeps the cache key".to_string());
        }
        let mut fewer = digests.clone();
        fewer.remove(at);
        if with(&fewer) == k {
            return Err("a dropped build dependency keeps the cache key".to_string());
        }
    }
    let mut more = digests.clone();
    let mut extra = [0u8; 32];
    extra[0] = 1;
    extra[31] = rng.below(256) as u8;
    if !more.contains(&extra) {
        more.push(extra);
        if with(&more) == k {
            return Err("an added build dependency keeps the cache key".to_string());
        }
    }
    Ok(())
}

pub fn options(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let mut arg = format!(
            "{}{}{}",
            gen_option_name(rng),
            if rng.chance(90) { "=" } else { "" },
            gen_option_value(rng)
        )
        .into_bytes();
        if i % 2 == 1 {
            mutate(rng, &mut arg);
        }
        let Ok(arg) = String::from_utf8(arg) else { continue };
        let oracle = arg
            .split_once('=')
            .filter(|(n, v)| option_name_oracle(n) && option_value_oracle(v))
            .map(|(n, v)| (n.to_string(), v.to_string()));
        let got = parse_option(&arg).ok();
        if got != oracle {
            return Err(format!("parse_option({:?}) = {:?}, oracle {:?}", arg, got, oracle));
        }
        if let Some((name, value)) = got {
            *accepted += 1;
            let mut map = BTreeMap::new();
            map.insert(name.clone(), value.clone());
            let built = built_metadata("", "x86_64", &map);
            let table = toml::parse(built.as_bytes()).map_err(|e| format!("{:?} for {:?}", e, arg))?;
            let back = table
                .get(BUILT_TABLE)
                .and_then(|t| t.get("options"))
                .and_then(|t| t.get(&name))
                .and_then(Value::as_str);
            if back != Some(value.as_str()) {
                return Err(format!("option value {:?} does not survive quoting", value));
            }
        }
    }
    Ok(())
}

pub fn names(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let mut name = gen_name(rng).into_bytes();
        if i % 2 == 1 {
            mutate(rng, &mut name);
        }
        let Ok(name) = String::from_utf8(name) else { continue };
        let valid = valid_file_name(&name);
        if valid != name_oracle(&name) || compression(&name) != compression_oracle(&name) {
            return Err(format!("file name {:?}: valid {}, compression {:?}", name, valid, compression(&name)));
        }
        if valid {
            *accepted += 1;
            if name == "." || name == ".." || name.contains('/') || name.contains('\0') || name.is_empty() {
                return Err(format!("file name {:?} accepted", name));
            }
        }
        if let Some(file) = recipe::package_file_name(&name, "1", "x86_64") {
            if file.len() > 255 {
                return Err(format!("package file name of {} bytes", file.len()));
            }
        }
    }
    Ok(())
}
