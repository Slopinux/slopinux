//! Pathname expansion (POSIX XCU 2.13), byte-wise as in the C locale. In a pattern,
//! `\x` always stands for a literal x; the expansion escapes every byte that was
//! quoted or came from an expansion.

use alloc::boxed::Box;
use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fs::{self, ReadDir};

use crate::say;
use crate::shell::at;

const PATH_BYTES: usize = 4096;

/// A character class of the C locale.
fn in_class(name: &[u8], c: u8) -> Option<bool> {
    let member = match name {
        b"alnum" => c.is_ascii_alphanumeric(),
        b"alpha" => c.is_ascii_alphabetic(),
        b"blank" => c == b' ' || c == b'\t',
        b"cntrl" => c < 32 || c == 127,
        b"digit" => c.is_ascii_digit(),
        b"graph" => c.is_ascii_graphic(),
        b"lower" => c.is_ascii_lowercase(),
        b"print" => c.is_ascii_graphic() || c == b' ',
        b"punct" => c.is_ascii_punctuation(),
        b"space" => matches!(c, b' ' | b'\t' | b'\n' | 0x0b | 0x0c | b'\r'),
        b"upper" => c.is_ascii_uppercase(),
        b"xdigit" => c.is_ascii_hexdigit(),
        _ => return None,
    };
    Some(member)
}

/// `p` follows '['. The offset after the closing ']' and whether `c` matched, or
/// `None` when the bracket expression is not terminated (then '[' is an ordinary
/// byte).
fn bracket(pattern: &[u8], mut p: usize, c: u8) -> Option<(usize, bool)> {
    let negate = at(pattern, p) == b'!';
    let mut found = false;
    if negate {
        p += 1;
    }
    let mut first = true;
    while first || at(pattern, p) != b']' {
        first = false;
        if at(pattern, p) == 0 {
            return None;
        }
        if at(pattern, p) == b'[' && at(pattern, p + 1) == b':' {
            let rest = pattern.get(p + 2..).unwrap_or(&[]);
            if let Some(length) = rest.windows(2).position(|pair| pair == b":]") {
                if let Some(member) = in_class(&rest[..length], c) {
                    found |= member;
                    p += 2 + length + 2;
                    continue;
                }
            }
        }
        if at(pattern, p) == b'\\' && at(pattern, p + 1) != 0 {
            p += 1;
        }
        let low = at(pattern, p);
        p += 1;
        let mut high = low;
        if at(pattern, p) == b'-' && at(pattern, p + 1) != b']' && at(pattern, p + 1) != 0 {
            p += 1;
            if at(pattern, p) == b'\\' && at(pattern, p + 1) != 0 {
                p += 1;
            }
            high = at(pattern, p);
            p += 1;
        }
        if low <= c && c <= high {
            found = true;
        }
    }
    Some((p + 1, found != negate))
}

/// Whether `name` matches `pattern` as a whole.
pub fn matches(pattern: &[u8], name: &[u8]) -> bool {
    let mut p = 0;
    let mut n = 0;
    let mut star: Option<(usize, usize)> = None;
    loop {
        let pc = at(pattern, p);
        let nc = at(name, n);
        if pc == b'*' {
            p += 1;
            star = Some((p, n));
            continue;
        }
        if pc == 0 && nc == 0 {
            return true;
        }
        if pc != 0 && nc != 0 {
            let mut next = p + 1;
            let ok = if pc == b'?' {
                true
            } else if pc == b'[' {
                match bracket(pattern, p + 1, nc) {
                    Some((end, matched)) => {
                        next = end;
                        matched
                    }
                    None => nc == b'[',
                }
            } else if pc == b'\\' && at(pattern, p + 1) != 0 {
                next = p + 2;
                at(pattern, p + 1) == nc
            } else {
                pc == nc
            };
            if ok {
                p = next;
                n += 1;
                continue;
            }
        }
        match star {
            Some((star_pattern, star_name)) if at(name, star_name) != 0 => {
                p = star_pattern;
                n = star_name + 1;
                star = Some((star_pattern, star_name + 1));
            }
            _ => return false,
        }
    }
}

fn has_wildcard(component: &[u8]) -> bool {
    let mut i = 0;
    while i < component.len() {
        let c = component[i];
        if c == b'\\' && i + 1 < component.len() {
            i += 1;
        } else if c == b'*' || c == b'?' || c == b'[' {
            return true;
        }
        i += 1;
    }
    false
}

fn unescape(component: &[u8], out: &mut Vec<u8>) {
    let mut i = 0;
    while i < component.len() {
        if component[i] == b'\\' && i + 1 < component.len() {
            i += 1;
        }
        out.push(component[i]);
        i += 1;
    }
}

fn unescaped_length(component: &[u8]) -> usize {
    let mut length = 0;
    let mut i = 0;
    while i < component.len() {
        if component[i] == b'\\' && i + 1 < component.len() {
            i += 1;
        }
        i += 1;
        length += 1;
    }
    length
}

/// The reader keeps its buffer on the heap, out of the recursive frames of
/// [`Glob::walk`].
#[inline(never)]
fn open_directory(path: &[u8]) -> Option<Box<ReadDir>> {
    ReadDir::open(path).ok().map(Box::new)
}

struct Glob<'a> {
    space: &'a mut usize,
    argv: &'a mut Vec<Vec<u8>>,
    capacity: usize,
    failed: bool,
    path: Vec<u8>,
}

impl Glob<'_> {
    fn add_match(&mut self, length: usize) {
        if self.failed {
            return;
        }
        if self.argv.len() == self.capacity {
            say!(b"word expansion: too many arguments");
            self.failed = true;
            return;
        }
        if length + 1 > *self.space {
            say!(b"word expansion: ", Errno::E2BIG);
            self.failed = true;
            return;
        }
        self.argv.push(self.path[..length].to_vec());
        *self.space -= length + 1;
    }

    fn add_if_exists(&mut self, length: usize) {
        self.path.truncate(length);
        let found = if length == 0 { fs::lstat(b".") } else { fs::lstat(&self.path) };
        if found.is_ok() {
            self.add_match(length);
        }
    }

    /// `path[..length]` is a directory prefix, empty or ending in '/'. Literal
    /// components are appended in a loop, so only wildcard components recurse.
    fn walk(&mut self, mut length: usize, mut pattern: &[u8]) {
        loop {
            if pattern.is_empty() {
                // A pattern ending in '/'.
                self.add_if_exists(length);
                return;
            }
            let mut end = 0;
            while end < pattern.len() && pattern[end] != b'/' {
                if pattern[end] == b'\\' && end + 1 < pattern.len() {
                    end += 1;
                }
                end += 1;
            }
            let mut rest = end;
            while rest < pattern.len() && pattern[rest] == b'/' {
                rest += 1;
            }
            let slashes = rest - end;
            let last = end == pattern.len();
            let component = &pattern[..end];

            if !has_wildcard(component) {
                if length + unescaped_length(component) + slashes >= PATH_BYTES {
                    return;
                }
                self.path.truncate(length);
                unescape(component, &mut self.path);
                length = self.path.len();
                if last {
                    self.add_if_exists(length);
                    return;
                }
                self.path.resize(self.path.len() + slashes, b'/');
                length += slashes;
                pattern = &pattern[rest..];
                continue;
            }

            self.path.truncate(length);
            // Unreadable or missing: no matches.
            let Some(mut directory) = open_directory(if length == 0 { b"." } else { &self.path }) else {
                return;
            };
            let explicit_dot = component.first() == Some(&b'.') || component.starts_with(b"\\.");
            while !self.failed {
                let name = match directory.next_entry() {
                    Ok(Some(entry)) => entry.name.to_vec(),
                    _ => break,
                };
                if name == b"." || name == b".." {
                    continue;
                }
                if (name.first() == Some(&b'.') && !explicit_dot) || !matches(component, &name) {
                    continue;
                }
                if length + name.len() + slashes >= PATH_BYTES {
                    continue;
                }
                self.path.truncate(length);
                self.path.extend_from_slice(&name);
                if last {
                    self.add_match(length + name.len());
                } else {
                    self.path.resize(self.path.len() + slashes, b'/');
                    self.walk(length + name.len() + slashes, &pattern[rest..]);
                }
            }
            return;
        }
    }
}

/// Appends the sorted matches of `pattern` to `argv` (at most `capacity` in all,
/// each counted in `space`); returns their number, or fails after a diagnostic.
pub fn glob(pattern: &[u8], space: &mut usize, argv: &mut Vec<Vec<u8>>, capacity: usize) -> Result<usize, ()> {
    let first = argv.len();
    let mut glob = Glob { space, argv, capacity, failed: false, path: Vec::new() };
    let mut pattern = pattern;
    while pattern.first() == Some(&b'/') {
        if glob.path.len() < PATH_BYTES - 1 {
            glob.path.push(b'/');
        }
        pattern = &pattern[1..];
    }
    let length = glob.path.len();
    glob.walk(length, pattern);
    if glob.failed {
        return Err(());
    }
    glob.argv[first..].sort_unstable();
    Ok(glob.argv.len() - first)
}
