//! grep: fixed-string line matching (Stage 4 #5). Regular expressions are outside the
//! documented scope; a pattern containing BRE metacharacters is rejected unless -F is
//! given, so a regex-looking pattern cannot silently search for its literal text.

use sloplibc::errno::Errno;
use sloplibc::io::{self, Stream};

use crate::common::{error, out, outln, perror, read_all, usage, Line};
use crate::Args;

#[derive(Default)]
struct Options<'a> {
    pattern: &'a [u8],
    ignore_case: bool,
    invert: bool,
    line_number: bool,
    count: bool,
    list_files: bool,
    quiet: bool,
    fixed: bool,
}

/// Whether the search goes on, and what it found so far.
#[derive(Default)]
struct State {
    found: bool,
    error: bool,
}

fn fold(c: u8, ignore_case: bool) -> u8 {
    if ignore_case {
        c.to_ascii_lowercase()
    } else {
        c
    }
}

fn has_bre_metacharacter(pattern: &[u8]) -> bool {
    pattern.iter().any(|c| matches!(c, b'^' | b'$' | b'.' | b'*' | b'[' | b'\\'))
}

fn contains(text: &[u8], options: &Options) -> bool {
    let pattern = options.pattern;
    if pattern.is_empty() {
        return true;
    }
    text.windows(pattern.len()).any(|window| {
        window
            .iter()
            .zip(pattern)
            .all(|(&t, &p)| fold(t, options.ignore_case) == fold(p, options.ignore_case))
    })
}

/// Writes one matching line with its optional `NAME:` and `NUMBER:` prefixes.
fn write_match(display: &[u8], show_name: bool, number: u64, options: &Options, line: &[u8])
    -> Result<(), Errno> {
    let mut prefix = Line::new();
    if show_name {
        prefix = prefix.b(display).b(b":");
    }
    if options.line_number {
        prefix = prefix.d(number).b(b":");
    }
    out(&prefix.0)?;
    out(line)?;
    out(b"\n")
}

/// Searches one input. Returns true when -q may stop the whole search.
fn grep_stream(
    input: &mut Stream,
    display: &[u8],
    show_name: bool,
    options: &Options,
    state: &mut State,
) -> bool {
    let data = match read_all(input) {
        Ok(data) => data,
        Err(e) => {
            perror(display, e);
            state.error = true;
            return false;
        }
    };
    let mut line_number: u64 = 0;
    let mut matches: u64 = 0;
    let mut position = 0;
    while position < data.len() {
        let end = data[position..]
            .iter()
            .position(|&c| c == b'\n')
            .map_or(data.len(), |offset| position + offset);
        line_number = line_number.wrapping_add(1);
        let line = &data[position..end];
        if contains(line, options) != options.invert {
            state.found = true;
            matches = matches.wrapping_add(1);
            if options.quiet {
                return true;
            }
            if options.list_files {
                if outln(display).is_err() {
                    error(&[b"write error"]);
                    state.error = true;
                }
                return false;
            }
            if !options.count
                && write_match(display, show_name, line_number, options, line).is_err()
            {
                error(&[b"write error"]);
                state.error = true;
                return false;
            }
        }
        if end == data.len() {
            break;
        }
        position = end + 1;
    }
    if options.count {
        let mut line = Line::new();
        if show_name {
            line = line.b(display).b(b":");
        }
        if out(&line.d(matches).b(b"\n").0).is_err() {
            error(&[b"write error"]);
            state.error = true;
        }
    }
    false
}

fn grep_file(path: &[u8], show_name: bool, options: &Options, state: &mut State) -> bool {
    if path == b"-" {
        return grep_stream(&mut io::stdin(), b"(standard input)", show_name, options, state);
    }
    let mut input = match Stream::open(path, b"rb") {
        Ok(input) => input,
        Err(e) => {
            perror(path, e);
            state.error = true;
            return false;
        }
    };
    let stop = grep_stream(&mut input, path, show_name, options, state);
    if let Err(e) = input.close() {
        perror(path, e);
        state.error = true;
    }
    stop
}

pub fn grep(args: Args) -> i32 {
    const USAGE: &[u8] = b"[-c] [-F] [-i] [-l] [-n] [-q] [-v] PATTERN [FILE...]";
    let mut options = Options::default();
    let mut first = 1;
    while first < args.len() {
        let argument = args[first];
        if argument == b"--" {
            first += 1;
            break;
        }
        if argument.len() < 2 || argument[0] != b'-' {
            break;
        }
        for &c in &argument[1..] {
            match c {
                b'c' => options.count = true,
                b'i' => options.ignore_case = true,
                b'l' => options.list_files = true,
                b'n' => options.line_number = true,
                b'q' => options.quiet = true,
                b'v' => options.invert = true,
                b'F' => options.fixed = true,
                _ => return usage(USAGE),
            }
        }
        first += 1;
    }
    if first >= args.len() {
        return usage(USAGE);
    }
    options.pattern = args[first];
    first += 1;
    if !options.fixed && has_bre_metacharacter(options.pattern) {
        error(&[b"regular expressions are not supported; use -F for a literal pattern"]);
        return 2;
    }
    let mut state = State::default();
    let files = &args[first..];
    if files.is_empty() {
        if grep_file(b"-", false, &options, &mut state) {
            return if state.error { 2 } else { 0 };
        }
    } else {
        let show_name = files.len() > 1;
        for &path in files {
            if grep_file(path, show_name, &options, &mut state) {
                break;
            }
        }
    }
    if options.quiet && state.found {
        return 0;
    }
    if state.error {
        return 2;
    }
    if state.found {
        0
    } else {
        1
    }
}
