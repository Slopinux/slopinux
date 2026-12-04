//! Reading one process's `/proc/PID/stat` for ps. Kept apart from the ps command so
//! that the exit-race unit test (`tests/slopbox/ps-race-test.rs`) can include it with
//! the common helpers.

use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::io::Stream;

use crate::common::{error, parse_uint, perror, read_all, Line};

/// Longest command name ps keeps, in bytes.
pub const COMMAND_MAX: usize = 63;

/// One `/proc/PID/stat` entry as ps shows it.
pub struct Process {
    pub pid: i32,
    pub ppid: i32,
    pub state: u8,
    pub command: Vec<u8>,
}

pub enum Outcome {
    Read(Process),
    /// The process disappeared before or during the read, or its entry did not
    /// have the expected shape.
    Gone,
    /// A real error, already reported on standard error.
    Failed,
}

/// Digits at the start of `text` as a 32-bit number; `None` without digits or on
/// overflow.
fn parse_uint_prefix(text: &[u8]) -> Option<u32> {
    let digits = text.iter().take_while(|c| c.is_ascii_digit()).count();
    if digits == 0 {
        return None;
    }
    parse_uint(&text[..digits])
}

/// Reads and parses an opened `/proc/PID/stat` stream and closes it. The process can
/// exit between the open and the read; the read then fails with ESRCH (or ENOENT),
/// which counts as [`Outcome::Gone`], not as an error.
pub fn parse_process_stream(mut input: Stream, path: &[u8], pid: u32) -> Outcome {
    let text = match read_all(&mut input) {
        Ok(text) => text,
        Err(e) => {
            let gone = e == Errno::ENOENT || e == Errno::ESRCH;
            if !gone {
                perror(path, e);
            }
            let _ = input.close();
            return if gone { Outcome::Gone } else { Outcome::Failed };
        }
    };
    if let Err(e) = input.close() {
        perror(path, e);
        return Outcome::Failed;
    }
    // The entry is text: whatever follows a NUL byte is not part of it.
    let text = match text.iter().position(|&c| c == 0) {
        Some(nul) => &text[..nul],
        None => &text[..],
    };
    // The command is in parentheses and may itself contain them: it runs from the
    // first '(' to the last ')'.
    let (Some(open), Some(close)) =
        (text.iter().position(|&c| c == b'('), text.iter().rposition(|&c| c == b')'))
    else {
        return Outcome::Gone;
    };
    if close <= open {
        return Outcome::Gone;
    }
    let name = &text[open + 1..close];
    let name = &name[..name.len().min(COMMAND_MAX)];
    let mut command = Vec::new();
    if command.try_reserve_exact(name.len()).is_err() {
        error(&[b"out of memory"]);
        return Outcome::Failed;
    }
    command.extend_from_slice(name);

    let mut rest = &text[close + 1..];
    if rest.first() == Some(&b' ') {
        rest = &rest[1..];
    }
    let Some((&state, mut rest)) = rest.split_first() else {
        return Outcome::Gone;
    };
    if rest.first() == Some(&b' ') {
        rest = &rest[1..];
    }
    let Some(ppid) = parse_uint_prefix(rest).and_then(|ppid| i32::try_from(ppid).ok()) else {
        return Outcome::Gone;
    };
    let Ok(pid) = i32::try_from(pid) else {
        return Outcome::Gone;
    };
    Outcome::Read(Process { pid, ppid, state, command })
}

/// Reads the process whose `/proc` entry is called `name`. Names that are not a
/// process ID, and processes that vanish, are [`Outcome::Gone`].
pub fn read_process(name: &[u8]) -> Outcome {
    let Some(pid) = parse_uint(name).filter(|&pid| pid <= 0x7fff_ffff) else {
        return Outcome::Gone;
    };
    let path = Line::new().b(b"/proc/").b(name).b(b"/stat").0;
    match Stream::open(&path, b"rb") {
        Ok(input) => parse_process_stream(input, &path, pid),
        Err(e) if e == Errno::ENOENT || e == Errno::ESRCH => Outcome::Gone,
        Err(e) => {
            perror(&path, e);
            Outcome::Failed
        }
    }
}
