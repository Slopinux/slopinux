//! Reading commands: a script, a `-c` string, the interactive prompt (D-025), or a
//! file read by `.`. Lines are collected until they form a complete command, which
//! is parsed and run before the next line is read.

use alloc::boxed::Box;
use alloc::rc::Rc;
use alloc::vec;
use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd};
use sloplibc::poll::{self, PollFd, POLLIN};
use sloplibc::{process, termios};

use crate::diag::emit;
use crate::editor::Editor;
use crate::shell::{Shell, INPUT_MAX, LINE_MAX, OPT_IGNOREEOF, OPT_NOEXEC, OPT_NOTIFY, OPT_VERBOSE};
use crate::word::SyntaxError;
use crate::{err_raw, eval, jobs, parse, say, script, signals, variables};

/// Where commands come from.
pub struct Input {
    /// `-c` text and how much of it was read, or `None` to read `fd`.
    text: Option<(Vec<u8>, usize)>,
    /// For diagnostics.
    pub label: Vec<u8>,
    fd: Fd,
    /// The shell's own input: prompts, Ctrl-C.
    top_level: bool,
    /// The prompt being shown, for `set -b` reports.
    prompt: &'static [u8],
    /// A command ran or an error set `$?`.
    pub set_status: bool,
    buffer: Vec<u8>,
    position: usize,
    length: usize,
}

impl Input {
    pub fn from_text(text: Vec<u8>, label: Vec<u8>) -> Input {
        let mut input = Input::from_fd(0, label, true);
        input.text = Some((text, 0));
        input
    }

    pub fn from_fd(fd: Fd, label: Vec<u8>, top_level: bool) -> Input {
        Input {
            text: None,
            label,
            fd,
            top_level,
            prompt: b"",
            set_status: false,
            buffer: Vec::new(),
            position: 0,
            length: 0,
        }
    }

    pub fn fd(&self) -> Fd {
        self.fd
    }
}

/// What waiting at the prompt ended with.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Ready {
    /// Input is ready.
    Input,
    /// A trap action ran `exit`.
    Exit,
    /// Ctrl-C.
    Interrupted,
}

/// What the prompt's wait saw first.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Poll {
    /// Input is ready (or `read` should report a problem).
    Input,
    /// The signal descriptor is readable.
    Signal,
}

/// Waits at an interactive prompt until input or a signal arrives.
pub fn poll_prompt(shell: &mut Shell) -> Poll {
    let fd = signals::fd(shell);
    if fd < 0 {
        return Poll::Input;
    }
    loop {
        let mut events = [PollFd::new(0, POLLIN), PollFd::new(fd, POLLIN)];
        match poll::poll(&mut events, -1) {
            Err(Errno::EINTR) => continue,
            Err(_) => return Poll::Input, // let read report the problem
            Ok(_) => {}
        }
        if events[1].revents != 0 {
            return Poll::Signal;
        }
        if events[0].revents != 0 {
            return Poll::Input;
        }
    }
}

/// Handles the signals `received` at a prompt: trap actions run; Ctrl-C (SIGINT)
/// cancels the input.
pub fn prompt_signal(shell: &mut Shell, received: u64) -> Ready {
    if signals::take_interrupt(shell) {
        return Ready::Interrupted;
    }
    signals::run_traps(shell);
    if shell.exiting {
        return Ready::Exit;
    }
    if signals::cancels_input(shell, received) {
        return Ready::Interrupted;
    }
    Ready::Input
}

/// At an interactive prompt, waits for input or a signal. Trap actions run while
/// waiting; Ctrl-C (SIGINT) cancels the input.
pub fn await_input(shell: &mut Shell, prompt: Option<&[u8]>) -> Ready {
    while poll_prompt(shell) == Poll::Signal {
        let received = signals::read(shell);
        let ready = prompt_signal(shell, received);
        if ready != Ready::Input {
            return ready;
        }
        // `set -b`: report a finished job now, then show the prompt again.
        if shell.option(OPT_NOTIFY) && signals::child_changed(received) && jobs::notify(shell, Some(b"\n")) > 0 {
            if let Some(prompt) = prompt {
                emit(prompt);
            }
        }
    }
    Ready::Input
}

/// One byte of input.
enum Got {
    Byte(u8),
    End,
    Error(Errno),
    Interrupted,
}

/// When commands come from fd 0, there is no read-ahead: children share fd 0.
fn input_byte(input: &mut Input, shell: &mut Shell) -> Got {
    if let Some((text, position)) = input.text.as_mut() {
        return match text.get(*position) {
            Some(&byte) if byte != 0 => {
                *position += 1;
                Got::Byte(byte)
            }
            _ => Got::End,
        };
    }
    if input.fd == 0 {
        if input.top_level && shell.interactive {
            let prompt = input.prompt;
            match await_input(shell, Some(prompt)) {
                Ready::Input => {}
                Ready::Exit => return Got::End,
                Ready::Interrupted => return Got::Interrupted,
            }
        }
        let mut byte = [0u8; 1];
        return loop {
            match fd::read(0, &mut byte) {
                Err(Errno::EINTR) => continue,
                Err(error) => break Got::Error(error),
                Ok(0) => break Got::End,
                Ok(_) => break Got::Byte(byte[0]),
            }
        };
    }
    if input.position == input.length {
        if input.buffer.is_empty() {
            input.buffer = vec![0u8; 4096];
        }
        let count = loop {
            match fd::read(input.fd, &mut input.buffer) {
                Err(Errno::EINTR) => continue,
                other => break other,
            }
        };
        match count {
            Err(error) => return Got::Error(error),
            Ok(0) => return Got::End,
            Ok(count) => {
                input.position = 0;
                input.length = count;
            }
        }
    }
    let byte = input.buffer[input.position];
    input.position += 1;
    Got::Byte(byte)
}

/// What reading one physical line, or one submission of the editor, gave.
pub enum Line {
    Ok,
    Eof,
    IoError(Errno),
    TooLong,
    Nul,
    Interrupted,
    /// The terminal cannot be put into editing mode.
    NoEditor(Errno),
}

fn read_line(input: &mut Input, shell: &mut Shell, line: &mut Vec<u8>) -> Line {
    let mut invalid: Option<Line> = None;
    line.clear();
    loop {
        let byte = match input_byte(input, shell) {
            Got::Interrupted => return Line::Interrupted,
            Got::Error(error) => return Line::IoError(error),
            Got::End if line.is_empty() && invalid.is_none() => return Line::Eof,
            Got::End => break,
            Got::Byte(b'\n') => break,
            Got::Byte(byte) => byte,
        };
        if invalid.is_some() {
            continue;
        }
        if byte == 0 {
            invalid = Some(Line::Nul);
        } else if line.len() == LINE_MAX {
            invalid = Some(Line::TooLong);
        } else {
            line.push(byte);
        }
    }
    invalid.unwrap_or(Line::Ok)
}

fn skip_blanks(text: &[u8], mut i: usize) -> usize {
    while matches!(text.get(i), Some(b' ' | b'\t')) {
        i += 1;
    }
    i
}

fn supported_version(line: &[u8]) -> bool {
    const MARKER: &[u8] = b"slopsh-version";
    let at = |i: usize| line.get(i).copied().unwrap_or(0);
    if at(0) != b'#' {
        return true;
    }
    let mut version = skip_blanks(line, 1);
    for &expected in MARKER {
        if at(version).to_ascii_lowercase() != expected {
            return true;
        }
        version += 1;
    }
    if !matches!(at(version), b':' | b' ' | b'\t' | 0) {
        return true; // a different comment word
    }
    version = skip_blanks(line, version);
    if at(version) == b':' {
        version = skip_blanks(line, version + 1);
    }
    at(version) == b'1' && at(skip_blanks(line, version + 1)) == 0
}

fn report(input: &Input, line: usize, column: usize, message: &str) {
    err_raw!(b"slopsh: ", input.label, b":", line, b":", column, b": ", message, b"\n");
}

/// Reports a syntax error at its physical line and byte column.
fn report_at(input: &Input, first_line: usize, text: &[u8], error: &SyntaxError) {
    let mut line = first_line;
    let mut line_start = 0;
    for (i, &c) in text.iter().enumerate().take(error.at) {
        if c == b'\n' {
            line += 1;
            line_start = i + 1;
        }
    }
    report(input, line, error.at.saturating_sub(line_start) + 1, error.message);
}

/// Reads physical lines until they form a complete command, then parses and runs
/// it. A syntax error discards the whole command. An interactive shell on a
/// foreground controlling terminal with an ANSI-capable `TERM` edits the command
/// with the line editor (D-040).
pub fn run(input: &mut Input, shell: &mut Shell) -> i32 {
    let mut editor = if shell.interactive && input.top_level { new_editor(shell) } else { None };
    run_input(input, shell, editor.as_deref_mut())
}

#[inline(never)]
fn new_editor(shell: &Shell) -> Option<Box<Editor>> {
    let term = variables::get(shell, b"TERM")?;
    if term.is_empty() || term == b"dumb" || termios::tcgetpgrp(0) != Ok(process::getpgrp()) {
        return None;
    }
    Some(Box::new(Editor::new(shell)))
}

fn run_input(input: &mut Input, shell: &mut Shell, mut edit: Option<&mut Editor>) -> i32 {
    let interactive = shell.interactive && input.top_level;
    let mut ignored_eofs = 0u32;
    let mut pending = SyntaxError { message: "", at: 0, incomplete: false };
    // The command collected so far without the editor.
    let mut text: Vec<u8> = Vec::new();
    let mut line: Vec<u8> = Vec::new();
    let mut used = 0usize;
    let mut first_line = 1;
    let mut shebang = false;
    let mut number = 0usize;

    while !shell.unwinding() {
        number += 1;
        if interactive && used == 0 {
            let _ = jobs::notify(shell, None);
        }
        input.prompt = if used == 0 { b"slopsh$ " } else { b"> " };
        let mut result = None;
        if let Some(editor) = edit.as_deref_mut() {
            result = match editor.read(shell, input.prompt) {
                // A terminal that cannot edit at a new command: read lines from now on.
                Line::NoEditor(_) if used == 0 => None,
                Line::NoEditor(error) => Some(Line::IoError(error)),
                other => Some(other),
            };
            if result.is_none() {
                edit = None;
            }
        }
        let result = match result {
            Some(result) => result,
            None => {
                if interactive && fd::write_all(fd::STDERR, input.prompt).is_err() {
                    return 1;
                }
                read_line(input, shell, &mut line)
            }
        };
        if let Line::Interrupted = result {
            // Ctrl-C: drop the command being typed.
            emit(b"\n");
            if let Some(editor) = edit.as_deref_mut() {
                editor.reset();
            }
            text.clear();
            used = 0;
            shell.status = 128 + 2;
            continue;
        }
        // `set -o ignoreeof`: Ctrl-D at the prompt does not leave the shell; ten in a
        // row do, so a terminal that went away cannot keep it spinning.
        if let Line::Eof = result {
            if interactive && !shell.exiting && used == 0 && shell.option(OPT_IGNOREEOF) {
                ignored_eofs += 1;
                if ignored_eofs < 10 {
                    if let Some(editor) = edit.as_deref_mut() {
                        editor.reset();
                    }
                    emit(b"\nslopsh: use \"exit\" to leave the shell\n");
                    continue;
                }
            }
        } else {
            ignored_eofs = 0;
        }
        match result {
            Line::Eof => {
                if used != 0 && !shell.exiting {
                    // The input ended inside a command.
                    match edit.as_deref() {
                        Some(editor) => {
                            pending.at = pending.at.min(editor.text.len());
                            report_at(input, first_line, &editor.text, &pending);
                        }
                        None => report_at(input, first_line, &text, &pending),
                    }
                    shell.status = if input.top_level { 2 } else { script::syntax_error_status(shell) };
                    input.set_status = true;
                }
                break;
            }
            Line::IoError(error) | Line::NoEditor(error) => {
                say!(input.label, b": ", error);
                return 1;
            }
            _ => {}
        }

        if let Some(editor) = edit.as_deref() {
            if used == 0 {
                first_line = number;
            }
            number = first_line + editor.text.iter().filter(|&&c| c == b'\n').count();
        } else if matches!(result, Line::Ok) && shell.option(OPT_VERBOSE) {
            // `set -v`
            err_raw!(line, b"\n");
        }
        let message = match result {
            Line::TooLong => Some("line too long"),
            Line::Nul => Some("NUL byte in input"),
            _ if !interactive && (number == 1 || (number == 2 && shebang)) && !supported_version(&line) => {
                Some("unsupported Slopsh language version")
            }
            _ if edit.is_none() && used + usize::from(used != 0) + line.len() > INPUT_MAX => Some("command too long"),
            _ => None,
        };
        if edit.is_none() && number == 1 {
            shebang = line.starts_with(b"#!");
        }

        match message {
            None => {
                let source = match edit.as_deref() {
                    Some(editor) => {
                        used = editor.text.len();
                        Rc::new(editor.text.clone())
                    }
                    None => {
                        if used == 0 {
                            first_line = number;
                        } else {
                            text.push(b'\n');
                        }
                        text.extend_from_slice(&line);
                        used = text.len();
                        Rc::new(text.clone())
                    }
                };
                match parse::parse(&source) {
                    Ok(list) => {
                        if let Some(editor) = edit.as_deref_mut() {
                            if shell.option(OPT_VERBOSE) {
                                err_raw!(editor.text, b"\n");
                            }
                            if !list.is_empty() {
                                editor.history.add(shell, &editor.text);
                            }
                            editor.reset();
                        }
                        text.clear();
                        used = 0;
                        let outer = core::mem::replace(&mut shell.source, source);
                        if !list.is_empty() {
                            // A comment or blank line runs nothing.
                            input.set_status = true;
                        }
                        // `set -n` checks syntax only; an interactive shell ignores it.
                        if interactive || !shell.option(OPT_NOEXEC) {
                            let _ = eval::execute(shell, &list);
                        }
                        drop(list);
                        shell.source = outer;
                        if input.top_level && shell.interrupted {
                            shell.interrupted = false;
                            shell.status = 128 + 2;
                        }
                        continue;
                    }
                    Err(error) if error.incomplete => {
                        pending = error;
                        if edit.as_deref_mut().is_none_or(|editor| editor.continue_line().is_ok()) {
                            continue;
                        }
                        report(input, number, 1, "command too long");
                    }
                    Err(error) => {
                        if let Some(editor) = edit.as_deref_mut() {
                            if shell.option(OPT_VERBOSE) {
                                err_raw!(editor.text, b"\n");
                            }
                            editor.history.add(shell, &editor.text);
                        }
                        report_at(input, first_line, &source, &error);
                    }
                }
            }
            Some(message) => report(input, number, 1, message),
        }
        if let Some(editor) = edit.as_deref_mut() {
            editor.reset();
        }
        text.clear();
        used = 0;
        shell.status = 2;
        input.set_status = true;
        if !interactive {
            if !input.top_level {
                shell.status = script::syntax_error_status(shell);
            }
            break;
        }
    }
    shell.status
}
