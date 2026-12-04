//! Interactive history (D-040): the latest commands in memory, and a private
//! snapshot in `$HOME/.slopsh_history` that sessions merge into. The snapshot holds
//! NUL-delimited commands, so embedded physical newlines are preserved.

use alloc::vec;
use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd::{
    self, Fd, LOCK_EX, O_CLOEXEC, O_CREAT, O_EXCL, O_NOCTTY, O_NOFOLLOW, O_NONBLOCK, O_RDONLY, O_WRONLY,
};
use sloplibc::{fs, process};

use crate::editor_config::home_path;
use crate::say;
use crate::shell::{decimal, Shell, INPUT_MAX, OPT_NOLOG};

/// Commands kept in memory and in the snapshot.
pub const HISTORY_MAX: usize = 100;
/// The largest snapshot read or written.
const HISTORY_BYTES: usize = 256 * 1024;

pub struct History {
    /// Oldest first.
    pub entries: Vec<Vec<u8>>,
    /// The snapshot, or `None` when history is not saved.
    path: Option<Vec<u8>>,
}

/// A regular file of the user's with mode 0600 and a single link.
fn private_file(fd: Fd) -> bool {
    fs::fstat(fd).is_ok_and(|info| {
        info.is_file() && info.st_mode & 0o7777 == 0o600 && info.st_uid == process::getuid() && info.st_nlink == 1
    })
}

/// The snapshot's bytes; empty when it is missing. `None` for unsafe, oversized or
/// malformed files, which are left alone.
fn read_snapshot(path: &[u8]) -> Option<Vec<u8>> {
    let fd = match fd::open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY, 0) {
        Ok(fd) => fd,
        Err(Errno::ENOENT) => return Some(Vec::new()),
        Err(_) => return None,
    };
    let mut bytes = None;
    if private_file(fd) {
        if let Ok(info) = fs::fstat(fd) {
            if (0..=HISTORY_BYTES as i64).contains(&info.st_size) {
                bytes = read_exactly(fd, info.st_size as usize);
            }
        }
    }
    if let Some(snapshot) = &bytes {
        if snapshot.last().is_some_and(|&last| last != 0) {
            bytes = None;
        }
    }
    if fd::close(fd).is_err() {
        return None;
    }
    bytes
}

fn read_exactly(fd: Fd, size: usize) -> Option<Vec<u8>> {
    let mut bytes = vec![0u8; size];
    let mut length = 0;
    while length < size {
        match fd::read(fd, &mut bytes[length..]) {
            Err(Errno::EINTR) => continue,
            Err(_) | Ok(0) => return None,
            Ok(count) => length += count,
        }
    }
    Some(bytes)
}

/// The commands of a snapshot (empty, or ending with a NUL), with their offsets.
fn commands(snapshot: &[u8]) -> impl Iterator<Item = (usize, &[u8])> {
    let body = snapshot.strip_suffix(&[0]);
    let mut start = 0;
    body.into_iter().flat_map(|body| body.split(|&c| c == 0)).map(move |command| {
        let at = start;
        start += command.len() + 1;
        (at, command)
    })
}

impl History {
    /// The history of `home`'s snapshot, or an empty one kept only in memory when
    /// there is no trusted HOME.
    pub fn new(home: Option<&[u8]>) -> History {
        let mut history = History { entries: Vec::new(), path: None };
        let Some(home) = home else {
            return history;
        };
        history.path = home_path(home, b"/.slopsh_history");
        if let Some(snapshot) = history.path.as_deref().and_then(read_snapshot) {
            for (_, command) in commands(&snapshot) {
                if !command.is_empty() && command.len() <= INPUT_MAX {
                    history.remember(command);
                }
            }
        }
        history
    }

    pub fn len(&self) -> usize {
        self.entries.len()
    }

    fn remember(&mut self, text: &[u8]) {
        if self.entries.len() == HISTORY_MAX {
            self.entries.remove(0);
        }
        self.entries.push(text.to_vec());
    }

    /// Records a submitted command, skipping blank ones and a repeat of the last.
    pub fn add(&mut self, shell: &Shell, text: &[u8]) {
        if shell.option(OPT_NOLOG) || text.iter().all(|c| b" \t\n".contains(c)) {
            return;
        }
        if self.entries.last().is_some_and(|last| last == text) {
            return;
        }
        self.remember(text);
        let Some(path) = &self.path else {
            return;
        };

        // A separate, stable lock serializes read/merge/rename across sessions.
        let Some(lock) = home_path(path, b".lock") else {
            return;
        };
        let Ok(fd) = fd::open(&lock, O_RDONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY, 0o600)
        else {
            return;
        };
        if private_file(fd) {
            let locked = loop {
                match fd::flock(fd, LOCK_EX) {
                    Err(Errno::EINTR) => continue,
                    other => break other,
                }
            };
            if locked.is_ok() {
                save_locked(path, text);
            }
        }
        if let Err(error) = fd::close(fd) {
            say!(b"history: ", error);
        }
    }
}

/// Merges `text` into the latest snapshot, evicting the oldest commands to stay
/// within the limits, unless it repeats the snapshot's last command.
fn save_locked(path: &[u8], text: &[u8]) {
    let Some(snapshot) = read_snapshot(path) else {
        return;
    };
    let starts: Vec<usize> = commands(&snapshot).map(|(start, _)| start).collect();
    let last = commands(&snapshot).last().map_or(&[][..], |(_, command)| command);
    let size = text.len() + 1;
    let mut first = 0;
    let mut start = 0;
    while first < starts.len() && (starts.len() - first >= HISTORY_MAX || snapshot.len() - start + size > HISTORY_BYTES)
    {
        first += 1;
        start = starts.get(first).copied().unwrap_or(snapshot.len());
    }
    if last != text {
        replace_snapshot(path, &snapshot[start..], text);
    }
}

fn write_all(fd: Fd, bytes: &[u8]) -> bool {
    fd::write_all(fd, bytes).is_ok()
}

/// Writes the new snapshot to a private temporary file and renames it over the old.
fn replace_snapshot(path: &[u8], kept: &[u8], text: &[u8]) {
    let mut temp = path.to_vec();
    temp.push(b'.');
    temp.extend_from_slice(&decimal(i64::from(process::getpid())));
    temp.extend_from_slice(b".tmp");
    if temp.len() >= crate::editor_config::PATH_SIZE {
        return;
    }
    let Ok(fd) = fd::open(&temp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0o600) else {
        return;
    };
    let mut ok = private_file(fd) && write_all(fd, kept) && write_all(fd, text) && write_all(fd, &[0]);
    if fd::close(fd).is_err() {
        ok = false;
    }
    if !ok || fs::rename(&temp, path).is_err() {
        if let Err(error) = fs::unlink(&temp) {
            if error != Errno::ENOENT {
                say!(b"history: ", error);
            }
        }
    }
}
