//! sort: stable line sorting with byte order, numeric keys, reverse and unique
//! (Stage 4 #5).

use alloc::vec::Vec;
use core::cmp::Ordering;

use sloplibc::errno::Errno;
use sloplibc::io::{self, Stream};

use crate::common::{error, out, perror, read_all, usage};
use crate::Args;

#[derive(Default)]
struct Options {
    numeric: bool,
    reverse: bool,
    unique: bool,
}

/// One line: a range of one of the input buffers, without its newline.
#[derive(Copy, Clone)]
struct LineRef {
    buffer: usize,
    start: usize,
    end: usize,
}

/// All input, kept whole; the lines point into it.
#[derive(Default)]
struct Input {
    buffers: Vec<Vec<u8>>,
    lines: Vec<LineRef>,
}

impl Input {
    fn text(&self, line: LineRef) -> &[u8] {
        &self.buffers[line.buffer][line.start..line.end]
    }

    /// Reads a whole stream and splits it into lines. An unterminated last line is a
    /// line; an empty input has none.
    fn read(&mut self, stream: &mut Stream) -> Result<(), Errno> {
        let data = read_all(stream)?;
        self.buffers.try_reserve(1).map_err(|_| Errno::ENOMEM)?;
        let buffer = self.buffers.len();
        let mut position = 0;
        while position < data.len() {
            let end = data[position..]
                .iter()
                .position(|&c| c == b'\n')
                .map_or(data.len(), |offset| position + offset);
            self.lines.try_reserve(1).map_err(|_| Errno::ENOMEM)?;
            self.lines.push(LineRef { buffer, start: position, end });
            if end == data.len() {
                break;
            }
            position = end + 1;
        }
        self.buffers.push(data);
        Ok(())
    }
}

/// A numeric key: optional blanks, an optional sign, digits, an optional fraction.
/// Whatever follows is ignored; a line without digits is zero.
struct Number<'a> {
    integer: &'a [u8],
    fraction: &'a [u8],
    negative: bool,
}

fn parse_number(text: &[u8]) -> Number<'_> {
    let mut position = 0;
    while position < text.len() && (text[position] == b' ' || text[position] == b'\t') {
        position += 1;
    }
    let mut negative = false;
    if position < text.len() && (text[position] == b'+' || text[position] == b'-') {
        negative = text[position] == b'-';
        position += 1;
    }
    let mut start = position;
    while position < text.len() && text[position].is_ascii_digit() {
        position += 1;
    }
    while start < position && text[start] == b'0' {
        start += 1;
    }
    let integer = &text[start..position];
    let mut fraction: &[u8] = &[];
    if position < text.len() && text[position] == b'.' {
        position += 1;
        let fraction_start = position;
        while position < text.len() && text[position].is_ascii_digit() {
            position += 1;
        }
        fraction = &text[fraction_start..position];
    }
    // Zero has no sign: -0 and 0.00 equal 0.
    let zero = integer.is_empty() && fraction.iter().all(|&c| c == b'0');
    if zero {
        negative = false;
    }
    Number { integer, fraction, negative }
}

fn compare_magnitude(a: &Number, b: &Number) -> Ordering {
    // Leading zeros are gone, so a longer integer part is a larger number.
    a.integer
        .len()
        .cmp(&b.integer.len())
        .then_with(|| a.integer.cmp(b.integer))
        .then_with(|| {
            let length = a.fraction.len().max(b.fraction.len());
            for i in 0..length {
                let left = a.fraction.get(i).copied().unwrap_or(b'0');
                let right = b.fraction.get(i).copied().unwrap_or(b'0');
                if left != right {
                    return left.cmp(&right);
                }
            }
            Ordering::Equal
        })
}

fn compare_numeric(left: &[u8], right: &[u8]) -> Ordering {
    let a = parse_number(left);
    let b = parse_number(right);
    if a.negative != b.negative {
        return if a.negative { Ordering::Less } else { Ordering::Greater };
    }
    let result = compare_magnitude(&a, &b);
    if a.negative {
        result.reverse()
    } else {
        result
    }
}

fn compare_lines(left: &[u8], right: &[u8], options: &Options) -> Ordering {
    let result = if options.numeric { compare_numeric(left, right) } else { left.cmp(right) };
    if options.reverse {
        result.reverse()
    } else {
        result
    }
}

/// Stable merge sort; `scratch` is as long as `items`. An item from the right half
/// goes first only if it compares strictly less, so equal keys keep input order.
fn merge_sort(input: &Input, items: &mut [LineRef], scratch: &mut [LineRef], options: &Options) {
    let count = items.len();
    if count < 2 {
        return;
    }
    let middle = count / 2;
    merge_sort(input, &mut items[..middle], &mut scratch[..middle], options);
    merge_sort(input, &mut items[middle..], &mut scratch[middle..], options);
    let (mut i, mut j) = (0, middle);
    for slot in scratch.iter_mut() {
        let take_right = j < count
            && (i >= middle
                || compare_lines(input.text(items[j]), input.text(items[i]), options)
                    == Ordering::Less);
        if take_right {
            *slot = items[j];
            j += 1;
        } else {
            *slot = items[i];
            i += 1;
        }
    }
    items.copy_from_slice(scratch);
}

fn read_into(input: &mut Input, stream: &mut Stream, label: &[u8]) -> bool {
    match input.read(stream) {
        Ok(()) => true,
        Err(e) => {
            perror(label, e);
            false
        }
    }
}

pub fn sort(args: Args) -> i32 {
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
                b'n' => options.numeric = true,
                b'r' => options.reverse = true,
                b'u' => options.unique = true,
                _ => return usage(b"[-n] [-r] [-u] [FILE...]"),
            }
        }
        first += 1;
    }

    let mut input = Input::default();
    if first == args.len() {
        if !read_into(&mut input, &mut io::stdin(), b"(standard input)") {
            return 1;
        }
    } else {
        for &path in &args[first..] {
            if path == b"-" {
                if !read_into(&mut input, &mut io::stdin(), path) {
                    return 1;
                }
                continue;
            }
            let mut stream = match Stream::open(path, b"rb") {
                Ok(stream) => stream,
                Err(e) => {
                    perror(path, e);
                    return 1;
                }
            };
            if !read_into(&mut input, &mut stream, path) {
                return 1;
            }
            if let Err(e) = stream.close() {
                perror(path, e);
                return 1;
            }
        }
    }

    let mut lines = core::mem::take(&mut input.lines);
    if lines.len() > 1 {
        let mut scratch = Vec::new();
        if scratch.try_reserve_exact(lines.len()).is_err() {
            error(&[b"out of memory"]);
            return 1;
        }
        scratch.resize(lines.len(), lines[0]);
        merge_sort(&input, &mut lines, &mut scratch, &options);
    }
    if options.unique {
        let mut kept = 0;
        for i in 0..lines.len() {
            let duplicate = kept != 0
                && compare_lines(input.text(lines[kept - 1]), input.text(lines[i]), &options)
                    == Ordering::Equal;
            if !duplicate {
                lines[kept] = lines[i];
                kept += 1;
            }
        }
        lines.truncate(kept);
    }
    for &line in &lines {
        if out(input.text(line)).is_err() || out(b"\n").is_err() {
            error(&[b"write error"]);
            return 1;
        }
    }
    0
}
