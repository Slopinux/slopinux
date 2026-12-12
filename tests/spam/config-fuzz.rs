//! Stage 8 #12 part 4 (D-132): generated configuration files and `spam config`
//! command lines. Files are generated from a model (which keys, in which of the
//! four spellings, valid or not, with comments, blank lines, CRLF and unknown
//! keys) that knows the expected values or the line of the first problem; then
//! mutated bytes check that the parser never panics, is deterministic and only
//! accepts values in range. For every accepted file `set_text` must succeed
//! exactly where the model says a faithful rewrite exists, give the expected
//! settings and keep every comment in order. Command lines are checked against
//! the rules of `config [set KEY VALUE]`.
use super::{mutate, Rng};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use spam::config::{self, Values, MAX, SETTINGS};

#[derive(Clone, Copy, PartialEq, Eq)]
enum Form {
    /// No download table at all (comments only, or unknown keys).
    Absent,
    /// `[download]` and bare or quoted keys below it.
    Header,
    /// `download.KEY = V` at the top.
    Dotted,
    /// `download = { … }` on one line.
    Inline,
}

struct Model {
    text: String,
    expected: Result<Values, u32>,
    form: Form,
    present: [bool; 3],
    quoted: [bool; 3],
}

/// A value's text and, when valid, the value.
fn value(rng: &mut Rng) -> (String, Option<u32>) {
    if rng.chance(82) {
        let v = match rng.below(6) {
            0 => 1,
            1 => MAX,
            _ => 1 + (rng.next() % u64::from(MAX)) as u32,
        };
        let text = match rng.below(8) {
            0 => format!("+{}", v),
            1 if v >= 1000 => format!("{}_{:03}", v / 1000, v % 1000),
            _ => v.to_string(),
        };
        (text, Some(v))
    } else {
        let bad = *rng.pick(&["0", "-1", "-0", "86400001", "4294967296", "9223372036854775807", "\"5\"", "'5'", "true", "[1]", "{}"]);
        (bad.to_string(), None)
    }
}

fn comment(rng: &mut Rng) -> String {
    rng.pick(&["# note", "#", "# key = 1 # [download]", "  # indented", "# idle_timeout_ms = 3", "# é ü"]).to_string()
}

fn generate(rng: &mut Rng) -> Model {
    let eol = if rng.chance(20) { "\r\n" } else { "\n" };
    let mut lines: Vec<String> = Vec::new();
    let mut problems: Vec<u32> = Vec::new();
    let mut values: Values = [None; 3];
    let mut present = [false; 3];
    let mut quoted = [false; 3];
    let filler = |rng: &mut Rng, lines: &mut Vec<String>| {
        for _ in 0..rng.below(3) {
            lines.push(if rng.chance(50) { comment(rng) } else { String::new() });
        }
    };
    filler(rng, &mut lines);
    if rng.chance(8) {
        lines.push(format!("unknown_{} = 1", rng.below(9)));
        problems.push(lines.len() as u32);
    }
    let form = match rng.below(20) {
        0..=2 => Form::Absent,
        3..=12 => Form::Header,
        13..=16 => Form::Dotted,
        _ => Form::Inline,
    };
    let mut order = [0usize, 1, 2];
    for i in (1..3).rev() {
        order.swap(i, rng.below(i + 1));
    }
    let tail = |rng: &mut Rng| if rng.chance(25) { "  # why".to_string() } else { String::new() };
    match form {
        Form::Absent => filler(rng, &mut lines),
        Form::Header => {
            lines.push(format!("{}{}", rng.pick(&["[download]", "[ download ]", "\t[download]"]), tail(rng)));
            for &i in &order {
                filler(rng, &mut lines);
                if !rng.chance(60) {
                    continue;
                }
                present[i] = true;
                quoted[i] = rng.chance(12);
                let (text, v) = value(rng);
                let key = if quoted[i] { format!("\"{}\"", SETTINGS[i].leaf) } else { SETTINGS[i].leaf.to_string() };
                lines.push(format!("{}{}{}{}", key, rng.pick(&[" = ", "=", "\t=  "]), text, tail(rng)));
                match v {
                    Some(v) => values[i] = Some(v),
                    None => problems.push(lines.len() as u32),
                }
            }
            if rng.chance(8) {
                lines.push("foo = 1".to_string());
                problems.push(lines.len() as u32);
            }
        }
        Form::Dotted => {
            for &i in &order {
                filler(rng, &mut lines);
                if !rng.chance(60) {
                    continue;
                }
                present[i] = true;
                let (text, v) = value(rng);
                lines.push(format!("download{}{} = {}{}", rng.pick(&[".", " . "]), SETTINGS[i].leaf, text, tail(rng)));
                match v {
                    Some(v) => values[i] = Some(v),
                    None => problems.push(lines.len() as u32),
                }
            }
        }
        Form::Inline => {
            let mut parts = Vec::new();
            let mut bad = false;
            for &i in &order {
                if !rng.chance(60) {
                    continue;
                }
                present[i] = true;
                let (text, v) = value(rng);
                parts.push(format!("{} = {}", SETTINGS[i].leaf, text));
                match v {
                    Some(v) => values[i] = Some(v),
                    None => bad = true,
                }
            }
            lines.push(format!("download = {{ {} }}{}", parts.join(", "), tail(rng)));
            if bad {
                problems.push(lines.len() as u32);
            }
        }
    }
    filler(rng, &mut lines);
    let mut text = lines.join(eol);
    if !lines.is_empty() && rng.chance(90) {
        text.push_str(eol);
    }
    let expected = match problems.iter().min() {
        Some(line) => Err(*line),
        None => Ok(values),
    };
    Model { text, expected, form, present, quoted }
}

/// The comment parts of every line, in order.
fn comments(text: &str) -> Vec<&str> {
    text.split('\n').filter_map(|l| l.find('#').map(|at| l[at..].trim_end_matches('\r'))).collect()
}

pub(super) fn files(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for n in 0..count {
        let model = generate(rng);
        let got = config::parse(model.text.as_bytes());
        let agrees = match (&got, &model.expected) {
            (Ok(v), Ok(e)) => v == e,
            (Err(p), Err(line)) => p.line == *line && p.column == 0,
            _ => false,
        };
        if !agrees {
            return Err(format!("config file {}: {:?} gave {:?}, the model {:?}", n, model.text, got, model.expected));
        }
        if let Ok(before) = got {
            *accepted += 1;
            let i = rng.below(3);
            let v = 1 + (rng.next() % u64::from(MAX)) as u32;
            let possible = match model.form {
                Form::Absent => true,
                Form::Header => !(model.present[i] && model.quoted[i]),
                // Without any dotted key there is no table yet: a new one is appended.
                Form::Dotted => model.present[i] || !model.present.contains(&true),
                Form::Inline => false,
            };
            match config::set_text(model.text.as_bytes(), i, v) {
                Ok((old, new)) => {
                    let mut expected = before;
                    expected[i] = Some(v);
                    if !possible || old != before || config::parse(new.as_bytes()) != Ok(expected) {
                        return Err(format!("config set {}: {:?} {} = {} gave {:?}", n, model.text, i, v, new));
                    }
                    if comments(&model.text) != comments(&new) {
                        return Err(format!("config set {}: comments changed: {:?} -> {:?}", n, model.text, new));
                    }
                }
                Err(why) if possible => {
                    return Err(format!("config set {}: {:?} {} = {} refused: {}", n, model.text, i, v, why))
                }
                Err(_) => {}
            }
        }
        // Mutated bytes: no panic, deterministic, values in range, and a
        // rewrite of whatever parses still satisfies its own check.
        let mut bytes = model.text.into_bytes();
        mutate(rng, &mut bytes);
        let first = config::parse(&bytes);
        if first != config::parse(&bytes) {
            return Err(format!("config parse nondeterminism {}", n));
        }
        match first {
            Ok(values) => {
                if values.iter().flatten().any(|v| !(1..=MAX).contains(v)) {
                    return Err(format!("config value out of range accepted {}", n));
                }
                let i = rng.below(3);
                if let Ok((_, new)) = config::set_text(&bytes, i, 7) {
                    let mut expected = values;
                    expected[i] = Some(7);
                    if config::parse(new.as_bytes()) != Ok(expected) {
                        return Err(format!("config set of a mutated file {}", n));
                    }
                }
            }
            Err(p) => {
                let lines = bytes.iter().filter(|b| **b == b'\n').count() as u32 + 1;
                if p.line == 0 || p.line > lines || p.message.is_empty() {
                    return Err(format!("config problem position {}: {:?}", n, p));
                }
            }
        }
    }
    Ok(())
}

/// `spam config [set KEY VALUE]` command lines against the model of their rules.
pub(super) fn arguments(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    const KEYS: &[&str] = &[
        "download.connect_timeout_ms", "download.idle_timeout_ms", "download.attempt_timeout_ms",
        "download.total_ms", "idle_timeout_ms", "download", "", "Download.idle_timeout_ms",
    ];
    const VALUES: &[&str] = &["1", "500", "86400000", "86400001", "0", "05", "-1", "+1", "1_000", "1s", "", "4294967296", "15000"];
    const OPTIONS: &[&str] = &["--json", "--user", "--system", "--verbose", "--root", "--profile", "--dry-run", "--yes"];
    for n in 0..count {
        // Positional words, then option groups inserted between whole groups.
        let mut words: Vec<String> = alloc::vec!["config".to_string()];
        if rng.chance(75) {
            words.push(if rng.chance(95) { "set" } else { *rng.pick(&["get", "unset", "Set"]) }.to_string());
            if rng.chance(95) {
                words.push(rng.pick(KEYS).to_string());
            }
            if rng.chance(95) {
                words.push(if rng.chance(30) { (rng.next() % 100_000_000).to_string() } else { rng.pick(VALUES).to_string() });
            }
            if rng.chance(5) {
                words.push("extra".to_string());
            }
        }
        let mut groups: Vec<Vec<String>> = words.iter().map(|w| alloc::vec![w.clone()]).collect();
        let mut flags = Vec::new();
        for _ in 0..rng.below(3) {
            let option = *rng.pick(OPTIONS);
            flags.push(option);
            let group = match option {
                "--root" => alloc::vec![option.to_string(), "/tmp/state".to_string()],
                "--profile" => alloc::vec![option.to_string(), "work".to_string()],
                _ => alloc::vec![option.to_string()],
            };
            let at = rng.below(groups.len() + 1);
            groups.insert(at, group);
        }
        let mut args = alloc::vec!["spam".to_string()];
        args.extend(groups.into_iter().flatten());
        let refs: Vec<&[u8]> = args.iter().map(|a| a.as_bytes()).collect();
        let got = spam::cli::validate_arguments(&refs);
        let twice = |f: &str| flags.iter().filter(|x| **x == f).count() > 1;
        let refused = (flags.contains(&"--user") && flags.contains(&"--system"))
            || twice("--root")
            || flags.contains(&"--profile")
            || flags.contains(&"--dry-run");
        let expected = if refused {
            false
        } else if words.len() == 1 {
            true
        } else {
            words.len() == 4
                && words[1] == "set"
                && config::index(&words[2]).is_some()
                && config::value(&words[3]).is_ok()
                && !flags.contains(&"--root")
        };
        if got.is_ok() != expected {
            return Err(format!("config command line {}: {:?} gave {:?}, expected {}", n, args, got, expected));
        }
        if got.is_ok() {
            *accepted += 1;
        }
    }
    Ok(())
}
