//! Stage 8 #3: generated-input (fuzz) test of SPAM's JSON, TOML-subset, version and
//! constraint parsers (Stage 8 criterion 3).
//!
//! Usage: spam-fuzz SEED COUNT. Each parser gets COUNT inputs from a deterministic
//! generator seeded with SEED: half built from the grammar (valid and invalid), half
//! mutations of those (flipped, inserted, deleted and duplicated bytes, truncation).
//! A panic ends the program with SIGABRT, which the runner reports. Besides "no
//! panic", it checks:
//!
//! - JSON: a value that parses writes out (compact and pretty) to text that parses
//!   back to the same value.
//! - TOML: parsing is deterministic.
//! - Versions: a version that parses displays as its input; the order is
//!   antisymmetric, agrees with equality and is transitive (sampled triples), and a
//!   sorted batch is ordered pairwise.
//! - Constraints: `>=V` and `<V` agree with the version order for SemVer versions, no
//!   pre-release (SemVer `-pre` or generic `~`) matches `*`, and matching never panics.
//!
//! Stage 8 #4 also checks bounded gzip/DEFLATE decoding and signed/unsigned
//! containers, including deterministic refusal and verify/rebuild invariants.
//! Stage 8 #10 adds URLs and HTTP responses (http-fuzz.rs); part 2 the HTTP
//! repository transport against a scripted hostile server (http-repo-fuzz.rs).
//! Stage 8 #11 part 2 adds tar archives, pax records and patches (archive-fuzz.rs)
//! and the link check against a reference resolver (link-fuzz.rs); part 3 adds
//! build recipes, `--option` arguments and recipe file names (recipe-fuzz.rs,
//! D-133).
//! Stage 8 #12 part 3 adds lockfiles and export files (lock-fuzz.rs).
//! Stage 8 #12 part 4 the configuration files and `spam config` command lines
//! against a model (config-fuzz.rs).
//!
//! Prints `spam-fuzz: PASS (...)` or the first failing input in hex; exit 0 or 1.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;
use core::cmp::Ordering;

use sloplibc::{errln, outln};
use spam::json::{self, Json};
use spam::toml;
use spam::version::{Version, VersionReq};

sloplibc::entry!(spam_fuzz);
#[path = "package-fuzz.rs"]
mod package_fuzz;
#[path = "database-fuzz.rs"]
mod database_fuzz;
#[path = "resolver-fuzz.rs"]
mod resolver_fuzz;
#[path = "versions-fuzz.rs"]
mod versions_fuzz;
#[path = "scope-fuzz.rs"]
mod scope_fuzz;
#[path = "alias-fuzz.rs"]
mod alias_fuzz;
#[path = "repo-list-fuzz.rs"]
mod repo_list_fuzz;
#[path = "package-fixture.rs"]
mod package_fixture;
#[path = "http-fixture.rs"]
mod http_fixture;
#[path = "http-fuzz.rs"]
mod http_fuzz;
#[path = "tar-fixture.rs"]
mod tar_fixture;
#[path = "archive-fuzz.rs"]
mod archive_fuzz;
#[path = "link-fuzz.rs"]
mod link_fuzz;
#[path = "recipe-fuzz.rs"]
mod recipe_fuzz;
#[path = "repo-fixture.rs"]
mod repo_fixture;
#[path = "repo-fuzz.rs"]
mod repo_fuzz;
#[path = "publish-fixture.rs"]
mod publish_fixture;
#[path = "publish-fuzz.rs"]
mod publish_fuzz;
#[path = "http-repo-fuzz.rs"]
mod http_repo_fuzz;
#[path = "lock-fuzz.rs"]
mod lock_fuzz;
#[path = "config-fuzz.rs"]
mod config_fuzz;

/// xorshift64*: fast, deterministic, good enough to drive generators.
struct Rng(u64);

impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 >> 12;
        self.0 ^= self.0 << 25;
        self.0 ^= self.0 >> 27;
        self.0.wrapping_mul(0x2545_f491_4f6c_dd1d)
    }

    /// A value in 0..n (n > 0).
    fn below(&mut self, n: usize) -> usize {
        (self.next() % n as u64) as usize
    }

    fn chance(&mut self, percent: usize) -> bool {
        self.below(100) < percent
    }

    fn pick<'a, T>(&mut self, items: &'a [T]) -> &'a T {
        &items[self.below(items.len())]
    }
}

fn parse_number(arg: &[u8]) -> Option<u64> {
    let text = core::str::from_utf8(arg).ok()?;
    match text.strip_prefix("0x") {
        Some(hex) => u64::from_str_radix(hex, 16).ok(),
        None => text.parse().ok(),
    }
}

fn hex(bytes: &[u8]) -> String {
    let mut out = String::new();
    for b in bytes {
        out.push_str(&format!("{:02x}", b));
    }
    out
}

fn spam_fuzz(mut args: sloplibc::args::Args) -> i32 {
    let _ = args.next();
    let (Some(seed), Some(count)) = (
        args.next().and_then(parse_number),
        args.next().and_then(parse_number),
    ) else {
        let _ = errln!("usage: spam-fuzz SEED COUNT");
        return 2;
    };
    let mut rng = Rng(seed | 1);
    let mut stats = [0usize; 26];
    let mut roles = [0usize; 4];
    let (mut states, mut updates, mut selected, mut arches, mut flips) = (0usize, 0usize, 0usize, 0usize, 0usize);
    let (mut lists, mut codes, mut repo_args) = (0usize, 0usize, 0usize);
    let mut published = [0usize; 5];
    let mut transport_runs = [0usize; 3];
    let (mut rule, mut variants, mut tampered, mut removals) = (0usize, 0usize, 0usize, 0usize);
    let (mut lockfiles, mut exports) = (0usize, 0usize);
    let (mut config_files, mut config_lines) = (0usize, 0usize);
    let result = fuzz_json(&mut rng, count, &mut stats[0])
        .and_then(|()| fuzz_toml(&mut rng, count, &mut stats[1]))
        .and_then(|()| fuzz_versions(&mut rng, count, &mut stats[2]))
        .and_then(|()| fuzz_reqs(&mut rng, count, &mut stats[3]))
        .and_then(|()| fuzz_gzip(&mut rng, count, &mut stats[4]))
        .and_then(|()| package_fuzz::run(&mut rng, count, &mut stats[5]))
        .and_then(|()| database_fuzz::run(&mut rng, count, &mut stats[6]))
        .and_then(|()| database_fuzz::arguments(&mut rng, count, &mut stats[7]))
        .and_then(|()| resolver_fuzz::run(&mut rng, count, &mut stats[8]))
        .and_then(|()| versions_fuzz::specs(&mut rng, count, &mut stats[9]))
        .and_then(|()| versions_fuzz::aliases(&mut rng, count, &mut stats[10]))
        .and_then(|()| versions_fuzz::resolver(&mut rng, count, &mut stats[11]))
        .and_then(|()| scope_fuzz::profiles(&mut rng, count, &mut stats[12]))
        .and_then(|()| scope_fuzz::link_plans(&mut rng, count, &mut stats[13]))
        .and_then(|()| scope_fuzz::records(&mut rng, count, &mut stats[14]))
        .and_then(|()| alias_fuzz::run(&mut rng, count, &mut stats[15]))
        .and_then(|()| http_fuzz::urls(&mut rng, count, &mut stats[16]))
        .and_then(|()| http_fuzz::responses(&mut rng, count, &mut stats[17]))
        .and_then(|()| database_fuzz::previous(&mut rng, count, &mut stats[18]))
        .and_then(|()| archive_fuzz::archives(&mut rng, count, &mut stats[19]))
        .and_then(|()| archive_fuzz::pax(&mut rng, count, &mut stats[20]))
        .and_then(|()| archive_fuzz::patches(&mut rng, count, &mut stats[21]))
        .and_then(|()| link_fuzz::run(&mut rng, count, &mut stats[22]))
        .and_then(|()| recipe_fuzz::recipes(&mut rng, count, &mut stats[23]))
        .and_then(|()| recipe_fuzz::options(&mut rng, count, &mut stats[24]))
        .and_then(|()| recipe_fuzz::names(&mut rng, count, &mut stats[25]))
        .and_then(|()| repo_fuzz::parsers(&mut rng, count, &mut roles))
        .and_then(|()| repo_fuzz::state(&mut rng, count, &mut states))
        .and_then(|()| repo_fuzz::workflow(&mut rng, count, &mut updates))
        .and_then(|()| repo_fuzz::select(&mut rng, count, &mut selected))
        .and_then(|()| repo_fuzz::architectures(&mut rng, count, &mut arches))
        .and_then(|()| repo_fuzz::mutations().map(|n| flips = n))
        .and_then(|()| repo_list_fuzz::lists(&mut rng, count, &mut lists))
        .and_then(|()| repo_list_fuzz::codes(&mut rng, count, &mut codes))
        .and_then(|()| repo_list_fuzz::arguments(&mut rng, count, &mut repo_args))
        .and_then(|()| publish_fuzz::dates(&mut rng, count, &mut published[0]))
        .and_then(|()| publish_fuzz::keys(&mut rng, count, &mut published[1]))
        .and_then(|()| publish_fuzz::plans(&mut rng, count, &mut published[2]))
        .and_then(|()| publish_fuzz::arguments(&mut rng, count, &mut published[3]))
        .and_then(|()| publish_fuzz::sequences(&mut rng, count.div_ceil(4), &mut published[4], &mut rule, &mut variants, &mut tampered, &mut removals))
        .and_then(|()| http_repo_fuzz::transport(&mut rng, count.div_ceil(16), &mut transport_runs))
        .and_then(|()| lock_fuzz::lockfiles(&mut rng, count, &mut lockfiles))
        .and_then(|()| lock_fuzz::exports(&mut rng, count, &mut exports))
        .and_then(|()| config_fuzz::files(&mut rng, count, &mut config_files))
        .and_then(|()| config_fuzz::arguments(&mut rng, count, &mut config_lines));
    match result {
        Ok(()) => {
            let printed = outln!(
                "spam-fuzz: PASS (seed 0x{:x}; {} inputs each; accepted: json {}, toml {}, version {}, constraint {}, gzip {}, package {}, database {}, arguments {}, resolver {}, name@spec {}, alias entries {}, multi-version resolver {}, profile names {}, link plans {}, link records {}, alias trees {}, url {}, http response {}, history records {}, tar {}, pax {}, patch {}, links {}, recipe {}, option {}, file name {}, repository root {}, timestamp {}, snapshot {}, targets {}, repository state {}, accepted updates {}, repository selections found {}, targets architecture sets {}, repository lists {}, result codes {}, repository command lines {}, publisher dates {}, private key files {}, pending plans {}, publisher command lines {}, publisher operations committed {} of count/4 run (architecture variants committed {}, removals committed {}, refused as the oracle said (architecture rule, removed versions) {}, pending releases tampered with {}), HTTP repository transport scenarios accepted {} of {} run ({} with 2 to 4 servers), lockfiles {}, export files {}, configuration files {}, config command lines {}; {} single-bit metadata mutations refused)",
                seed, count, stats[0], stats[1], stats[2], stats[3], stats[4], stats[5], stats[6], stats[7], stats[8], stats[9], stats[10], stats[11], stats[12], stats[13], stats[14], stats[15], stats[16], stats[17], stats[18], stats[19], stats[20], stats[21], stats[22], stats[23], stats[24], stats[25],
                roles[0], roles[1], roles[2], roles[3], states, updates, selected, arches, lists, codes, repo_args,
                published[0], published[1], published[2], published[3], published[4], variants, removals, rule, tampered,
                transport_runs[0], transport_runs[1], transport_runs[2], lockfiles, exports, config_files, config_lines, flips
            );
            i32::from(printed.is_err())
        }
        Err(message) => {
            let _ = outln!("spam-fuzz: FAIL: {}", message);
            1
        }
    }
}

/// Changes `input` in 1 to 4 random ways.
fn mutate(rng: &mut Rng, input: &mut Vec<u8>) {
    const INTERESTING: &[u8] = b"\0\t\n\r \"#',-.0123456789:=[\\]_eEu{}~+\xc3\xa9\xff\x80";
    for _ in 0..1 + rng.below(4) {
        let len = input.len();
        match rng.below(6) {
            0 if len > 0 => input[rng.below(len)] ^= 1 << rng.below(8),
            1 => {
                let at = rng.below(len + 1);
                input.insert(at, *rng.pick(INTERESTING));
            }
            2 if len > 0 => {
                input.remove(rng.below(len));
            }
            3 if len > 0 => input.truncate(rng.below(len)),
            4 if len > 1 => {
                let start = rng.below(len);
                let end = (start + 1 + rng.below(16)).min(len);
                let chunk: Vec<u8> = input[start..end].to_vec();
                let at = rng.below(input.len() + 1);
                for (i, b) in chunk.into_iter().enumerate() {
                    input.insert(at + i, b);
                }
            }
            _ => input.push(*rng.pick(INTERESTING)),
        }
    }
}

// ---------------------------------------------------------------------------- JSON

fn gen_json_string(rng: &mut Rng, out: &mut String) {
    const PIECES: &[&str] = &[
        "a", "xyz", " ", "\\\"", "\\\\", "\\/", "\\n", "\\t", "\\u00e9", "\\ud83d\\ude00",
        "\u{e9}", "\u{1f600}", "\\u0000", "\\ud800", "\\x", "\t", "\\u001f", "\\u0010",
        "\\u007f", "\\b", "\\f", "\\r", "\\u2028", "\\uDBFF\\uDFFF",
    ];
    out.push('"');
    for _ in 0..rng.below(6) {
        out.push_str(rng.pick(PIECES));
    }
    out.push('"');
}

fn gen_json(rng: &mut Rng, depth: usize, out: &mut String) {
    const NUMBERS: &[&str] = &[
        "0", "-0", "7", "-42", "1.5", "1e10", "-2.5E-3", "18446744073709551615",
        "18446744073709551616", "01", "1.", "-", "1e", ".5",
    ];
    let choice = if depth > 70 { rng.below(4) } else { rng.below(7) };
    match choice {
        0 => out.push_str(rng.pick(&["null", "true", "false", "nul"])),
        1 => out.push_str(rng.pick(NUMBERS)),
        2 | 3 => gen_json_string(rng, out),
        4 | 5 => {
            out.push('[');
            for i in 0..rng.below(4) {
                if i > 0 {
                    out.push_str(rng.pick(&[",", ", ", " ,\n"]));
                }
                gen_json(rng, depth + 1, out);
            }
            out.push(']');
        }
        _ => {
            out.push('{');
            for i in 0..rng.below(4) {
                if i > 0 {
                    out.push(',');
                }
                gen_json_string(rng, out);
                out.push_str(rng.pick(&[":", " : "]));
                gen_json(rng, depth + 1, out);
            }
            out.push('}');
        }
    }
}

fn fuzz_json(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let mut text = String::new();
        if rng.chance(3) {
            // Deep nesting around the limit.
            let depth = json::MAX_DEPTH - 2 + rng.below(6);
            for _ in 0..depth {
                text.push('[');
            }
            for _ in 0..depth {
                text.push(']');
            }
        } else {
            gen_json(rng, 0, &mut text);
        }
        let mut input = text.into_bytes();
        if i % 2 == 1 {
            mutate(rng, &mut input);
        }
        if let Ok(value) = json::parse(&input) {
            *accepted += 1;
            check_json_round_trip(&value, &input)?;
        }
    }
    Ok(())
}

fn check_json_round_trip(value: &Json, input: &[u8]) -> Result<(), String> {
    for written in [json::to_string(value), json::to_string_pretty(value)] {
        match json::parse(written.as_bytes()) {
            Ok(again) if again == *value => {}
            _ => return Err(format!("json round trip of {} gave {:?}", hex(input), written)),
        }
    }
    Ok(())
}

// ---------------------------------------------------------------------------- TOML

fn gen_toml_value(rng: &mut Rng, depth: usize, out: &mut String) {
    const SCALARS: &[&str] = &[
        "\"text\"", "'literal'", "\"esc \\t \\u00e9 \\U0001F600\"", "1", "-17", "+1_000",
        "9223372036854775807", "9223372036854775808", "true", "false", "1.5", "0x10",
        "1979-05-27", "\"\"\"m\"\"\"", "\"\\uD800\"", "01", "inf",
    ];
    if depth > 34 || rng.chance(60) {
        out.push_str(rng.pick(SCALARS));
    } else if rng.chance(60) {
        out.push('[');
        for i in 0..rng.below(4) {
            if i > 0 {
                out.push_str(rng.pick(&[",", ", ", ",\n  ", ", # c\n"]));
            }
            gen_toml_value(rng, depth + 1, out);
        }
        if rng.chance(20) {
            out.push(',');
        }
        out.push(']');
    } else {
        out.push('{');
        for i in 0..rng.below(3) {
            if i > 0 {
                out.push_str(", ");
            }
            out.push_str(rng.pick(&["a", "b", "\"q k\"", "c.d"]));
            out.push_str(" = ");
            gen_toml_value(rng, depth + 1, out);
        }
        out.push('}');
    }
}

fn gen_toml(rng: &mut Rng) -> String {
    const KEYS: &[&str] = &["name", "version", "a", "a.b", "a.c", "\"quoted.key\"", "x-y_z", "'lit'"];
    const HEADERS: &[&str] = &[
        "[package]", "[source]", "[a]", "[a.b]", "[[fruit]]", "[fruit.colour]", "[[a.b]]",
        "[ deep . er ]",
    ];
    let mut out = String::new();
    for _ in 0..1 + rng.below(8) {
        match rng.below(6) {
            0 => out.push_str(rng.pick(HEADERS)),
            1 => out.push_str("# a comment"),
            2 => {}
            _ => {
                out.push_str(rng.pick(KEYS));
                out.push_str(rng.pick(&[" = ", "=", " =  "]));
                gen_toml_value(rng, 0, &mut out);
                if rng.chance(20) {
                    out.push_str(" # trailing");
                }
            }
        }
        out.push_str(rng.pick(&["\n", "\n", "\r\n", "\n\n"]));
    }
    out
}

fn fuzz_toml(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let mut input = gen_toml(rng).into_bytes();
        if i % 2 == 1 {
            mutate(rng, &mut input);
        }
        let first = toml::parse(&input);
        if first != toml::parse(&input) {
            return Err(format!("toml parse is not deterministic for {}", hex(&input)));
        }
        if first.is_ok() {
            *accepted += 1;
        }
    }
    Ok(())
}

// ------------------------------------------------------------------------ versions

fn gen_version(rng: &mut Rng) -> String {
    const PARTS: &[&str] = &[
        "0", "1", "2", "9", "10", "01", "18446744073709551615", "18446744073709551616",
        "rc", "alpha", "beta", "p", "a", "x-y",
    ];
    const SEPARATORS: &[&str] = &[".", ".", ".", "-", "+", "_", "~", ""];
    let mut out = String::new();
    if rng.chance(50) {
        // Mostly well-formed SemVer.
        out.push_str(&format!("{}.{}.{}", rng.below(3), rng.below(3), rng.below(3)));
        if rng.chance(40) {
            out.push('-');
            out.push_str(rng.pick(&["rc.1", "alpha", "alpha.1", "beta.2", "1", "0.a", "rc.11"]));
        }
        if rng.chance(20) {
            out.push('+');
            out.push_str(rng.pick(&["build", "b.7", "001"]));
        }
    } else {
        out.push_str(rng.pick(PARTS));
        for _ in 0..rng.below(5) {
            out.push_str(rng.pick(SEPARATORS));
            out.push_str(rng.pick(PARTS));
        }
    }
    out
}

fn fuzz_versions(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let mut batch: Vec<Version> = Vec::new();
    for i in 0..count {
        let mut input = gen_version(rng).into_bytes();
        if i % 2 == 1 {
            mutate(rng, &mut input);
        }
        let Ok(text) = core::str::from_utf8(&input) else { continue };
        let Ok(version) = Version::parse(text) else { continue };
        *accepted += 1;
        if version.as_str() != text {
            return Err(format!("version {:?} displays as {:?}", text, version.as_str()));
        }
        batch.push(version);
        if batch.len() == 64 {
            check_order(rng, &mut batch)?;
            batch.clear();
        }
    }
    check_order(rng, &mut batch)
}

fn check_order(rng: &mut Rng, batch: &mut [Version]) -> Result<(), String> {
    let n = batch.len();
    for a in batch.iter() {
        for b in batch.iter() {
            let ab = a.cmp(b);
            if ab != b.cmp(a).reverse() {
                return Err(format!("order not antisymmetric: {} {}", a, b));
            }
            if (ab == Ordering::Equal) != (a == b) {
                return Err(format!("order disagrees with equality: {} {}", a, b));
            }
        }
    }
    for _ in 0..n * 4 {
        if n == 0 {
            break;
        }
        let (a, b, c) = (&batch[rng.below(n)], &batch[rng.below(n)], &batch[rng.below(n)]);
        if a <= b && b <= c && a > c {
            return Err(format!("order not transitive: {} {} {}", a, b, c));
        }
    }
    batch.sort();
    for pair in batch.windows(2) {
        if pair[0] > pair[1] {
            return Err(format!("sorted batch out of order: {} {}", pair[0], pair[1]));
        }
    }
    Ok(())
}

fn fuzz_reqs(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    const OPS: &[&str] = &["", "=", "==", ">", ">=", "<", "<=", "^", "~", "!", " "];
    for i in 0..count {
        let mut text = String::new();
        if rng.chance(5) {
            text.push('*');
        } else {
            for j in 0..1 + rng.below(3) {
                if j > 0 {
                    text.push_str(rng.pick(&[",", ", ", " ,"]));
                }
                text.push_str(rng.pick(OPS));
                text.push_str(&gen_version(rng));
            }
        }
        let mut input = text.into_bytes();
        if i % 2 == 1 {
            mutate(rng, &mut input);
        }
        let Ok(text) = core::str::from_utf8(&input) else { continue };
        let probe = Version::parse(&gen_version(rng));
        let Ok(req) = VersionReq::parse(text) else { continue };
        *accepted += 1;
        if let Ok(v) = &probe {
            let _ = req.matches(v);
            if v.is_prerelease() && VersionReq::parse("*").is_ok_and(|any| any.matches(v)) {
                return Err(format!("pre-release {} matches *", v));
            }
        }
        // `>=V` and `<V` agree with the order for SemVer releases.
        let (Ok(bound), Ok(v)) = (Version::parse(&gen_version(rng)), probe) else { continue };
        if bound.is_semver() && v.is_semver() && !bound.is_prerelease() && !v.is_prerelease() {
            let ge = VersionReq::parse(&format!(">={}", bound));
            let lt = VersionReq::parse(&format!("<{}", bound));
            if let (Ok(ge), Ok(lt)) = (ge, lt) {
                let expected = v.precedence(&bound) != Ordering::Less;
                if ge.matches(&v) != expected || lt.matches(&v) == expected {
                    return Err(format!(">=/< disagree with the order: {} vs {}", v, bound));
                }
            }
        }
    }
    Ok(())
}

fn fuzz_gzip(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    const DYNAMIC: &[u8] = &[
        31, 139, 8, 0, 0, 0, 0, 0, 0, 3, 237, 202, 203, 17, 130, 48, 20, 0, 192, 187, 85, 188, 10,
        172, 38, 13, 160, 6, 84, 208, 72, 0, 63, 84, 15, 109, 56, 179, 231, 221, 116, 205, 49, 46,
        183, 115, 31, 167, 90, 62, 207, 104, 203, 55, 238, 203, 227, 53, 69, 121, 231, 26, 243,
        206, 67, 179, 254, 226, 82, 186, 227, 33, 201, 178, 44, 203, 178, 44, 203, 178, 44, 203,
        178, 44, 203, 178, 44, 203, 178, 44, 203, 178, 44, 203, 178, 44, 203, 242, 127, 230, 13, 4,
        198, 89, 24, 40, 35, 0, 0,
    ];
    for i in 0..count {
        let len = rng.below(512);
        let alphabet = 1 + rng.below(256);
        let plain: Vec<u8> = (0..len).map(|_| rng.below(alphabet) as u8).collect();
        let encoded = spam::gzip::encode(&plain);
        if spam::gzip::decode(&encoded, plain.len()) != Ok(plain.clone()) {
            return Err(format!("gzip round trip {}: {}", i, hex(&plain)));
        }
        let mut input = if i % 4 == 0 {
            DYNAMIC.to_vec()
        } else {
            encoded
        };
        if i % 2 == 0 {
            mutate(rng, &mut input);
        }
        let limit = if i % 3 == 0 { rng.below(1024) } else { 4096 };
        let first = spam::gzip::decode(&input, limit);
        if first != spam::gzip::decode(&input, limit) {
            return Err(format!("gzip nondeterministic: {}", hex(&input)));
        }
        if let Ok(value) = first {
            *accepted += 1;
            if value.len() > limit
                || spam::gzip::decode(&spam::gzip::encode(&value), limit) != Ok(value)
            {
                return Err(format!("gzip bound/re-encode: {}", hex(&input)));
            }
        }
    }
    Ok(())
}
