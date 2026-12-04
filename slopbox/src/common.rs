//! Shared helpers for the slopbox commands: diagnostics, numeric parsing, paths and
//! small filesystem operations. Nothing here uses a shell.
//!
//! Every name, path and argument is a byte string; diagnostics and output carry those
//! bytes unchanged.

use alloc::boxed::Box;
use alloc::vec::Vec;
use core::fmt::Write;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, O_CLOEXEC, O_CREAT, O_RDONLY, O_TRUNC, O_WRONLY};
use sloplibc::fs::{self, ReadDir, S_IFBLK, S_IFCHR, S_IFDIR, S_IFIFO, S_IFLNK, S_IFMT, S_IFSOCK};
use sloplibc::global::Global;
use sloplibc::io::{self, Stream};

/// The name diagnostics start with: `slopbox` until a command runs, then the
/// command's name.
static PROGNAME: Global<&'static [u8]> = Global::new(b"slopbox");

pub fn set_progname(name: &'static [u8]) {
    PROGNAME.with(|p| *p = name);
}

pub fn progname() -> &'static [u8] {
    PROGNAME.with(|p| *p)
}

/// A diagnostic or output line under construction. Byte strings go in unchanged;
/// numbers through `core::fmt`.
pub struct Line(pub Vec<u8>);

impl Line {
    pub fn new() -> Line {
        Line(Vec::new())
    }

    pub fn b(mut self, bytes: &[u8]) -> Line {
        self.0.extend_from_slice(bytes);
        self
    }

    pub fn d(mut self, value: impl core::fmt::Display) -> Line {
        let _ = write!(self, "{}", value);
        self
    }
}

impl Write for Line {
    fn write_str(&mut self, s: &str) -> core::fmt::Result {
        self.0.extend_from_slice(s.as_bytes());
        Ok(())
    }
}

/// Writes one message to standard error in a single write; errors there cannot be
/// reported anywhere.
fn emit_stderr(line: Line) {
    let _ = io::stderr().write_all(&line.0);
}

/// `PROG: MESSAGE` on standard error, the message given as byte pieces.
pub fn error(parts: &[&[u8]]) {
    let mut line = Line::new().b(progname()).b(b": ");
    for part in parts {
        line = line.b(part);
    }
    emit_stderr(line.b(b"\n"));
}

/// `PROG: PATH: strerror` on standard error.
pub fn perror(path: &[u8], error: Errno) {
    emit_stderr(Line::new().b(progname()).b(b": ").b(path).b(b": ").d(error).b(b"\n"));
}

/// `usage: PROG USAGE` on standard error; returns the usage status 2.
pub fn usage(text: &[u8]) -> i32 {
    emit_stderr(Line::new().b(b"usage: ").b(progname()).b(b" ").b(text).b(b"\n"));
    2
}

/// Writes bytes to standard output exactly.
pub fn out(data: &[u8]) -> Result<(), Errno> {
    io::stdout().write_all(data)
}

/// Writes bytes and a newline to standard output (`puts`).
pub fn outln(data: &[u8]) -> Result<(), Errno> {
    out(data)?;
    out(b"\n")
}

/// A decimal number that fits in 32 bits, digits only.
pub fn parse_uint(text: &[u8]) -> Option<u32> {
    if text.is_empty() {
        return None;
    }
    let mut number: u32 = 0;
    for &c in text {
        if !c.is_ascii_digit() {
            return None;
        }
        number = number.checked_mul(10)?.checked_add(u32::from(c - b'0'))?;
    }
    Some(number)
}

/// An octal number that fits in 32 bits, digits only.
pub fn parse_octal(text: &[u8]) -> Option<u32> {
    if text.is_empty() {
        return None;
    }
    let mut number: u32 = 0;
    for &c in text {
        if !(b'0'..=b'7').contains(&c) {
            return None;
        }
        number = number.checked_mul(8)?.checked_add(u32::from(c - b'0'))?;
    }
    Some(number)
}

/// A signed 64-bit number: optional sign, then decimal digits or `0x` and hex
/// digits. Fails with `EINVAL` for malformed text and `ERANGE` when out of range.
pub fn parse_number(text: &[u8]) -> Result<i64, Errno> {
    let (negative, mut rest) = match text.split_first() {
        None => return Err(Errno::EINVAL),
        Some((b'-', rest)) => (true, rest),
        Some((b'+', rest)) => (false, rest),
        Some(_) => (false, text),
    };
    let mut base = 10;
    if rest.len() >= 2 && rest[0] == b'0' && (rest[1] == b'x' || rest[1] == b'X') {
        base = 16;
        rest = &rest[2..];
    }
    if rest.is_empty() {
        return Err(Errno::EINVAL);
    }
    let mut number: u64 = 0;
    for &c in rest {
        let digit = match c {
            b'0'..=b'9' => c - b'0',
            b'a'..=b'f' if base == 16 => c - b'a' + 10,
            b'A'..=b'F' if base == 16 => c - b'A' + 10,
            _ => return Err(Errno::EINVAL),
        };
        number = number
            .checked_mul(base)
            .and_then(|n| n.checked_add(u64::from(digit)))
            .ok_or(Errno::ERANGE)?;
    }
    if negative {
        // -(2^63) is the one magnitude above i64::MAX that is representable.
        if number > 1u64 << 63 {
            return Err(Errno::ERANGE);
        }
        Ok(0i64.wrapping_sub_unsigned(number))
    } else {
        i64::try_from(number).map_err(|_| Errno::ERANGE)
    }
}

/// `OWNER[:GROUP]` as numbers; an empty part is -1 (leave unchanged).
pub fn parse_owner(text: &[u8]) -> Option<(u32, u32)> {
    // The owner text is limited to 127 bytes.
    if text.len() >= 128 {
        return None;
    }
    let (owner_text, group) = match text.iter().position(|&c| c == b':') {
        Some(colon) => {
            let group_text = &text[colon + 1..];
            let group =
                if group_text.is_empty() { u32::MAX } else { parse_uint(group_text)? };
            (&text[..colon], group)
        }
        None => (text, u32::MAX),
    };
    let owner = if owner_text.is_empty() { u32::MAX } else { parse_uint(owner_text)? };
    Some((owner, group))
}

/// `DIRECTORY/NAME`, without doubling a trailing slash. `None` when out of memory.
pub fn path_join(directory: &[u8], name: &[u8]) -> Option<Vec<u8>> {
    let slash = !directory.is_empty() && directory[directory.len() - 1] != b'/';
    let total = directory.len().checked_add(name.len())?.checked_add(usize::from(slash))?;
    let mut path = Vec::new();
    path.try_reserve_exact(total).ok()?;
    path.extend_from_slice(directory);
    if slash {
        path.push(b'/');
    }
    path.extend_from_slice(name);
    Some(path)
}

/// The part after the last slash (all of `path` if it has none).
pub fn basename(path: &[u8]) -> &[u8] {
    match path.iter().rposition(|&c| c == b'/') {
        Some(slash) => &path[slash + 1..],
        None => path,
    }
}

pub fn is_dot(name: &[u8]) -> bool {
    name == b"." || name == b".."
}

/// Shell-style matching with `*` and `?`; brackets are literal.
pub fn glob_match(pattern: &[u8], text: &[u8]) -> bool {
    let (mut p, mut t) = (0, 0);
    let mut star: Option<usize> = None;
    let mut retry = 0;
    while t < text.len() {
        let pc = pattern.get(p).copied();
        if pc == Some(b'?') || (pc != Some(b'*') && pc == Some(text[t])) {
            p += 1;
            t += 1;
        } else if pc == Some(b'*') {
            star = Some(p);
            p += 1;
            retry = t;
        } else if let Some(s) = star {
            p = s + 1;
            retry += 1;
            t = retry;
        } else {
            return false;
        }
    }
    while pattern.get(p) == Some(&b'*') {
        p += 1;
    }
    p == pattern.len()
}

/// The ten-character `ls -l` mode column, e.g. `drwxr-xr-x`.
pub fn mode_string(mode: u32) -> [u8; 10] {
    let mut result = [b'-'; 10];
    result[0] = match mode & S_IFMT {
        S_IFDIR => b'd',
        S_IFLNK => b'l',
        S_IFCHR => b'c',
        S_IFBLK => b'b',
        S_IFIFO => b'p',
        S_IFSOCK => b's',
        _ => b'-',
    };
    for (i, &c) in b"rwxrwxrwx".iter().enumerate() {
        if mode & (1 << (8 - i)) != 0 {
            result[i + 1] = c;
        }
    }
    result
}

/// Reads a whole stream into memory. Fails with `ENOMEM` when the data does not fit
/// and with the stream's error when a read fails.
pub fn read_all(stream: &mut Stream) -> Result<Vec<u8>, Errno> {
    let mut buffer: Vec<u8> = Vec::new();
    buffer.try_reserve_exact(4096).map_err(|_| Errno::ENOMEM)?;
    let mut capacity = 4096usize;
    let mut used = 0usize;
    loop {
        if used == capacity {
            if capacity > usize::MAX / 2 {
                return Err(Errno::ENOMEM);
            }
            buffer.try_reserve_exact(capacity).map_err(|_| Errno::ENOMEM)?;
            capacity *= 2;
        }
        buffer.resize(capacity, 0);
        let got = stream.read(&mut buffer[used..capacity]);
        used += got;
        if got == 0 {
            break;
        }
    }
    buffer.truncate(used);
    if stream.error() {
        return Err(stream.last_error());
    }
    Ok(buffer)
}

/// Opens a directory with its buffer on the heap. Kept out of line so that a
/// recursive caller's stack frame does not hold the reader's buffer.
#[inline(never)]
pub fn open_dir(path: &[u8]) -> Result<Box<ReadDir>, Errno> {
    ReadDir::open(path).map(Box::new)
}

/// Removes `path` and, if it is a directory, everything below it, without following
/// symbolic links. With `force`, a missing file is not an error. Returns false after
/// reporting a failure.
pub fn remove_tree(path: &[u8], force: bool) -> bool {
    let st = match fs::lstat(path) {
        Ok(st) => st,
        Err(e) => {
            if force && e == Errno::ENOENT {
                return true;
            }
            perror(path, e);
            return false;
        }
    };
    if st.is_dir() {
        let mut dir = match open_dir(path) {
            Ok(dir) => dir,
            Err(e) => {
                perror(path, e);
                return false;
            }
        };
        // A read error ends the listing; rmdir then reports what is left.
        while let Ok(Some(entry)) = dir.next_entry() {
            if is_dot(entry.name) {
                continue;
            }
            let Some(child) = path_join(path, entry.name) else {
                error(&[b"out of memory"]);
                return false;
            };
            if !remove_tree(&child, force) {
                return false;
            }
        }
        drop(dir);
        if let Err(e) = fs::rmdir(path) {
            if !(force && e == Errno::ENOENT) {
                perror(path, e);
                return false;
            }
        }
        return true;
    }
    if let Err(e) = fs::unlink(path) {
        if !(force && e == Errno::ENOENT) {
            perror(path, e);
            return false;
        }
    }
    true
}

/// Copies the regular file `source` to `destination`, with the source's permission
/// bits if `preserve`. A destination this call created or truncated is removed again
/// when the copy fails. Returns false after reporting a failure.
pub fn copy_file(source: &[u8], destination: &[u8], preserve: bool) -> bool {
    let input = match fd::open(source, O_RDONLY | O_CLOEXEC, 0) {
        Ok(input) => input,
        Err(e) => {
            perror(source, e);
            return false;
        }
    };
    let mut output: Option<fd::Fd> = None;
    let ok = copy_open_file(source, destination, preserve, input, &mut output);
    let mut ok = ok;
    if let Err(e) = fd::close(input) {
        perror(source, e);
        ok = false;
    }
    if let Some(out_fd) = output {
        if let Err(e) = fd::close(out_fd) {
            perror(destination, e);
            ok = false;
        }
        if !ok {
            if let Err(e) = fs::unlink(destination) {
                if e != Errno::ENOENT {
                    perror(destination, e);
                }
            }
        }
    }
    ok
}

/// The body of [`copy_file`] once the source is open. Stores the destination
/// descriptor in `output` as soon as it is open, so the caller can close it.
fn copy_open_file(
    source: &[u8],
    destination: &[u8],
    preserve: bool,
    input: fd::Fd,
    output: &mut Option<fd::Fd>,
) -> bool {
    let src = match fs::fstat(input) {
        Ok(st) => st,
        Err(e) => {
            perror(source, e);
            return false;
        }
    };
    if !src.is_file() {
        error(&[source, b": not a regular file"]);
        return false;
    }
    if let Ok(dst) = fs::stat(destination) {
        if dst.st_dev == src.st_dev && dst.st_ino == src.st_ino {
            error(&[source, b" and ", destination, b" are the same file"]);
            return false;
        }
    }
    let mode = if preserve { src.st_mode & 0o7777 } else { 0o666 };
    let out_fd = match fd::open(destination, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode) {
        Ok(out_fd) => out_fd,
        Err(e) => {
            perror(destination, e);
            return false;
        }
    };
    *output = Some(out_fd);
    let mut buffer = [0u8; 8192];
    loop {
        match fd::read(input, &mut buffer) {
            Ok(0) => break,
            Ok(got) => {
                if let Err(e) = fd::write_all(out_fd, &buffer[..got]) {
                    perror(destination, e);
                    return false;
                }
            }
            Err(e) => {
                perror(source, e);
                return false;
            }
        }
    }
    if preserve {
        if let Err(e) = fs::chmod(destination, src.st_mode & 0o7777) {
            perror(destination, e);
            return false;
        }
    }
    true
}
