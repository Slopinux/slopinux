//! Stage 8 #3: hand-made cases for SPAM's JSON, TOML-subset and version parsers.
//!
//! Stage 8 #4 adds gzip/DEFLATE, signed containers and scratch-root extraction;
//! Stage 8 #11 part 2 adds tar archives, pax records and patches (D-129); part 3
//! adds build recipes, options and cache keys (D-133).
//! Run via the test runner, which confines host writes to build/test/spam-unit.
//!
//! Every malformed input must give its defined error, and the line and column where
//! that is part of the contract. Prints one line per failed check and
//! `spam-unit: PASS (N checks)` or `spam-unit: FAIL (...)`; exit 0 or 1. As PID 1 it
//! powers the VM off afterwards. Host use requires the scratch-directory runner.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;
use core::cmp::Ordering;

use sloplibc::{errln, ffi, outln};
use spam::json::{self, Json};
use spam::toml::{self, Value};
use spam::version::{ReqError, SemverFault, Version, VersionError, VersionReq};

sloplibc::entry!(spam_unit);

#[path = "gzip-cases.rs"]
mod gzip_cases;
#[path = "package-fixture.rs"]
mod package_fixture;
#[path = "package-cases.rs"]
mod package_cases;
#[path = "database-cases.rs"]
mod database_cases;
#[path = "resolver-cases.rs"]
mod resolver_cases;
#[path = "versions-cases.rs"]
mod versions_cases;
#[path = "scope-cases.rs"]
mod scope_cases;
#[path = "alias-cases.rs"]
mod alias_cases;
#[path = "history-cases.rs"]
mod history_cases;
#[path = "http-fixture.rs"]
mod http_fixture;
#[path = "http-cases.rs"]
mod http_cases;
#[path = "tar-fixture.rs"]
mod tar_fixture;
#[path = "tar-cases.rs"]
mod tar_cases;
#[path = "patch-cases.rs"]
mod patch_cases;
#[path = "recipe-cases.rs"]
mod recipe_cases;
#[path = "seccomp-cases.rs"]
mod seccomp_cases;
#[path = "repo-fixture.rs"]
mod repo_fixture;
#[path = "repo-cases.rs"]
mod repo_cases;
#[path = "repo-config-cases.rs"]
mod repo_config_cases;
#[path = "publish-fixture.rs"]
mod publish_fixture;
#[path = "publish-cases.rs"]
mod publish_cases;
#[path = "http-repo-cases.rs"]
mod http_repo_cases;
#[path = "https-repo-cases.rs"]
mod https_repo_cases;
#[path = "unpublish-cases.rs"]
mod unpublish_cases;
#[path = "upgrade-cases.rs"]
mod upgrade_cases;
#[path = "lock-cases.rs"]
mod lock_cases;
#[path = "env-cases.rs"]
mod env_cases;
#[path = "completion-cases.rs"]
mod completion_cases;
#[path = "cache-clean-cases.rs"]
mod cache_clean_cases;
#[path = "config-cases.rs"]
mod config_cases;

struct Checks {
    run: u32,
    failed: u32,
}

impl Checks {
    fn check(&mut self, ok: bool, what: &str) {
        self.run += 1;
        if !ok {
            self.failed += 1;
            let _ = outln!("spam-unit: FAIL: {}", what);
        }
    }
}

fn spam_unit(_args: sloplibc::args::Args) -> i32 {
    let mut c = Checks { run: 0, failed: 0 };
    gzip_cases::run(&mut c);
    package_cases::run(&mut c);
    database_cases::run(&mut c);
    resolver_cases::run(&mut c);
    versions_cases::run(&mut c);
    scope_cases::run(&mut c);
    alias_cases::run(&mut c);
    history_cases::run(&mut c);
    http_cases::run(&mut c);
    tar_cases::run(&mut c);
    patch_cases::run(&mut c);
    recipe_cases::run(&mut c);
    seccomp_cases::run(|ok, what| c.check(ok, what));
    repo_cases::run(&mut c);
    repo_config_cases::run(&mut c);
    publish_cases::run(&mut c);
    http_repo_cases::run(&mut c);
    https_repo_cases::run(&mut c);
    unpublish_cases::run(&mut c);
    upgrade_cases::run(&mut c);
    lock_cases::run(&mut c);
    env_cases::run(&mut c);
    completion_cases::run(&mut c);
    cache_clean_cases::run(&mut c);
    config_cases::run(&mut c);
    json_cases(&mut c);
    toml_cases(&mut c);
    version_cases(&mut c);
    req_cases(&mut c);
    let printed = if c.failed == 0 {
        outln!("spam-unit: PASS ({} checks)", c.run)
    } else {
        outln!("spam-unit: FAIL ({} of {} checks)", c.failed, c.run)
    };
    let status = i32::from(c.failed != 0 || printed.is_err());
    // SAFETY: getpid takes no arguments.
    if unsafe { ffi::getpid() } == 1 {
        // SAFETY: reboot with a fixed command.
        if unsafe { ffi::slop_reboot(ffi::SLOP_REBOOT_POWER_OFF) } != 0 {
            let _ = errln!("spam-unit: reboot failed");
        }
        loop {
            core::hint::spin_loop();
        }
    }
    status
}

// ---------------------------------------------------------------------------- JSON

fn json_err(input: &[u8]) -> Option<(json::ErrorKind, u32, u32)> {
    json::parse(input).err().map(|e| (e.kind, e.line, e.column))
}

fn json_cases(c: &mut Checks) {
    use json::ErrorKind as K;

    let value = json::parse(
        br#" {"name": "xyz", "size": 18446744073709551615, "neg": -42, "f": 1.5e10,
            "ok": true, "none": null, "list": [1, "two", [], {}], "esc": "a\"\\\/\b\f\n\r\t\u00e9\ud83d\ude00"} "#,
    );
    c.check(value.is_ok(), "json: a valid document parses");
    if let Ok(v) = &value {
        c.check(v.get("name").and_then(Json::as_str) == Some("xyz"), "json: string member");
        c.check(v.get("size").and_then(Json::as_u64) == Some(u64::MAX), "json: u64::MAX");
        c.check(v.get("neg").and_then(Json::as_i64) == Some(-42), "json: negative integer");
        c.check(v.get("neg").and_then(Json::as_u64).is_none(), "json: negative is not u64");
        c.check(v.get("f").and_then(Json::as_u64).is_none(), "json: float is not an integer");
        c.check(
            matches!(v.get("f"), Some(Json::Number(n)) if n.as_str() == "1.5e10"),
            "json: number text kept",
        );
        c.check(v.get("ok").and_then(Json::as_bool) == Some(true), "json: true");
        c.check(v.get("none") == Some(&Json::Null), "json: null");
        c.check(v.get("list").and_then(Json::as_array).map(<[Json]>::len) == Some(4), "json: array");
        c.check(
            v.get("esc").and_then(Json::as_str) == Some("a\"\\/\u{8}\u{c}\n\r\t\u{e9}\u{1f600}"),
            "json: escapes and a surrogate pair",
        );
    }
    let big = json::parse(b"18446744073709551616").ok();
    c.check(big.as_ref().and_then(Json::as_u64).is_none(), "json: 2^64 does not fit u64");
    let min = json::parse(b"-9223372036854775808").ok();
    c.check(min.as_ref().and_then(Json::as_i64) == Some(i64::MIN), "json: i64::MIN");
    for ok in [&b"0"[..], b"-0", b"0.5", b"-1.25E+3", b"1e-7", b"\"\"", b"[ ]", b"{ }", b"\t\r\n 7 \n"] {
        c.check(json::parse(ok).is_ok(), "json: valid scalar or empty container");
    }

    let cases: &[(&[u8], json::ErrorKind, u32, u32, &str)] = &[
        (b"", K::UnexpectedEnd, 1, 1, "empty input"),
        (b"   ", K::UnexpectedEnd, 1, 4, "only whitespace"),
        (b"01", K::BadNumber, 1, 2, "leading zero"),
        (b"-", K::BadNumber, 1, 2, "lone minus"),
        (b"1.", K::BadNumber, 1, 3, "missing fraction digits"),
        (b"1e+", K::BadNumber, 1, 4, "missing exponent digits"),
        (b".5", K::UnexpectedByte(b'.'), 1, 1, "leading dot"),
        (b"+1", K::UnexpectedByte(b'+'), 1, 1, "plus sign"),
        (b"[1,]", K::UnexpectedByte(b']'), 1, 4, "trailing comma in array"),
        (b"{\"a\":1,}", K::UnexpectedByte(b'}'), 1, 8, "trailing comma in object"),
        (b"[1 2]", K::UnexpectedByte(b'2'), 1, 4, "missing comma"),
        (b"{\"a\" 1}", K::UnexpectedByte(b'1'), 1, 6, "missing colon"),
        (b"{1:2}", K::UnexpectedByte(b'1'), 1, 2, "non-string key"),
        (b"{\"a\":1,\n \"a\":2}", K::DuplicateKey, 2, 2, "duplicate key"),
        (b"\"\\ud800\"", K::LoneSurrogate, 1, 8, "lone high surrogate"),
        (b"\"\\udc00\"", K::LoneSurrogate, 1, 8, "lone low surrogate"),
        (b"\"\\ud800\\u0041\"", K::LoneSurrogate, 1, 14, "high surrogate then non-surrogate"),
        (b"\"\\x\"", K::BadEscape, 1, 3, "unknown escape"),
        (b"\"\\u12g4\"", K::BadEscape, 1, 6, "bad hex digit"),
        (b"\"a\tb\"", K::ControlInString, 1, 3, "raw tab in a string"),
        (b"\"a\nb\"", K::ControlInString, 1, 3, "raw newline in a string"),
        (b"\"abc", K::UnexpectedEnd, 1, 5, "unterminated string"),
        (b"[1] x", K::TrailingData, 1, 5, "data after the value"),
        (b"tru", K::UnexpectedByte(b't'), 1, 1, "truncated literal"),
        (b"nul", K::UnexpectedByte(b'n'), 1, 1, "truncated null"),
        (b"NaN", K::UnexpectedByte(b'N'), 1, 1, "NaN"),
        (b"[\"\xff\"]", K::NotUtf8, 1, 3, "invalid UTF-8"),
        (b"\xef\xbb\xbf1", K::UnexpectedByte(0xef), 1, 1, "byte order mark"),
        // Columns count characters, as in TOML (review of #77): x is the 7th character.
        ("[\"\u{e9}\", x]".as_bytes(), K::UnexpectedByte(b'x'), 1, 7, "column after a non-ASCII character"),
    ];
    for (input, kind, line, column, what) in cases {
        let got = json_err(input);
        c.check(got == Some((*kind, *line, *column)), &format!("json: {}: got {:?}", what, got));
    }

    // Depth: 64 levels parse, 65 do not; 100,000 do not and do not overflow the stack.
    let nest = |n: usize| {
        let mut s = Vec::new();
        s.resize(n, b'[');
        s.resize(2 * n, b']');
        s
    };
    c.check(json::parse(&nest(json::MAX_DEPTH)).is_ok(), "json: maximum depth parses");
    c.check(json_err(&nest(json::MAX_DEPTH + 1)).map(|e| e.0) == Some(K::TooDeep), "json: depth + 1");
    c.check(json_err(&nest(100_000)).map(|e| e.0) == Some(K::TooDeep), "json: very deep input");

    // Writer: sorted keys, escapes, exact compact and pretty forms, round trip.
    let doc = json::parse(br#"{"b":[1,{"z":null,"a":"\u0001\"\\"}],"a":"\u00e9","c":{}}"#).ok();
    if let Some(doc) = &doc {
        let compact = json::to_string(doc);
        c.check(
            compact == "{\"a\":\"\u{e9}\",\"b\":[1,{\"a\":\"\\u0001\\\"\\\\\",\"z\":null}],\"c\":{}}",
            &format!("json: compact output: {}", compact),
        );
        let pretty = json::to_string_pretty(doc);
        let expected = "{\n  \"a\": \"\u{e9}\",\n  \"b\": [\n    1,\n    {\n      \"a\": \"\\u0001\\\"\\\\\",\n      \"z\": null\n    }\n  ],\n  \"c\": {}\n}\n";
        c.check(pretty == expected, &format!("json: pretty output: {}", pretty));
        c.check(json::parse(compact.as_bytes()).ok().as_ref() == Some(doc), "json: compact round trip");
        c.check(json::parse(pretty.as_bytes()).ok().as_ref() == Some(doc), "json: pretty round trip");
    } else {
        c.check(false, "json: writer test document parses");
    }
    c.check(json::to_string(&Json::from_u64(7)) == "7", "json: from_u64");
    // Numbers can only hold valid number text, so the writer cannot emit invalid JSON.
    for (text, valid) in [("1.5", true), ("-0", true), ("1e-7", true), ("1.", false), ("abc", false),
                          ("1 ", false), ("", false), ("01", false), ("--1", false)] {
        c.check(
            json::Number::parse(text).is_some() == valid,
            &format!("json: Number::parse({:?}) valid = {}", text, valid),
        );
    }
    c.check(json::to_string(&Json::from_i64(-7)) == "-7", "json: from_i64");
}

// ---------------------------------------------------------------------------- TOML

fn toml_err(input: &str) -> Option<(toml::ErrorKind, u32, u32)> {
    toml::parse(input.as_bytes()).err().map(|e| (e.kind, e.line, e.column))
}

fn path<'a>(table: &'a toml::Table, keys: &[&str]) -> Option<&'a Value> {
    let (first, rest) = keys.split_first()?;
    let mut value = table.get(*first)?;
    for key in rest {
        value = value.get(key)?;
    }
    Some(value)
}

fn toml_cases(c: &mut Checks) {
    use toml::ErrorKind as K;

    // The example package.toml of the specification (§7).
    let package = toml::parse(
        br#"[package]
name = "xyz"
version = "1.2.3"
description = "Example package"
license = "MIT"
architecture = ["x86_64"]

[source]
url = "https://example.com/xyz-1.2.3.tar.gz"
sha256 = "..."

[dependencies]
runtime = ["glibc", "zlib"]
build = ["gcc", "cmake", "ninja"]
optional = []

[build]
script = "./build.sh"
"#,
    );
    c.check(package.is_ok(), "toml: the specification's package.toml parses");
    if let Ok(t) = &package {
        c.check(path(t, &["package", "name"]).and_then(Value::as_str) == Some("xyz"), "toml: package.name");
        c.check(
            path(t, &["dependencies", "build"]).and_then(Value::as_array).map(<[Value]>::len) == Some(3),
            "toml: dependencies.build",
        );
        c.check(
            path(t, &["dependencies", "optional"]).and_then(Value::as_array).map(<[Value]>::len) == Some(0),
            "toml: empty array",
        );
        c.check(path(t, &["build", "script"]).and_then(Value::as_str) == Some("./build.sh"), "toml: build.script");
    }

    let features = toml::parse(
        b"# comment\r\n\
          title = 'C:\\path\\ no \"escapes\"'  # literal string\n\
          esc = \"tab\\tquote\\\" e\\u00e9 \\U0001F600\"\n\
          n = +1_000\n\
          min = -9_223_372_036_854_775_808\n\
          max = 9223372036854775807\n\
          zero = 0\n\
          yes = true\n\
          no = false\n\
          \"quoted key\" = 1\n\
          site.\"google.com\".ok = true\n\
          a . b = 2\n\
          a.c = 3\n\
          list = [\n  1, # one\n  2,\n\n  [3, [4]],\n]\n\
          point = { x = 1, y = -2, tag = \"p\", inner = { z = [] } }\n\
          [[fruit]]\n\
          name = \"apple\"\n\
          [fruit.colour]\n\
          main = \"red\"\n\
          [[fruit]]\n\
          name = \"banana\"\n\
          [deep.er.table]\n\
          [deep]\n\
          defined = \"later\"\n",
    );
    c.check(features.is_ok(), &format!("toml: every supported feature parses: {:?}", features.as_ref().err()));
    if let Ok(t) = &features {
        c.check(path(t, &["title"]).and_then(Value::as_str) == Some("C:\\path\\ no \"escapes\""), "toml: literal string");
        c.check(path(t, &["esc"]).and_then(Value::as_str) == Some("tab\tquote\" e\u{e9} \u{1f600}"), "toml: escapes");
        c.check(path(t, &["n"]).and_then(Value::as_integer) == Some(1000), "toml: + and underscores");
        c.check(path(t, &["min"]).and_then(Value::as_integer) == Some(i64::MIN), "toml: i64::MIN");
        c.check(path(t, &["max"]).and_then(Value::as_integer) == Some(i64::MAX), "toml: i64::MAX");
        c.check(path(t, &["zero"]).and_then(Value::as_integer) == Some(0), "toml: zero");
        c.check(path(t, &["no"]).and_then(Value::as_bool) == Some(false), "toml: false");
        c.check(path(t, &["quoted key"]).and_then(Value::as_integer) == Some(1), "toml: quoted key");
        c.check(path(t, &["site", "google.com", "ok"]).and_then(Value::as_bool) == Some(true), "toml: dotted quoted key");
        c.check(path(t, &["a", "b"]).and_then(Value::as_integer) == Some(2), "toml: dotted key with spaces");
        c.check(path(t, &["a", "c"]).and_then(Value::as_integer) == Some(3), "toml: dotted key extends its table");
        c.check(path(t, &["list"]).and_then(Value::as_array).map(<[Value]>::len) == Some(3), "toml: multi-line array");
        c.check(path(t, &["point", "y"]).and_then(Value::as_integer) == Some(-2), "toml: inline table");
        c.check(path(t, &["point", "inner", "z"]).is_some(), "toml: nested inline table");
        let fruit = path(t, &["fruit"]).and_then(Value::as_array);
        c.check(fruit.map(<[Value]>::len) == Some(2), "toml: array of tables");
        c.check(
            fruit.and_then(|f| f.first()).and_then(|f| f.get("colour")).and_then(|v| v.get("main")).and_then(Value::as_str)
                == Some("red"),
            "toml: sub-table of an array-of-tables element",
        );
        c.check(path(t, &["deep", "defined"]).and_then(Value::as_str) == Some("later"), "toml: implicit table defined later");
        c.check(path(t, &["deep", "er", "table"]).is_some(), "toml: implicit tables");
    }
    c.check(toml::parse(b"").ok() == Some(toml::Table::new()), "toml: empty document");
    c.check(toml::parse(b"a = 1").is_ok(), "toml: no final newline");

    let cases: &[(&str, toml::ErrorKind, u32, u32, &str)] = &[
        ("a = 1.5", K::Unsupported("a floating-point number"), 1, 5, "float"),
        ("a = 1e3", K::Unsupported("a floating-point number"), 1, 5, "exponent"),
        ("a = inf", K::Unsupported("a floating-point number"), 1, 5, "inf"),
        ("a = -nan", K::Unsupported("a floating-point number"), 1, 5, "nan"),
        ("a = 0x1F", K::Unsupported("a hexadecimal, octal or binary integer"), 1, 5, "hex"),
        ("a = 1979-05-27", K::Unsupported("a date or time"), 1, 5, "date"),
        ("a = 07:32:00", K::Unsupported("a date or time"), 1, 5, "time"),
        ("a = \"\"\"x\"\"\"", K::Unsupported("a multi-line string"), 1, 5, "multi-line string"),
        ("a = '''x'''", K::Unsupported("a multi-line string"), 1, 5, "multi-line literal"),
        ("a = 01", K::BadInteger, 1, 5, "leading zero"),
        ("a = 1__2", K::BadInteger, 1, 5, "double underscore"),
        ("a = 1_", K::BadInteger, 1, 5, "trailing underscore"),
        ("a = _1", K::Unexpected('_'), 1, 5, "leading underscore"),
        ("a = 12abc", K::BadInteger, 1, 5, "letters after digits"),
        ("a = 9223372036854775808", K::IntegerOverflow, 1, 5, "above i64::MAX"),
        ("a = -9223372036854775809", K::IntegerOverflow, 1, 5, "below i64::MIN"),
        ("a = 1\na = 2", K::DuplicateKey, 2, 1, "duplicate key"),
        ("[t]\n[t]", K::TableRedefined, 2, 1, "table defined twice"),
        ("a.b = 1\n[a]", K::TableRedefined, 2, 1, "header for a dotted table"),
        ("[a.b]\n[a]\nb.c = 1", K::TableRedefined, 3, 1, "dotted key into a header table"),
        ("a = 1\n[a.b]", K::NotATable, 2, 1, "header through a value"),
        ("a = 1\na.b = 2", K::NotATable, 2, 1, "dotted key through a value"),
        ("a = {}\n[a]", K::TableRedefined, 2, 1, "header for an inline table"),
        ("a = {}\na.b = 1", K::NotATable, 2, 1, "extending an inline table"),
        ("[[a]]\n[a]", K::TableRedefined, 2, 1, "table after array of tables"),
        ("[a]\n[[a]]", K::TableRedefined, 2, 1, "array of tables after table"),
        ("a = { b = 1, b = 2 }", K::DuplicateKey, 1, 14, "duplicate inline key"),
        ("a = { b.c = 1 }", K::Unsupported("a dotted key in an inline table"), 1, 7, "dotted inline key"),
        ("a = { b = 1, }", K::Unexpected('}'), 1, 14, "trailing comma in inline table"),
        ("a = 1 b = 2", K::ExpectedNewline, 1, 7, "two pairs on a line"),
        ("[a] b = 1", K::ExpectedNewline, 1, 5, "pair after a header"),
        ("a = \"x", K::UnexpectedEnd, 1, 7, "unterminated string"),
        ("a = \"x\ny\"", K::UnexpectedEnd, 1, 7, "newline in a string"),
        ("a = \"\\x\"", K::BadEscape, 1, 7, "unknown escape"),
        ("a = \"\\uD800\"", K::BadEscape, 1, 7, "surrogate escape"),
        ("a = \"\\U00110000\"", K::BadEscape, 1, 7, "escape above U+10FFFF"),
        ("a = \"\\u12G4\"", K::BadEscape, 1, 10, "bad hex digit"),
        ("a = \"x\u{1}\"", K::ControlCharacter, 1, 7, "control character in a string"),
        ("a = 1 # \u{7f}", K::ControlCharacter, 1, 9, "control character in a comment"),
        ("a = 1\rb = 2", K::BareCarriageReturn, 1, 6, "bare carriage return"),
        ("a =", K::UnexpectedEnd, 1, 4, "missing value"),
        ("= 1", K::Unexpected('='), 1, 1, "missing key"),
        ("a b = 1", K::Unexpected('b'), 1, 3, "space in a bare key"),
        ("a = [1,,2]", K::Unexpected(','), 1, 8, "double comma"),
        ("a = [1 2]", K::Unexpected('2'), 1, 8, "missing comma"),
        ("[a", K::UnexpectedEnd, 1, 3, "unterminated header"),
        ("[]", K::Unexpected(']'), 1, 2, "empty header"),
        ("a = tru", K::Unexpected('t'), 1, 5, "truncated boolean"),
    ];
    for (input, kind, line, column, what) in cases {
        let got = toml_err(input);
        c.check(got == Some((*kind, *line, *column)), &format!("toml: {}: got {:?}", what, got));
    }
    c.check(
        toml::parse(b"a = \"\xff\"").err().map(|e| (e.kind, e.line, e.column)) == Some((K::NotUtf8, 1, 6)),
        "toml: invalid UTF-8",
    );

    let nest = |n: usize| {
        let mut s = String::from("a = ");
        for _ in 0..n {
            s.push('[');
        }
        for _ in 0..n {
            s.push(']');
        }
        s
    };
    c.check(toml::parse(nest(toml::MAX_DEPTH).as_bytes()).is_ok(), "toml: maximum depth parses");
    c.check(toml_err(&nest(toml::MAX_DEPTH + 1)).map(|e| e.0) == Some(K::TooDeep), "toml: depth + 1");
    c.check(toml_err(&nest(100_000)).map(|e| e.0) == Some(K::TooDeep), "toml: very deep input");
    let mut long_key = String::from("a");
    for _ in 0..toml::MAX_DEPTH {
        long_key.push_str(".a");
    }
    long_key.push_str(" = 1");
    c.check(toml_err(&long_key).map(|e| e.0) == Some(K::TooDeep), "toml: too many key parts");
}

// ------------------------------------------------------------------------ versions

fn v(text: &str) -> Version {
    match Version::parse(text) {
        Ok(version) => version,
        Err(e) => {
            let _ = outln!("spam-unit: FAIL: test version {} does not parse: {}", text, e);
            // A version that sorts last, so the failing check shows up as well.
            Version::parse("999999999").unwrap_or_else(|_| panic!("fixed version"))
        }
    }
}

fn version_cases(c: &mut Checks) {
    // SemVer 2.0.0 §11 example, then increasing generic and mixed sequences.
    let sequences: &[&[&str]] = &[
        &["1.0.0-alpha", "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta", "1.0.0-beta.2",
          "1.0.0-beta.11", "1.0.0-rc.1", "1.0.0"],
        &["1.0.0", "2.0.0", "2.1.0", "2.1.1", "10.0.0"],
        &["1.0~rc1", "1.0", "1.0a", "1.0b", "1.0.1", "1.0.1.1", "1.1"],
        &["9.6", "9.6p1", "9.6p2", "9.6p10", "9.7"],
        &["2023.12", "2024.1", "2024.1.1", "2024.10"],
        &["1.0.0-rc.1", "1.0.0", "1.0.0.1", "1.0.1"],
        &["0.9", "1", "1.0.0-1", "1.0.0-a", "1.0.0", "1.0.0.0", "1.1"],
    ];
    for seq in sequences {
        for (i, a) in seq.iter().enumerate() {
            for (j, b) in seq.iter().enumerate() {
                let expected = i.cmp(&j);
                let got = v(a).cmp(&v(b));
                c.check(got == expected, &format!("version: {} vs {}: got {:?}", a, b, got));
            }
        }
    }
    c.check(v("1.0.0+build.1").precedence(&v("1.0.0+build.2")) == Ordering::Equal, "version: build metadata ignored");
    c.check(v("1.0.0+a") < v("1.0.0+b"), "version: different spellings ordered by text");
    c.check(v("2.0.0~rc2") < v("2.0.0-rc.1"), "version: SemVer pre-release text above generic text (#82)");
    c.check(v("1.0.0+a") != v("1.0.0"), "version: equality is by text");
    c.check(v("1.01").precedence(&v("1.1")) == Ordering::Equal, "version: generic leading zeros");
    c.check(v("1.2.3").is_semver() && !v("1.2").is_semver() && !v("01.2.3").is_semver(), "version: SemVer detection");
    c.check(v("1.0.0-rc.1").is_prerelease() && v("1.0~rc1").is_prerelease(), "version: pre-release detection");
    c.check(!v("1.0.0").is_prerelease() && !v("9.6p1").is_prerelease(), "version: releases are not pre-releases");
    c.check(!v("1.2.3.4-rc").is_semver() && Version::parse("1.2.3.4-rc").is_ok(), "version: four parts stay generic");
    c.check(v("18446744073709551616.0.0") > v("18446744073709551615.0.0"), "version: numbers beyond 64 bits");
    c.check(format!("{}", v("1.2.3-rc.1+b")) == "1.2.3-rc.1+b", "version: display is the text");

    let bad: &[(&str, VersionError)] = &[
        ("", VersionError::Empty),
        ("1.2 ", VersionError::BadCharacter(' ')),
        ("1/2", VersionError::BadCharacter('/')),
        ("1.2\u{e9}", VersionError::BadCharacter('\u{e9}')),
        (".1", VersionError::BadStart),
        ("-1", VersionError::BadStart),
        ("1..2", VersionError::EmptySegment),
        ("1.", VersionError::EmptySegment),
        ("1.0-", VersionError::EmptySegment),
        // Starts like SemVer but is not: never reread as a generic post-release.
        ("1.0.0-rc_1", VersionError::BadSemver(SemverFault::BadIdentifier)),
        ("1.0.0-01", VersionError::BadSemver(SemverFault::PreLeadingZero)),
        ("1.02.3-rc", VersionError::BadSemver(SemverFault::CoreLeadingZero)),
        ("1.0.0+b_1", VersionError::BadSemver(SemverFault::BadIdentifier)),
        // A zero-padded calendar version with a suffix (#80), and a leading zero in
        // each of the three numbers.
        ("2024.01.15-1", VersionError::BadSemver(SemverFault::CoreLeadingZero)),
        ("01.2.3-1", VersionError::BadSemver(SemverFault::CoreLeadingZero)),
        ("1.02.3-1", VersionError::BadSemver(SemverFault::CoreLeadingZero)),
        ("1.2.03-1", VersionError::BadSemver(SemverFault::CoreLeadingZero)),
        ("1.2.03+b", VersionError::BadSemver(SemverFault::CoreLeadingZero)),
        ("1.0.0-rc.01", VersionError::BadSemver(SemverFault::PreLeadingZero)),
        ("18446744073709551616.0.0-1", VersionError::BadSemver(SemverFault::TooLarge)),
        ("1.0.0-18446744073709551616", VersionError::BadSemver(SemverFault::TooLarge)),
        ("1.0.0-rc..1", VersionError::EmptySegment),
    ];
    for (text, error) in bad {
        let got = Version::parse(text).err();
        c.check(got == Some(*error), &format!("version: {:?} rejected: got {:?}", text, got));
    }
    let long: String = core::iter::repeat_n('1', 129).collect();
    c.check(Version::parse(&long).err() == Some(VersionError::TooLong), "version: too long");

    // Text that starts like SemVer but is not SemVer: the message names the cause,
    // the leftmost one if there are several (#80).
    const CORE_ZERO: &str =
        "leading zero in a semantic version number (for 2024.01.15-1 write 2024.1.15-1, or use a fourth part: 2024.01.15.1)";
    const PRE_ZERO: &str = "leading zero in a numeric pre-release identifier (1.0.0-1, not 1.0.0-01)";
    const TOO_LARGE: &str = "number in a semantic version does not fit in 64 bits";
    const BAD_ID: &str =
        "looks like a semantic version but is not one (pre-release and build identifiers are letters, digits and '-')";
    let messages: &[(&str, &str)] = &[
        ("2024.01.15-1", CORE_ZERO),
        ("01.2.3-1", CORE_ZERO),
        ("1.02.3-rc", CORE_ZERO),
        ("1.2.03+b", CORE_ZERO),
        ("1.02.3-rc_1", CORE_ZERO),
        ("1.0.0-01", PRE_ZERO),
        ("1.0.0-rc.01", PRE_ZERO),
        ("1.0.0-01_a", BAD_ID),
        ("1.0.0-rc_1", BAD_ID),
        ("1.0.0+b_1", BAD_ID),
        ("1.0.0-rc~1", BAD_ID),
        ("18446744073709551616.0.0-1", TOO_LARGE),
        ("1.0.0-18446744073709551616", TOO_LARGE),
    ];
    for (text, message) in messages {
        let got = Version::parse(text).err().map(|e| format!("{}", e));
        c.check(got.as_deref() == Some(*message), &format!("version: {:?} message: got {:?}", text, got));
    }
    let got = VersionReq::parse("=2024.01.15-1").err().map(|e| format!("{}", e));
    c.check(got.as_deref() == Some(CORE_ZERO), &format!("req: \"=2024.01.15-1\" message: got {:?}", got));
    // Still accepted: the generic spelling, a fourth part, and leading zeros in build
    // metadata (SemVer allows them there).
    for text in ["2024.01.15", "2024.01.15.1", "2024.1.15-1", "1.0.0+01"] {
        c.check(Version::parse(text).is_ok(), &format!("version: {:?} accepted", text));
    }
}

fn req(text: &str) -> Option<VersionReq> {
    VersionReq::parse(text).ok()
}

fn req_cases(c: &mut Checks) {
    // (constraint, versions that match, versions that do not)
    let cases: &[(&str, &[&str], &[&str])] = &[
        ("*", &["0.0.1", "1.0.0", "2024.1"], &["1.0.0-rc.1", "2.0~rc1"]),
        (">=1.0", &["1.9", "2.0"], &["2.0~rc1"]),
        (">=2.0~rc1", &["2.0~rc1", "2.0~rc2", "2.0", "2.1"], &["2.1~rc1", "1.9"]),
        ("1", &["1.0.0", "1.9.9", "1.0.0+b"], &["0.9.9", "2.0.0", "1.0.0-rc.1"]),
        ("1.2", &["1.2.0", "1.2.99"], &["1.3.0", "1.1.9"]),
        ("1.2.3", &["1.2.3", "1.2.3+b"], &["1.2.4", "1.2.3-rc.1"]),
        ("=1.2.3", &["1.2.3"], &["1.2.4"]),
        ("==1.2.3", &["1.2.3"], &["1.2.2"]),
        (">1.2", &["1.3.0", "2.0.0"], &["1.2.9", "1.2.0"]),
        (">=1.2", &["1.2.0", "1.2.9", "3.0.0"], &["1.1.9"]),
        ("<1.2", &["1.1.9", "0.1.0"], &["1.2.0", "1.2.5"]),
        ("<=1.2", &["1.2.9", "1.0.0"], &["1.3.0"]),
        (">=1.2.3, <2", &["1.2.3", "1.9.0"], &["1.2.2", "2.0.0"]),
        ("^1.2.3", &["1.2.3", "1.9.9"], &["1.2.2", "2.0.0"]),
        ("^0.2.3", &["0.2.3", "0.2.9"], &["0.3.0", "0.2.2"]),
        ("^0.0.3", &["0.0.3"], &["0.0.4", "0.0.2"]),
        ("^1", &["1.0.0", "1.5.0"], &["2.0.0", "0.9.0"]),
        ("^0", &["0.0.0", "0.9.9"], &["1.0.0"]),
        ("~1.2.3", &["1.2.3", "1.2.9"], &["1.3.0", "1.2.2"]),
        ("~1.2", &["1.2.0", "1.2.9"], &["1.3.0"]),
        ("~1", &["1.0.0", "1.9.0"], &["2.0.0"]),
        (">=1.0.0-rc.1", &["1.0.0-rc.1", "1.0.0-rc.2", "1.0.0", "1.5.0"], &["1.0.0-beta", "1.1.0-rc.1"]),
        ("^18446744073709551615", &["18446744073709551615.0.0"], &["1.0.0"]),
        ("9.6", &["9.6", "9.6p1"], &["9.7", "9.5"]),
        ("=9.6", &["9.6"], &["9.6p1"]),
        ("=1.2", &["1.2.0", "1.2"], &["1.2.5", "1.2.0-rc.1", "1.2.1"]),
        ("=1", &["1.0.0"], &["1.0.1", "1.1.0"]),
        ("=1.2.3+build", &["1.2.3", "1.2.3+other"], &["1.2.4"]),
        (">=9.6p1", &["9.6p1", "9.6p2", "9.7"], &["9.6"]),
        ("2024", &["2024.1", "2024.10.2"], &["2023.12", "2025.1"]),
        ("1.2", &["1.2.3.4"], &["1.3.0.0"]),
        // A pre-release constraint works in the style of the package's versions; across
        // styles the single order decides, where SemVer pre-release text ranks above
        // generic text, so 2.0.0~rc2 < 2.0.0-rc.1 (#82, D-067).
        (">=2.0.0-rc.1", &["2.0.0-rc.2", "2.0.0"], &["2.0.0~rc2"]),
        (">=2.0.0~rc1", &["2.0.0~rc2", "2.0.0-rc.1", "2.0.0"], &["2.0.0~beta1"]),
    ];
    for (text, yes, no) in cases {
        let Some(r) = req(text) else {
            c.check(false, &format!("req: {} does not parse", text));
            continue;
        };
        for version in yes.iter() {
            c.check(r.matches(&v(version)), &format!("req: {} should match {}", text, version));
        }
        for version in no.iter() {
            c.check(!r.matches(&v(version)), &format!("req: {} should not match {}", text, version));
        }
    }
    let bad: &[(&str, ReqError)] = &[
        ("", ReqError::Empty),
        ("   ", ReqError::Empty),
        (">=1,", ReqError::EmptyComparator),
        (">=", ReqError::BadVersion(VersionError::Empty)),
        ("> 1.2 x", ReqError::BadVersion(VersionError::BadCharacter(' '))),
        ("^9.6p1", ReqError::NeedsSemver),
        ("^1.0.0-rc_1", ReqError::BadVersion(VersionError::BadSemver(SemverFault::BadIdentifier))),
        ("=1.0.0-01", ReqError::BadVersion(VersionError::BadSemver(SemverFault::PreLeadingZero))),
        ("=2024.01.15-1", ReqError::BadVersion(VersionError::BadSemver(SemverFault::CoreLeadingZero))),
        ("~2024.1.1.1", ReqError::NeedsSemver),
        ("!1", ReqError::BadVersion(VersionError::BadCharacter('!'))),
        ("1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1", ReqError::TooManyComparators),
    ];
    for (text, error) in bad {
        let got = VersionReq::parse(text).err();
        c.check(got == Some(*error), &format!("req: {:?} rejected: got {:?}", text, got));
    }
    c.check(req(" >= 1.2 , < 2 ").is_some(), "req: spaces around operators and commas");
}
