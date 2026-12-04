//! The state of one shell process, and the limits every part of Slopsh shares.

use alloc::rc::Rc;
use alloc::vec::Vec;

use crate::functions::Function;
use crate::jobs::Jobs;
use crate::signals::Signals;
use crate::variables::{Saved, Variable};

/// One physical line.
pub const LINE_MAX: usize = 16384;
/// One command spanning physical lines.
pub const INPUT_MAX: usize = 65536;
/// Words and redirections of one simple command.
pub const WORDS_MAX: usize = 256;
/// Arguments after pathname expansion.
pub const ARGS_MAX: usize = 4096;
/// Bytes one simple command's expanded words may take, each counted with a
/// terminating NUL as in the argument block `execve` receives.
pub const ARGUMENT_BYTES: usize = 131072;
/// Nested command substitutions.
pub const NESTING_MAX: usize = 16;
/// Nested compound commands, and nested `${...}` and `$((...))`.
pub const PARSE_DEPTH_MAX: usize = 100;
/// Nested function calls.
pub const CALL_DEPTH_MAX: u32 = 256;
/// Compound commands and calls being run.
pub const EXEC_DEPTH_MAX: u32 = 1000;
/// Nested `.` files (each holds a descriptor).
pub const DOT_DEPTH_MAX: u32 = 64;
/// The highest descriptor a script may name in a redirection. The shell keeps its
/// own descriptors above it.
pub const FD_MAX: i32 = 9;

/// PATH when it is unset, and for `command -p`.
pub const DEFAULT_PATH: &[u8] = b"/bin:/usr/bin";

// Shell options (options.rs, D-036).
pub const OPT_ALLEXPORT: u32 = 1 << 0;
pub const OPT_ERREXIT: u32 = 1 << 1;
pub const OPT_IGNOREEOF: u32 = 1 << 2;
pub const OPT_MONITOR: u32 = 1 << 3;
pub const OPT_NOCLOBBER: u32 = 1 << 4;
pub const OPT_NOEXEC: u32 = 1 << 5;
pub const OPT_NOGLOB: u32 = 1 << 6;
pub const OPT_NOLOG: u32 = 1 << 7;
pub const OPT_NOTIFY: u32 = 1 << 8;
pub const OPT_NOUNSET: u32 = 1 << 9;
pub const OPT_PIPEFAIL: u32 = 1 << 10;
pub const OPT_VERBOSE: u32 = 1 << 11;
pub const OPT_VI: u32 = 1 << 12;
pub const OPT_XTRACE: u32 = 1 << 13;
pub const OPT_HASHALL: u32 = 1 << 14;

/// The text of one complete command. Its syntax tree refers to it by offsets, and a
/// function keeps the text it was defined in alive by holding a reference.
pub type Source = Rc<Vec<u8>>;

/// The variables saved by `local` in one function call, restored when it returns.
pub type Frame = Vec<Saved>;

pub struct Shell {
    /// The `OPT_*` bits that are on. A forked subshell inherits a copy.
    pub options: u32,
    /// Variables that are not exported; exported ones live only in the environment.
    pub locals: Vec<Variable>,
    /// Names marked by `readonly`, in order.
    pub readonly: Vec<Vec<u8>>,
    pub functions: Vec<Function>,
    /// One frame per function call being run, innermost last.
    pub frames: Vec<Frame>,
    /// `$0`.
    pub name: Vec<u8>,
    /// `$1` onward.
    pub positionals: Vec<Vec<u8>>,
    /// `.` files being read.
    pub dot_depth: u32,
    /// Inside a condition, `!` or a non-final and-or member: `set -e` does not apply.
    pub errexit_ignored: u32,
    /// The last command's own redirection failed.
    pub redirect_failed: bool,
    pub pid: i32,
    /// `$!`, 0 before the first `&`.
    pub last_background: i32,
    pub status: i32,
    pub interactive: bool,
    pub exiting: bool,
    /// Set by command substitution.
    pub substitution_ran: bool,
    pub substitution_status: i32,
    /// Loops enclosing the current command.
    pub loop_depth: u32,
    /// Loops still to leave for `break`.
    pub breaking: u32,
    /// `continue` the innermost loop being left.
    pub continuing: bool,
    /// `return` from the current function.
    pub returning: bool,
    pub call_depth: u32,
    /// Bounded by `EXEC_DEPTH_MAX`.
    pub exec_depth: u32,
    /// A depth limit unwinds to the top-level command.
    pub aborting: bool,
    /// Interactive Ctrl-C abandons the top-level command.
    pub interrupted: bool,
    /// The pipeline being run (offsets into `job_source`), for job listings.
    pub job_text: usize,
    pub job_text_end: usize,
    /// The text `job_text` points into.
    pub job_source: Source,
    /// The text the commands being run were parsed from. Every word that is
    /// expanded refers to it.
    pub source: Source,
    /// Where `getopts` is inside a word of grouped options (`-abc`). Any assignment
    /// to OPTIND by the script resets it (PR #36 review).
    pub getopts_offset: usize,
    pub jobs: Jobs,
    pub signals: Signals,
}

impl Shell {
    pub fn new(name: &[u8]) -> Shell {
        Shell {
            options: 0,
            locals: Vec::new(),
            readonly: Vec::new(),
            functions: Vec::new(),
            frames: Vec::new(),
            name: name.to_vec(),
            positionals: Vec::new(),
            dot_depth: 0,
            errexit_ignored: 0,
            redirect_failed: false,
            pid: 0,
            last_background: 0,
            status: 0,
            interactive: false,
            exiting: false,
            substitution_ran: false,
            substitution_status: 0,
            loop_depth: 0,
            breaking: 0,
            continuing: false,
            returning: false,
            call_depth: 0,
            exec_depth: 0,
            aborting: false,
            interrupted: false,
            job_text: 0,
            job_text_end: 0,
            job_source: Rc::new(Vec::new()),
            source: Rc::new(Vec::new()),
            getopts_offset: 0,
            jobs: Jobs::new(),
            signals: Signals::new(),
        }
    }

    pub fn option(&self, bit: u32) -> bool {
        self.options & bit != 0
    }

    /// Whether lists and loops must stop running commands.
    pub fn unwinding(&self) -> bool {
        self.exiting
            || self.returning
            || self.breaking != 0
            || self.continuing
            || self.aborting
            || self.interrupted
    }
}

/// The byte at `index`, or NUL past the end: the scanners treat the end of the text
/// as a terminator, as the text itself never holds a NUL byte.
#[inline]
pub fn at(text: &[u8], index: usize) -> u8 {
    match text.get(index) {
        Some(&byte) => byte,
        None => 0,
    }
}

/// `text[start..end]`, or as much of it as exists.
#[inline]
pub fn span(text: &[u8], start: usize, end: usize) -> &[u8] {
    let end = end.min(text.len());
    text.get(start..end).unwrap_or(&[])
}

/// Whether `text` starts with `prefix` at `index`.
#[inline]
pub fn starts(text: &[u8], index: usize, prefix: &[u8]) -> bool {
    text.get(index..).is_some_and(|rest| rest.starts_with(prefix))
}

/// The index of the first `byte` in `text`.
pub fn find(text: &[u8], byte: u8) -> Option<usize> {
    text.iter().position(|&b| b == byte)
}

/// `byte` is one of `set` (never true for NUL).
#[inline]
pub fn one_of(byte: u8, set: &[u8]) -> bool {
    byte != 0 && set.contains(&byte)
}

/// A decimal number as text.
pub fn decimal(value: i64) -> Vec<u8> {
    let mut digits = [0u8; 20];
    let mut count = 0;
    let mut magnitude = value.unsigned_abs();
    loop {
        digits[count] = b'0' + (magnitude % 10) as u8;
        count += 1;
        magnitude /= 10;
        if magnitude == 0 {
            break;
        }
    }
    let mut text = Vec::with_capacity(count + 1);
    if value < 0 {
        text.push(b'-');
    }
    text.extend(digits[..count].iter().rev());
    text
}
