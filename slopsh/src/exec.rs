//! Execution of compound commands (POSIX XCU 2.9.4).

use alloc::vec::Vec;

use crate::ast::{CaseItem, Command, Kind, List, Word};
use crate::eval::{assignment_error, execute, with_redirects};
use crate::jobs::{self, Launch};
use crate::shell::{span, Shell, ARGS_MAX, ARGUMENT_BYTES, EXEC_DEPTH_MAX};
use crate::variables::{self, VarError};
use crate::word::{expand, expand_fields, expand_pattern};
use crate::{glob, say, signals};

/// After a loop body: true if the loop must stop.
fn leave_loop(shell: &mut Shell) -> bool {
    if shell.exiting || shell.returning || shell.aborting || shell.interrupted {
        return true;
    }
    if shell.breaking > 0 {
        shell.breaking -= 1;
        return true;
    }
    shell.continuing = false;
    false
}

/// `set -e` does not apply while a condition runs (XCU 2.8.1).
fn run_condition(shell: &mut Shell, condition: &List) -> i32 {
    shell.errexit_ignored += 1;
    let status = execute(shell, condition);
    shell.errexit_ignored -= 1;
    status
}

fn run_if(shell: &mut Shell, condition: &List, body: &List, else_body: &List) -> i32 {
    let status = run_condition(shell, condition);
    if shell.unwinding() {
        return status;
    }
    if status == 0 {
        return execute(shell, body);
    }
    if !else_body.is_empty() {
        return execute(shell, else_body);
    }
    0
}

fn run_while(shell: &mut Shell, until: bool, condition: &List, body: &List) -> i32 {
    let mut status = 0;
    shell.loop_depth += 1;
    loop {
        let result = run_condition(shell, condition);
        if shell.unwinding() {
            // An error, `return` or `exit` in the condition: its status is the
            // loop's, not the last body's (PR #33 review).
            status = result;
            if leave_loop(shell) {
                break;
            }
            continue;
        }
        if (result == 0) == until {
            break;
        }
        status = execute(shell, body);
        if leave_loop(shell) {
            break;
        }
    }
    shell.loop_depth -= 1;
    status
}

/// The values a `for` loop assigns.
#[inline(never)]
fn for_values(shell: &mut Shell, has_in: bool, words: &[Word]) -> Option<Vec<Vec<u8>>> {
    if !has_in {
        return Some(shell.positionals.clone());
    }
    let mut space = ARGUMENT_BYTES;
    let mut values = Vec::new();
    let source = shell.source.clone();
    for word in words {
        expand_fields(shell, &mut space, &source, word, &mut values, ARGS_MAX).ok()?;
    }
    Some(values)
}

#[inline(never)]
fn run_for(shell: &mut Shell, name: &Word, has_in: bool, words: &[Word], body: &List) -> i32 {
    let mut status = 0;
    let Some(values) = for_values(shell, has_in, words) else {
        return 1;
    };
    let name = span(&shell.source, name.start, name.start + name.len).to_vec();
    shell.loop_depth += 1;
    for value in &values {
        match variables::set(shell, &name, value, false) {
            Ok(()) => {}
            Err(VarError::Readonly) => {
                status = assignment_error(shell);
                break;
            }
            Err(VarError::Errno(error)) => {
                say!(name, b": ", error);
                status = 1;
                break;
            }
        }
        status = execute(shell, body);
        if leave_loop(shell) {
            break;
        }
    }
    shell.loop_depth -= 1;
    status
}

/// The body of the first item with a pattern matching the subject, or `None`.
#[inline(never)]
fn case_match<'c>(shell: &mut Shell, subject: &Word, items: &'c [CaseItem]) -> Result<Option<&'c List>, ()> {
    let mut space = ARGUMENT_BYTES;
    let source = shell.source.clone();
    let subject = expand(shell, &mut space, &source, subject).ok_or(())?;
    let after_subject = space;
    for item in items {
        for pattern in &item.patterns {
            space = after_subject;
            let pattern = expand_pattern(shell, &mut space, &source, pattern).ok_or(())?;
            if glob::matches(&pattern, &subject) {
                return Ok(Some(&item.body));
            }
        }
    }
    Ok(None)
}

#[inline(never)]
fn run_case(shell: &mut Shell, subject: &Word, items: &[CaseItem]) -> i32 {
    match case_match(shell, subject, items) {
        Err(()) => 1,
        Ok(None) => 0,
        Ok(Some(body)) if body.is_empty() => 0,
        Ok(Some(body)) => execute(shell, body),
    }
}

fn run_body(shell: &mut Shell, command: &Command) -> i32 {
    match &command.kind {
        Kind::If { condition, body, else_body } => run_if(shell, condition, body, else_body),
        Kind::Loop { until, condition, body } => run_while(shell, *until, condition, body),
        Kind::For { name, has_in, words, body } => run_for(shell, name, *has_in, words, body),
        Kind::Case { subject, items } => run_case(shell, subject, items),
        Kind::Group(body) | Kind::Subshell(body) => execute(shell, body),
        Kind::Simple { .. } | Kind::Function { .. } => 0,
    }
}

/// A subshell runs in a forked copy: nothing it changes reaches the shell.
fn run_subshell(shell: &mut Shell, command: &Command) -> i32 {
    let mut space = ARGUMENT_BYTES;
    shell.interactive = false;
    shell.loop_depth = 0;
    with_redirects(shell, &command.redirects, &mut space, true, false, &mut |shell, _| run_body(shell, command))
}

/// Forks for a subshell and waits for it.
#[inline(never)]
fn fork_subshell(shell: &mut Shell, command: &Command) -> i32 {
    let mut launch = Launch { pgid: 0, foreground: true, background: false, job: true };
    let Ok(pid) = jobs::fork(shell, &mut launch) else {
        return 1;
    };
    if pid == 0 {
        let status = run_subshell(shell, command);
        signals::child_exit(shell, status);
    }
    jobs::wait_foreground(shell, &[pid], launch.pgid)
}

fn execute_inner(shell: &mut Shell, command: &Command, child: bool) -> i32 {
    if let Kind::Subshell(_) = command.kind {
        if child {
            return run_subshell(shell, command);
        }
        return fork_subshell(shell, command);
    }
    let mut space = ARGUMENT_BYTES;
    with_redirects(shell, &command.redirects, &mut space, child, false, &mut |shell, _| run_body(shell, command))
}

/// One budget covers nested compound commands and function calls, so any mix of
/// them stops with an error before the stack runs out (D-028).
pub fn execute_compound(shell: &mut Shell, command: &Command, child: bool) -> i32 {
    if shell.exec_depth == EXEC_DEPTH_MAX {
        say!(b"commands nested too deeply");
        shell.aborting = true;
        return 1;
    }
    shell.exec_depth += 1;
    let status = execute_inner(shell, command, child);
    shell.exec_depth -= 1;
    status
}
