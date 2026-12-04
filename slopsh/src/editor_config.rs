//! The editor's per-user preferences in `$HOME/.slopsh.conf` (D-042): SSI
//! `key = on|off` lines for `highlight` and `suggestions`, both on by default. The
//! file is data, read once when the interactive editor starts.

use alloc::vec;
use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, O_CLOEXEC, O_NOCTTY, O_NOFOLLOW, O_NONBLOCK, O_RDONLY};
use sloplibc::{fs, process};

use crate::diag::emit;
use crate::{err_raw, say};
use crate::shell::Shell;
use crate::variables;

const CONFIG_MAX: usize = 4096;
/// Longest path the editor builds under HOME (with its terminating NUL).
pub const PATH_SIZE: usize = 4096;

#[derive(Clone, Copy)]
pub struct Config {
    pub highlight: bool,
    pub suggestions: bool,
}

impl Default for Config {
    fn default() -> Config {
        Config { highlight: true, suggestions: true }
    }
}

/// A trusted absolute HOME, or `None` when editor files cannot be used: the
/// directory must belong to the user and not be group- or world-writable.
pub fn editor_home(shell: &Shell) -> Option<Vec<u8>> {
    let home = variables::get(shell, b"HOME")?;
    if home.first() != Some(&b'/') {
        return None;
    }
    let info = fs::stat(&home).ok()?;
    if !info.is_dir() || info.st_uid != process::getuid() || info.st_mode & 0o022 != 0 {
        return None;
    }
    Some(home)
}

/// `home` followed by `name`, or `None` if the path would not fit in `PATH_SIZE`.
pub fn home_path(home: &[u8], name: &[u8]) -> Option<Vec<u8>> {
    let length = home.len().checked_add(name.len())?;
    if length >= PATH_SIZE {
        return None;
    }
    let mut path = Vec::with_capacity(length);
    path.extend_from_slice(home);
    path.extend_from_slice(name);
    Some(path)
}

fn trim(mut text: &[u8]) -> &[u8] {
    while let [b' ' | b'\t' | b'\r', rest @ ..] = text {
        text = rest;
    }
    while let [rest @ .., b' ' | b'\t' | b'\r'] = text {
        text = rest;
    }
    text
}

fn parse_line(line: &[u8], config: &mut Config) -> Result<(), ()> {
    let line = match line.iter().position(|&c| c == b'#') {
        Some(comment) => &line[..comment],
        None => line,
    };
    let line = trim(line);
    if line.is_empty() {
        return Ok(());
    }
    let equals = line.iter().position(|&c| c == b'=').ok_or(())?;
    let key = trim(&line[..equals]);
    let value = trim(&line[equals + 1..]);
    let on = match value {
        b"on" => true,
        b"off" => false,
        _ => return Err(()),
    };
    match key {
        b"highlight" => config.highlight = on,
        b"suggestions" => config.suggestions = on,
        _ => return Err(()),
    }
    Ok(())
}

/// Bounds the read itself as well as `st_size`: another writer may grow the file.
fn read_config(fd: fd::Fd, bytes: &mut [u8]) -> Result<usize, Errno> {
    let mut length = 0;
    while length < bytes.len() {
        match fd::read(fd, &mut bytes[length..]) {
            Err(Errno::EINTR) => continue,
            Err(error) => return Err(error),
            Ok(0) => break,
            Ok(count) => length += count,
        }
    }
    Ok(length)
}

fn ignore_untrusted() {
    emit(
        b"slopsh: .slopsh.conf: ignored: not a singly linked regular file owned by you without group or \
          world write permission; using defaults\n",
    );
}

/// The configuration under `home`: the defaults when there is no trusted HOME or
/// file. A missing file is the normal case; an untrusted or unreadable file, one
/// that is too large or holds a NUL, or an invalid line is reported and leaves both
/// defaults in effect.
pub fn load(home: Option<&[u8]>) -> Config {
    let defaults = Config::default();
    let Some(path) = home.and_then(|home| home_path(home, b"/.slopsh.conf")) else {
        return defaults;
    };
    let fd = match fd::open(&path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY, 0) {
        Ok(fd) => fd,
        Err(Errno::ENOENT) => return defaults,
        Err(Errno::ELOOP) => {
            ignore_untrusted();
            return defaults;
        }
        Err(error) => {
            say!(b".slopsh.conf: ", error, b"; using defaults");
            return defaults;
        }
    };
    let mut bytes = vec![0u8; CONFIG_MAX + 1];
    let mut length = Err(Errno::EINVAL);
    let mut trusted = false;
    match fs::fstat(fd) {
        Err(error) => say!(b".slopsh.conf: ", error, b"; using defaults"),
        Ok(info) => {
            trusted = info.is_file()
                && info.st_nlink == 1
                && info.st_uid == process::getuid()
                && info.st_mode & 0o022 == 0;
            if !trusted {
                ignore_untrusted();
            } else if info.st_size > CONFIG_MAX as i64 {
                length = Ok(CONFIG_MAX + 1);
            } else {
                length = read_config(fd, &mut bytes);
            }
        }
    }
    let closed = fd::close(fd);
    let length = match (closed, length) {
        (Ok(()), Ok(length)) => length,
        _ => {
            if trusted {
                emit(b"slopsh: .slopsh.conf: read error; using defaults\n");
            }
            return defaults;
        }
    };
    if length > CONFIG_MAX || bytes[..length].contains(&0) {
        emit(b"slopsh: .slopsh.conf: too large or contains NUL; using defaults\n");
        return defaults;
    }

    let mut parsed = defaults;
    for (index, line) in bytes[..length].split(|&c| c == b'\n').enumerate() {
        if parse_line(line, &mut parsed).is_err() {
            err_raw!(b"slopsh: .slopsh.conf:", index + 1, b": invalid setting; using defaults\n");
            return defaults;
        }
    }
    parsed
}
