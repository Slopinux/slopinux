//! Running lists, pipelines' and-or logic, `set -e`, asynchronous lists, and simple
//! commands with their prefix assignments and redirections.
//!
//! Each simple command expands its words into its own argument list, bounded by
//! `ARGUMENT_BYTES` and `ARGS_MAX`.

use alloc::boxed::Box;
use alloc::vec::Vec;

use sloplibc::process::_exit;

use crate::ast::{Command, Connector, Kind, Pipeline, Redirect, RedirectOp, Word};
use crate::builtins::{self, BuiltinKind};
use crate::diag::flush_stdout;
use crate::jobs::{self, Launch};
use crate::redirect::{self, Restore};
use crate::shell::{span, Frame, Shell, ARGS_MAX, ARGUMENT_BYTES, DEFAULT_PATH, OPT_ERREXIT, OPT_XTRACE};
use crate::trace::Trace;
use crate::variables::{self, VarError};
use crate::word::{expand, expand_assignment, expand_fields, expand_heredoc};
use crate::{command, exec, functions, pipeline, process, say, signals};

/// Applies the redirections in order; each operand's bytes are given back to
/// `space` once its descriptor is in place.
pub fn apply_redirects(shell: &mut Shell, redirects: &[Redirect], space: &mut usize) -> Result<(), ()> {
    let source = shell.source.clone();
    for redirect in redirects {
        let mark = *space;
        let operand = if redirect.op == RedirectOp::Heredoc {
            expand_heredoc(shell, space, &source, redirect)
        } else {
            expand(shell, space, &source, &redirect.operand)
        };
        let Some(operand) = operand else {
            return Err(());
        };
        redirect::apply(redirect, &operand, shell.options)?;
        *space = mark;
    }
    Ok(())
}

/// What runs with the redirections in place.
pub type Run<'r> = &'r mut dyn FnMut(&mut Shell, &mut usize) -> i32;

/// Runs `run` with the redirections applied. In a child process (a pipeline stage
/// or subshell) they are simply applied; in the shell itself the original
/// descriptors are restored afterwards. A redirection failure on a special builtin
/// stops a non-interactive shell.
pub fn with_redirects(
    shell: &mut Shell,
    redirects: &[Redirect],
    space: &mut usize,
    child: bool,
    special: bool,
    run: Run,
) -> i32 {
    if redirects.is_empty() {
        shell.redirect_failed = true; // until `run` has run
        let status = run(shell, space);
        shell.redirect_failed = false;
        return status;
    }
    with_some_redirects(shell, redirects, space, child, special, run)
}

#[inline(never)]
fn with_some_redirects(
    shell: &mut Shell,
    redirects: &[Redirect],
    space: &mut usize,
    child: bool,
    special: bool,
    run: Run,
) -> i32 {
    let abort_on_failure = !child && !shell.interactive && special;
    shell.redirect_failed = true; // until `run` has run
    let saved = if child {
        None
    } else {
        match redirect::save(redirects) {
            Ok(saved) => Some(saved),
            Err(()) => {
                if abort_on_failure {
                    shell.exiting = true;
                }
                return 1;
            }
        }
    };
    let mut status = 1;
    let applied = apply_redirects(shell, redirects, space).is_ok();
    if applied {
        status = run(shell, space);
    } else if abort_on_failure {
        shell.exiting = true;
    }
    if let Some(saved) = saved {
        let outcome = redirect::restore(&saved);
        if outcome == Restore::StandardLost {
            shell.exiting = true;
        }
        if outcome != Restore::Restored {
            return 1;
        }
    }
    // Failures inside `run` (a group's body) are not this command's own.
    shell.redirect_failed = !applied;
    status
}

/// An assignment to a readonly variable ends a non-interactive shell (XCU 2.8.1).
pub fn assignment_error(shell: &mut Shell) -> i32 {
    if !shell.interactive {
        shell.exiting = true;
    }
    1
}

/// Where prefix assignments go (XCU 2.9.1, D-034).
#[derive(Clone, Copy, PartialEq, Eq)]
enum AssignMode {
    /// No command name, or a special builtin.
    Shell,
    /// A program: exported in its process.
    Export,
    /// A function or regular builtin: until it ends.
    Temporary,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Runner {
    Builtin,
    Function,
    Describe,
    Nothing,
    CommandUsage,
    ReplaceShell,
}

struct Simple<'c> {
    words: &'c [Word],
    assignments: usize,
    redirects: &'c [Redirect],
    /// The expanded command name and arguments.
    expanded: Vec<Vec<u8>>,
    /// Where argv starts in `expanded`: past any `command` or `exec`.
    argv: usize,
    /// `None`: $PATH; set by `command -p`.
    path: Option<&'static [u8]>,
    mode: AssignMode,
    /// The variables saved for `AssignMode::Temporary`.
    frame: Frame,
    runner: Runner,
    /// `command -v` (b'v') or `-V` (b'V').
    describe: u8,
}

impl Simple<'_> {
    fn argv(&self) -> &[Vec<u8>] {
        &self.expanded[self.argv..]
    }
}

/// Expands the leading NAME=VALUE words in order, after the redirections, then
/// traces the command for `set -x`.
fn assign(shell: &mut Shell, simple: &mut Simple, space: &mut usize) -> i32 {
    let tracing = shell.option(OPT_XTRACE) && (simple.assignments != 0 || !simple.expanded.is_empty());
    let mut line = if tracing { Some(Trace::start(shell)) } else { None };
    let mut separator = 0u8;
    let source = shell.source.clone();
    let mut status = 0;
    for word in &simple.words[..simple.assignments] {
        let Some(text) = expand_assignment(shell, space, &source, word) else {
            status = 1;
            break;
        };
        // The name is literal: the parser checked.
        let Some(equals) = text.iter().position(|&c| c == b'=') else {
            say!(text, b": not an assignment");
            status = 1;
            break;
        };
        let (name, value) = (&text[..equals], &text[equals + 1..]);
        if let Some(line) = line.as_mut() {
            if separator != 0 {
                line.text(b" ");
            }
            line.text(name);
            line.text(b"=");
            line.word(value, 0);
            separator = b' ';
        }
        if simple.mode == AssignMode::Temporary {
            variables::save(shell, &mut simple.frame, name);
        }
        match variables::set(shell, name, value, simple.mode != AssignMode::Shell) {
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
    }
    if let Some(mut line) = line {
        if status == 0 {
            for word in &simple.expanded {
                line.word(word, separator);
                separator = b' ';
            }
            line.finish();
        }
    }
    status
}

/// Reported before anything runs, so a program never starts with a readonly name
/// changed and a non-interactive shell can stop (XCU 2.8.1).
fn check_readonly(shell: &mut Shell, words: &[Word], assignments: usize) -> i32 {
    for word in &words[..assignments] {
        let name = span(&shell.source, word.start, word.start + word.name_len).to_vec();
        if variables::is_readonly(shell, &name) {
            say!(name, b": readonly variable");
            return assignment_error(shell);
        }
    }
    0
}

/// Builtins write to the buffered standard output; it is flushed before the
/// descriptors are restored.
fn flushed(status: i32) -> i32 {
    if !flush_stdout() && status == 0 {
        return 1;
    }
    status
}

fn search_path(shell: &Shell, simple: &Simple) -> Vec<u8> {
    if let Some(path) = simple.path {
        return path.to_vec();
    }
    variables::get(shell, b"PATH").unwrap_or_else(|| DEFAULT_PATH.to_vec())
}

#[inline(never)]
fn replace_shell(shell: &mut Shell, simple: &Simple) -> i32 {
    let _ = flush_stdout();
    let path = search_path(shell, simple);
    let status = process::exec(shell, simple.argv(), &path);
    // Still here: the signal mask was reset for the program.
    if signals::resume(shell).is_err() || !shell.interactive {
        shell.exiting = true;
    }
    status
}

fn run_runner(shell: &mut Shell, simple: &Simple) -> i32 {
    match simple.runner {
        Runner::Builtin => builtins::run(shell, simple.argv()).unwrap_or(0),
        Runner::Function => functions::call(shell, simple.argv()),
        Runner::Describe => {
            let path = simple.path;
            flushed(command::describe(shell, simple.argv(), simple.describe == b'V', path))
        }
        Runner::Nothing => 0,
        Runner::CommandUsage => {
            say!(b"usage: command [-p] [-v | -V] NAME [ARGUMENT ...]");
            2
        }
        Runner::ReplaceShell => replace_shell(shell, simple),
    }
}

fn assign_then_run(shell: &mut Shell, simple: &mut Simple, space: &mut usize) -> i32 {
    let status = assign(shell, simple, space);
    if status != 0 {
        return status;
    }
    run_runner(shell, simple)
}

/// A special builtin: assignments stay in the shell.
fn run_special(shell: &mut Shell, simple: &mut Simple, space: &mut usize, child: bool) -> i32 {
    simple.mode = AssignMode::Shell;
    simple.runner = Runner::Builtin;
    let redirects = simple.redirects;
    with_redirects(shell, redirects, space, child, true, &mut |shell, space| assign_then_run(shell, simple, space))
}

/// A function or regular builtin, a special builtin run through `command`, or the
/// program of `exec`: the assignments are exported while it runs, then restored.
fn run_temporary(shell: &mut Shell, simple: &mut Simple, space: &mut usize, child: bool, special: bool, runner: Runner) -> i32 {
    simple.mode = AssignMode::Temporary;
    simple.frame = Vec::new();
    simple.runner = runner;
    let redirects = simple.redirects;
    let status =
        with_redirects(shell, redirects, space, child, special, &mut |shell, space| assign_then_run(shell, simple, space));
    variables::restore_frame(shell, core::mem::take(&mut simple.frame));
    status
}

/// Runs in the process that becomes the program.
fn run_external(shell: &mut Shell, simple: &mut Simple, space: &mut usize) -> i32 {
    if apply_redirects(shell, simple.redirects, space).is_err() {
        return 1;
    }
    simple.mode = AssignMode::Export;
    let status = assign(shell, simple, space);
    if status != 0 {
        return status;
    }
    let path = search_path(shell, simple);
    process::exec(shell, simple.argv(), &path)
}

fn run_program(shell: &mut Shell, simple: &mut Simple, space: &mut usize, child: bool) -> i32 {
    if child {
        return run_external(shell, simple, space);
    }
    let mut launch = Launch { pgid: 0, foreground: true, background: false, job: true };
    let Ok(pid) = jobs::fork(shell, &mut launch) else {
        return 1;
    };
    if pid == 0 {
        _exit(run_external(shell, simple, space));
    }
    jobs::wait_foreground(shell, &[pid], launch.pgid)
}

/// `exec` (XCU 2.15): without a command, its redirections and assignments stay in
/// effect in the shell. With one, the program replaces the shell, with the
/// assignments exported. If that fails, a non-interactive shell exits with 126 or
/// 127; an interactive one keeps running with its descriptors and variables as
/// they were. Through `command`, a redirection error does not end the shell.
fn run_exec(shell: &mut Shell, simple: &mut Simple, space: &mut usize, child: bool, special: bool) -> i32 {
    simple.argv += 1;
    if simple.expanded.get(simple.argv).is_some_and(|arg| arg == b"--") {
        simple.argv += 1;
    }
    if simple.argv < simple.expanded.len() {
        return run_temporary(shell, simple, space, child, special, Runner::ReplaceShell);
    }
    // All or nothing: if one redirection fails, the earlier ones are undone.
    let Ok(saved) = redirect::save(simple.redirects) else {
        if special && !child && !shell.interactive {
            shell.exiting = true;
        }
        return 1;
    };
    if apply_redirects(shell, simple.redirects, space).is_err() {
        if redirect::restore(&saved) == Restore::StandardLost || (special && !child && !shell.interactive) {
            shell.exiting = true;
        }
        return 1;
    }
    redirect::discard(&saved);
    shell.redirect_failed = false;
    if special {
        simple.mode = AssignMode::Shell;
        return assign(shell, simple, space);
    }
    // Through `command`, exec is not special: the assignments are temporary, and with
    // no program to receive them they end at once (PR #31 review).
    simple.mode = AssignMode::Temporary;
    simple.frame = Vec::new();
    let status = assign(shell, simple, space);
    variables::restore_frame(shell, core::mem::take(&mut simple.frame));
    status
}

/// `command [-p] [-v | -V] NAME [ARGUMENT...]` (XCU utilities): runs NAME skipping
/// functions, as a regular builtin if it is a special one; -p searches the default
/// PATH; -v and -V describe NAME instead.
fn run_command(shell: &mut Shell, simple: &mut Simple, space: &mut usize, child: bool) -> i32 {
    loop {
        let mut index = simple.argv + 1;
        while let Some(arg) = simple.expanded.get(index) {
            if arg.first() != Some(&b'-') || arg.len() < 2 {
                break;
            }
            if arg == b"--" {
                index += 1;
                break;
            }
            for &option in &arg[1..] {
                match option {
                    b'p' => simple.path = Some(DEFAULT_PATH),
                    b'v' | b'V' => simple.describe = option,
                    _ => return run_temporary(shell, simple, space, child, false, Runner::CommandUsage),
                }
            }
            index += 1;
        }
        simple.argv = index;
        let named = index < simple.expanded.len();
        if simple.describe != 0 {
            let runner = if named { Runner::Describe } else { Runner::CommandUsage };
            return run_temporary(shell, simple, space, child, false, runner);
        }
        if !named {
            return run_temporary(shell, simple, space, child, false, Runner::Nothing);
        }
        let name = &simple.expanded[index];
        if name == b"command" {
            continue;
        }
        let builtin = builtins::kind(name);
        if builtin == BuiltinKind::Special && name == b"exec" {
            return run_exec(shell, simple, space, child, false);
        }
        if builtin != BuiltinKind::None {
            return run_temporary(shell, simple, space, child, false, Runner::Builtin);
        }
        return run_program(shell, simple, space, child);
    }
}

/// The fields of a simple command's words, after its assignments.
#[inline(never)]
fn expand_words(shell: &mut Shell, words: &[Word], space: &mut usize, expanded: &mut Vec<Vec<u8>>) -> Result<(), ()> {
    let source = shell.source.clone();
    for word in words {
        expand_fields(shell, space, &source, word, expanded, ARGS_MAX)?;
    }
    Ok(())
}

/// Lookup order (XCU 2.9.1.1): special builtins, functions, regular builtins
/// (D-029), then PATH. Not inlined: compound commands nest through
/// [`execute_command`], whose frame must stay small.
#[inline(never)]
fn execute_simple(shell: &mut Shell, words: &[Word], assignments: usize, redirects: &[Redirect], child: bool) -> i32 {
    let mut space = ARGUMENT_BYTES;
    // On the heap: function calls and `eval` nest through this frame.
    let mut simple = Box::new(Simple {
        words,
        assignments,
        redirects,
        expanded: Vec::new(),
        argv: 0,
        path: None,
        mode: AssignMode::Shell,
        frame: Vec::new(),
        runner: Runner::Nothing,
        describe: 0,
    });
    shell.substitution_ran = false;
    if expand_words(shell, &words[assignments..], &mut space, &mut simple.expanded).is_err() {
        return 1;
    }
    if check_readonly(shell, words, assignments) != 0 {
        return 1;
    }
    let simple = &mut *simple;
    if simple.expanded.is_empty() {
        return with_redirects(shell, redirects, &mut space, child, false, &mut |shell, space| {
            let status = assign(shell, simple, space);
            if status != 0 {
                return status;
            }
            // With no command name, the last command substitution sets the status.
            if shell.substitution_ran {
                shell.substitution_status
            } else {
                0
            }
        });
    }
    let name = &simple.expanded[0];
    let builtin = builtins::kind(name);
    let is_command = name == b"command";
    if builtin == BuiltinKind::Special && name == b"exec" {
        return run_exec(shell, simple, &mut space, child, true);
    }
    if builtin == BuiltinKind::Special {
        return run_special(shell, simple, &mut space, child);
    }
    if functions::find(shell, name).is_some() {
        return run_temporary(shell, simple, &mut space, child, false, Runner::Function);
    }
    if is_command {
        return run_command(shell, simple, &mut space, child);
    }
    if builtin == BuiltinKind::Regular {
        return run_temporary(shell, simple, &mut space, child, false, Runner::Builtin);
    }
    run_program(shell, simple, &mut space, child)
}

pub fn execute_command(shell: &mut Shell, command: &Command, child: bool) -> i32 {
    match &command.kind {
        Kind::Simple { words, assignments } => {
            execute_simple(shell, words, *assignments, &command.redirects, child)
        }
        Kind::Function { name, body } => functions::define(shell, name, body),
        _ => exec::execute_compound(shell, command, child),
    }
}

/// `set -e` (XCU 2.8.1, `set`): a failing pipeline ends the shell unless it is
/// negated, not the last of its and-or list, or run where -e is ignored (a
/// condition, or anything those run). A compound command other than a subshell
/// never triggers it itself: the commands inside it already were checked.
fn errexit_exempt(list: &[Pipeline], index: usize) -> bool {
    list[index].negated || list.get(index + 1).is_some_and(|next| next.connector != Connector::Then)
}

fn run_pipeline(shell: &mut Shell, list: &[Pipeline], index: usize) -> i32 {
    let pipeline = &list[index];
    let exempt = errexit_exempt(list, index);
    shell.job_text = pipeline.text;
    shell.job_text_end = pipeline.text_end;
    shell.job_source = shell.source.clone();
    shell.errexit_ignored += u32::from(exempt);
    shell.redirect_failed = false;
    let status = pipeline::execute_pipeline(shell, pipeline);
    shell.errexit_ignored -= u32::from(exempt);
    shell.status = if pipeline.negated { i32::from(status == 0) } else { status };
    // A compound command's body was checked inside; a redirection of its own that
    // failed (the body did not run) counts like any failed command.
    let compound = pipeline.commands.len() == 1
        && !matches!(pipeline.commands[0].kind, Kind::Simple { .. } | Kind::Subshell(_))
        && !shell.redirect_failed;
    if shell.status != 0 && shell.option(OPT_ERREXIT) && !exempt && !compound && shell.errexit_ignored == 0 {
        shell.exiting = true;
    }
    shell.status
}

fn skipped(shell: &Shell, pipeline: &Pipeline) -> bool {
    (pipeline.connector == Connector::And && shell.status != 0)
        || (pipeline.connector == Connector::Or && shell.status == 0)
}

/// Runs the and-or list `first..=last` on its own.
fn execute_and_or(shell: &mut Shell, list: &[Pipeline], first: usize, last: usize) -> i32 {
    let mut index = first;
    while !shell.unwinding() {
        if !skipped(shell, &list[index]) {
            let _ = run_pipeline(shell, list, index);
        }
        if index == last {
            break;
        }
        index += 1;
    }
    shell.status
}

/// `LIST &` runs the and-or list in a forked shell, which is the job (D-030). A lone
/// simple command is executed by that child directly, so `$!` is the command
/// itself.
#[inline(never)]
fn execute_background(shell: &mut Shell, list: &[Pipeline], first: usize, last: usize) {
    let text = span(&shell.source, list[first].text, list[last].text_end).to_vec();
    let Some(job) = jobs::reserve(shell, &text) else {
        shell.status = 1;
        return;
    };
    let mut launch = Launch { pgid: 0, foreground: false, background: true, job: true };
    let Ok(pid) = jobs::fork(shell, &mut launch) else {
        shell.status = 1;
        return;
    };
    if pid == 0 {
        drop(job);
        shell.loop_depth = 0;
        let pipeline = &list[first];
        if first == last && pipeline.commands.len() == 1 && !pipeline.negated && pipeline.connector == Connector::Then {
            let status = execute_command(shell, &pipeline.commands[0], true);
            signals::child_exit(shell, status);
        }
        shell.status = 0;
        let status = execute_and_or(shell, list, first, last);
        signals::child_exit(shell, status);
    }
    jobs::started(shell, job, pid, launch.pgid);
    shell.status = 0;
}

pub fn execute(shell: &mut Shell, list: &[Pipeline]) -> i32 {
    let mut index = 0;
    while index < list.len() && !shell.unwinding() {
        let pipeline = &list[index];
        if pipeline.connector == Connector::Then {
            // An and-or list starts here; `&` after its last pipeline backgrounds it.
            let mut last = index;
            while last + 1 < list.len() && list[last + 1].connector != Connector::Then {
                last += 1;
            }
            if list[last].background {
                execute_background(shell, list, index, last);
                signals::check(shell);
                index = last + 1;
                continue;
            }
        }
        // `&&` and `||` have equal precedence and group left to right.
        if skipped(shell, pipeline) {
            signals::check(shell);
            index += 1;
            continue;
        }
        let _ = run_pipeline(shell, list, index);
        signals::check(shell);
        // A depth limit abandons the whole top-level command, then clears.
        if shell.aborting && shell.exec_depth == 0 {
            shell.aborting = false;
            shell.status = 1;
        }
        index += 1;
    }
    shell.status
}
