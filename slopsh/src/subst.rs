//! `$(...)` runs its body in a forked copy of the shell with stdout on a pipe. The
//! output becomes part of the word with trailing newlines removed; it is never split
//! into fields or re-parsed, and pathname expansion treats it as quoted text.

use alloc::vec;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd};
use sloplibc::process::_exit;

use crate::jobs::{self, Launch};
use crate::process::{close_reporting, dup_fd, pipe, wait};
use crate::shell::Shell;
use crate::word::Expansion;
use crate::{eval, parse, say, signals};

/// Runs in the child. The body was validated while the enclosing command was
/// parsed; it is parsed again from the same source text, so functions defined in it
/// keep that text alive.
fn run_body(shell: &mut Shell, inner: usize) -> i32 {
    shell.interactive = false;
    shell.exiting = false;
    shell.loop_depth = 0;
    let source = shell.source.clone();
    let list = match parse::parse_substitution(&source, inner) {
        Ok(list) => list,
        Err(error) => {
            say!(b"command substitution: ", error.message);
            return 2;
        }
    };
    // An empty body (or only comments) runs nothing and succeeds.
    if list.is_empty() {
        return 0;
    }
    eval::execute(shell, &list)
}

/// Reads the output into the word; the reason it failed, if it did.
fn collect(fd: Fd, xp: &mut Expansion) -> Result<(), &'static str> {
    let mut chunk = vec![0u8; 4096];
    loop {
        let count = match fd::read(fd, &mut chunk) {
            Err(Errno::EINTR) => continue,
            Err(error) => return Err(error.description().unwrap_or("read error")),
            Ok(0) => return Ok(()),
            Ok(count) => count,
        };
        let data = &chunk[..count];
        if data.contains(&0) {
            return Err("output contains a NUL byte");
        }
        if count > *xp.space {
            return Err(Errno::E2BIG.description().unwrap_or("Argument list too long"));
        }
        xp.out.extend_from_slice(data);
        *xp.space -= count;
    }
}

/// Runs the substitution whose body starts at `inner` and adds its output to the
/// word. Failures are reported here.
pub fn substitute(xp: &mut Expansion, inner: usize) -> Result<(), ()> {
    let [read, write] = match pipe() {
        Ok(ends) => ends,
        Err(error) => {
            say!(b"command substitution: pipe: ", error);
            return Err(());
        }
    };
    // Not a job: it stays in the shell's process group (D-030).
    let mut launch = Launch { pgid: 0, foreground: false, background: false, job: false };
    let pid = match jobs::fork(xp.shell, &mut launch) {
        Ok(pid) => pid,
        Err(()) => {
            let _ = close_reporting(read);
            let _ = close_reporting(write);
            return Err(());
        }
    };
    if pid == 0 {
        if let Err(error) = dup_fd(write, 1) {
            say!(b"command substitution: ", error);
            _exit(1);
        }
        if close_reporting(read).is_err() || close_reporting(write).is_err() {
            _exit(1);
        }
        let status = run_body(xp.shell, inner);
        signals::child_exit(xp.shell, status);
    }

    let start = xp.out.len();
    let mut failed = close_reporting(write).is_err();
    let problem = collect(read, xp).err();
    if problem.is_some() {
        failed = true;
    }
    // Closing first lets a child still writing see EPIPE instead of blocking.
    if close_reporting(read).is_err() {
        failed = true;
    }
    let status = wait(pid);
    if let Some(problem) = problem {
        say!(b"command substitution: ", problem);
    }
    if failed {
        return Err(());
    }
    while xp.out.len() > start && xp.out.last() == Some(&b'\n') {
        xp.out.pop();
        *xp.space += 1;
    }
    xp.shell.substitution_ran = true;
    xp.shell.substitution_status = status;
    Ok(())
}
