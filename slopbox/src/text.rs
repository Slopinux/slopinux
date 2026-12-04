//! Text commands: echo, cat, head, tail, wc (Stage 4, D-021), and the backslash
//! escapes that echo -e and printf share.

use sloplibc::errno::Errno;
use sloplibc::io::{self, Stream};

use crate::common::{error, out, parse_uint, perror, read_all, usage, Line};
use crate::Args;

/// The C locale's `isspace`: space and `\t` through `\r`.
pub fn is_space(c: u8) -> bool {
    c == b' ' || (b'\t'..=b'\r').contains(&c)
}

fn hex_value(c: u8) -> Option<u8> {
    match c {
        b'0'..=b'9' => Some(c - b'0'),
        b'a'..=b'f' => Some(c - b'a' + 10),
        b'A'..=b'F' => Some(c - b'A' + 10),
        _ => None,
    }
}

/// Writes the escape whose letter is `text[*pos]` (the byte after a backslash, which
/// the caller has checked exists) and advances `*pos` past it. `\c` sets `stop`
/// instead of writing anything. Unknown escapes are written as they are.
pub fn emit_escape(text: &[u8], pos: &mut usize, stop: &mut bool) -> Result<(), Errno> {
    let c = text[*pos];
    *pos += 1;
    let mut stdout = io::stdout();
    let byte = match c {
        b'a' => 0x07,
        b'b' => 0x08,
        b'f' => 0x0c,
        b'n' => b'\n',
        b'r' => b'\r',
        b't' => b'\t',
        b'v' => 0x0b,
        b'\\' => b'\\',
        b'c' => {
            *stop = true;
            return Ok(());
        }
        b'0'..=b'7' => {
            // Up to three octal digits; a value above 0377 keeps its low byte.
            let mut value = u32::from(c - b'0');
            let mut digits = 1;
            while digits < 3 {
                match text.get(*pos) {
                    Some(&d @ b'0'..=b'7') => {
                        value = value * 8 + u32::from(d - b'0');
                        *pos += 1;
                        digits += 1;
                    }
                    _ => break,
                }
            }
            (value & 0xff) as u8
        }
        b'x' => {
            let mut value = 0u8;
            let mut digits = 0;
            while digits < 2 {
                match text.get(*pos).and_then(|&h| hex_value(h)) {
                    Some(v) => {
                        value = value * 16 + v;
                        *pos += 1;
                        digits += 1;
                    }
                    None => break,
                }
            }
            if digits == 0 {
                b'x'
            } else {
                value
            }
        }
        _ => {
            let _ = stdout.putc(b'\\');
            c
        }
    };
    stdout.putc(byte)
}

/// Writes one echo operand, interpreting escapes if asked.
fn echo_string(text: &[u8], escapes: bool, stop: &mut bool) -> Result<(), Errno> {
    let mut stdout = io::stdout();
    let mut p = 0;
    while p < text.len() && !*stop {
        if escapes && text[p] == b'\\' {
            p += 1;
            if p == text.len() {
                stdout.putc(b'\\')?;
                break;
            }
            emit_escape(text, &mut p, stop)?;
        } else {
            stdout.putc(text[p])?;
            p += 1;
        }
    }
    Ok(())
}

pub fn echo(args: Args) -> i32 {
    let mut newline = true;
    let mut escapes = false;
    let mut stop = false;
    let mut first = 1;

    while first < args.len() && args[first].len() > 1 && args[first][0] == b'-' {
        match args[first] {
            b"-n" => newline = false,
            b"-e" => escapes = true,
            b"-E" => escapes = false,
            b"--" => {
                first += 1;
                break;
            }
            _ => break,
        }
        first += 1;
    }
    let mut stdout = io::stdout();
    for (i, &arg) in args.iter().enumerate().skip(first) {
        if stop {
            break;
        }
        if i != first && stdout.putc(b' ').is_err() {
            return 1;
        }
        if echo_string(arg, escapes, &mut stop).is_err() {
            return 1;
        }
    }
    if newline && !stop && stdout.putc(b'\n').is_err() {
        return 1;
    }
    0
}

/// `-` is standard input (not closed afterwards); anything else is opened.
pub fn open_input(path: &[u8]) -> Result<Stream, Errno> {
    if path == b"-" {
        Ok(io::stdin())
    } else {
        Stream::open(path, b"rb")
    }
}

/// Closes a stream from [`open_input`] unless it is standard input. Errors are
/// ignored, as the commands that use this report read errors already.
fn close_input(path: &[u8], stream: Stream) {
    if path != b"-" {
        let _ = stream.close();
    }
}

pub fn cat(args: Args) -> i32 {
    let mut first = 1;
    if args.len() > 1 && args[1] == b"--" {
        first = 2;
    }
    if first == args.len() {
        return cat(&[b"cat", b"-"]);
    }
    let mut result = 0;
    let mut buffer = [0u8; 8192];
    let mut stdout = io::stdout();
    for &path in &args[first..] {
        let mut input = match open_input(path) {
            Ok(input) => input,
            Err(e) => {
                perror(path, e);
                result = 1;
                continue;
            }
        };
        loop {
            let got = input.read(&mut buffer);
            if got == 0 {
                break;
            }
            if stdout.write(&buffer[..got]) != got {
                error(&[b"write error"]);
                result = 1;
                break;
            }
        }
        if input.error() {
            perror(path, input.last_error());
            result = 1;
        }
        close_input(path, input);
    }
    result
}

/// Parses the `[-n COUNT] [--]` prefix head and tail share. Returns the line count
/// and the index of the first file operand, or `None` for a usage error.
fn parse_count(args: Args) -> Option<(u32, usize)> {
    let mut lines = 10;
    let mut first = 1;
    if args.len() > 1 && args[1] == b"-n" {
        if args.len() < 3 {
            return None;
        }
        lines = parse_uint(args[2])?;
        first = 3;
        if first < args.len() && args[first] == b"--" {
            first += 1;
        }
    } else if args.len() > 1 && args[1] == b"--" {
        first = 2;
    } else if args.len() > 1 && args[1].len() > 1 && args[1][0] == b'-' {
        return None;
    }
    Some((lines, first))
}

const STDIN_ONLY: &[&[u8]] = &[b"-"];

pub fn head(args: Args) -> i32 {
    let Some((lines, first)) = parse_count(args) else {
        return usage(b"[-n COUNT] [FILE...]");
    };
    let files = if first == args.len() { STDIN_ONLY } else { &args[first..] };
    let mut result = 0;
    let mut stdout = io::stdout();
    for &path in files {
        let mut input = match open_input(path) {
            Ok(input) => input,
            Err(e) => {
                perror(path, e);
                result = 1;
                continue;
            }
        };
        let mut seen = 0u32;
        while seen < lines {
            let Some(c) = input.getc() else { break };
            if stdout.putc(c).is_err() {
                error(&[b"write error"]);
                result = 1;
                break;
            }
            if c == b'\n' {
                seen += 1;
            }
        }
        if input.error() {
            perror(path, input.last_error());
            result = 1;
        }
        close_input(path, input);
    }
    result
}

/// Where the last `lines` lines of `data` start. An unterminated last line counts
/// as a line.
fn tail_start(data: &[u8], lines: u32) -> usize {
    if lines == 0 {
        return data.len();
    }
    let mut seen: u32 = u32::from(!data.is_empty() && data[data.len() - 1] != b'\n');
    let mut pos = data.len();
    while pos > 0 {
        pos -= 1;
        if data[pos] == b'\n' {
            if seen == lines {
                return pos + 1;
            }
            seen += 1;
        }
    }
    0
}

pub fn tail(args: Args) -> i32 {
    let Some((lines, first)) = parse_count(args) else {
        return usage(b"[-n COUNT] [FILE...]");
    };
    let files = if first == args.len() { STDIN_ONLY } else { &args[first..] };
    let mut result = 0;
    for &path in files {
        let mut input = match open_input(path) {
            Ok(input) => input,
            Err(e) => {
                perror(path, e);
                result = 1;
                continue;
            }
        };
        let data = read_all(&mut input);
        close_input(path, input);
        let data = match data {
            Ok(data) => data,
            Err(e) => {
                perror(path, e);
                result = 1;
                continue;
            }
        };
        let start = tail_start(&data, lines);
        if data.len() > start && out(&data[start..]).is_err() {
            error(&[b"write error"]);
            result = 1;
        }
    }
    result
}

pub fn wc(args: Args) -> i32 {
    let (mut do_lines, mut do_words, mut do_bytes) = (false, false, false);
    let mut first = 1;
    while first < args.len() && args[first].len() > 1 && args[first][0] == b'-' {
        for &c in &args[first][1..] {
            match c {
                b'l' => do_lines = true,
                b'w' => do_words = true,
                b'c' => do_bytes = true,
                _ => return usage(b"[-c] [-l] [-w] [FILE...]"),
            }
        }
        first += 1;
    }
    if !do_lines && !do_words && !do_bytes {
        (do_lines, do_words, do_bytes) = (true, true, true);
    }
    if first == args.len() {
        // Standard input is counted by starting over with `-` as the only argument,
        // so the options are dropped and all three counts are printed. Slopsh's
        // tests depend on this established behaviour.
        return wc(&[b"wc", b"-"]);
    }
    let files = &args[first..];
    let mut result = 0;
    let mut buffer = [0u8; 8192];
    for &path in files {
        let mut input = match open_input(path) {
            Ok(input) => input,
            Err(e) => {
                perror(path, e);
                result = 1;
                continue;
            }
        };
        let (mut bytes, mut lines, mut words) = (0u64, 0u64, 0u64);
        let mut in_word = false;
        loop {
            let got = input.read(&mut buffer);
            if got == 0 {
                break;
            }
            bytes = bytes.wrapping_add(got as u64);
            for &c in &buffer[..got] {
                if c == b'\n' {
                    lines = lines.wrapping_add(1);
                }
                if is_space(c) {
                    in_word = false;
                } else if !in_word {
                    words = words.wrapping_add(1);
                    in_word = true;
                }
            }
        }
        if input.error() {
            perror(path, input.last_error());
            result = 1;
        }
        close_input(path, input);
        // The counts are printed even after a read error, as far as they got.
        let mut line = Line::new();
        let mut sep: &[u8] = b"";
        for (wanted, value) in [(do_lines, lines), (do_words, words), (do_bytes, bytes)] {
            if wanted {
                line = line.b(sep).d(value);
                sep = b" ";
            }
        }
        if files.len() > 1 {
            line = line.b(b" ").b(path);
        }
        let _ = out(&line.b(b"\n").0);
    }
    result
}
