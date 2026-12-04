//! Reading commands: a script, a `-c` string, the interactive prompt (D-025), or a
//! file read by `.`. Lines are collected until they form a complete command, which
//! is parsed and run before the next line is read.

use alloc::rc::Rc;
use alloc::vec;
use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd};
use sloplibc::poll::{self, PollFd, POLLIN};

use crate::diag::emit;
use crate::shell::{Shell, INPUT_MAX, LINE_MAX, OPT_IGNOREEOF, OPT_NOEXEC, OPT_NOTIFY, OPT_VERBOSE};
use crate::word::SyntaxError;
use crate::{err_raw, eval, jobs, parse, say, script, signals};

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

/// At an interactive prompt, waits for input or a signal. Trap actions run while
/// waiting; Ctrl-C (SIGINT) cancels the input.
pub fn await_input(shell: &mut Shell, prompt: Option<&[u8]>) -> Ready {
    let fd = signals::fd(shell);
    if fd < 0 {
        return Ready::Input;
    }
    loop {
        let mut events = [PollFd::new(0, POLLIN), PollFd::new(fd, POLLIN)];
        match poll::poll(&mut events, -1) {
            Err(Errno::EINTR) => continue,
            Err(_) => return Ready::Input, // let read report the problem
            Ok(_) => {}
        }
        if events[1].revents != 0 {
            let received = signals::read(shell);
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
            // `set -b`: report a finished job now, then show the prompt again.
            if shell.option(OPT_NOTIFY) && signals::child_changed(received) && jobs::notify(shell, Some(b"\n")) > 0 {
                if let Some(prompt) = prompt {
                    emit(prompt);
                }
            }
        }
        if events[0].revents != 0 {
            return Ready::Input;
        }
    }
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

enum Line {
    Ok,
    Eof,
    IoError(Errno),
    TooLong,
    Nul,
    Interrupted,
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
/// it. A syntax error discards the whole command.
pub fn run(input: &mut Input, shell: &mut Shell) -> i32 {
    let interactive = shell.interactive && input.top_level;
    let mut ignored_eofs = 0u32;
    let mut pending = SyntaxError { message: "", at: 0, incomplete: false };
    let mut text: Vec<u8> = Vec::new();
    let mut line: Vec<u8> = Vec::new();
    let mut first_line = 1;
    let mut shebang = false;
    let mut number = 0usize;

    while !shell.unwinding() {
        number += 1;
        let used = text.len();
        if interactive && used == 0 {
            let _ = jobs::notify(shell, None);
        }
        input.prompt = if used == 0 { b"slopsh$ " } else { b"> " };
        if interactive && fd::write_all(fd::STDERR, input.prompt).is_err() {
            return 1;
        }
        let result = read_line(input, shell, &mut line);
        if let Line::Interrupted = result {
            // Ctrl-C: drop the command being typed.
            emit(b"\n");
            text.clear();
            shell.status = 128 + 2;
            continue;
        }
        // `set -o ignoreeof`: Ctrl-D at the prompt does not leave the shell; ten in a
        // row do, so a terminal that went away cannot keep it spinning.
        if let Line::Eof = result {
            if interactive && used == 0 && shell.option(OPT_IGNOREEOF) {
                ignored_eofs += 1;
                if ignored_eofs < 10 {
                    emit(b"\nslopsh: use \"exit\" to leave the shell\n");
                    continue;
                }
            }
        } else {
            ignored_eofs = 0;
        }
        let message = match result {
            Line::Eof => {
                if used != 0 {
                    // The input ended inside a command.
                    report_at(input, first_line, &text, &pending);
                    shell.status = if input.top_level { 2 } else { script::syntax_error_status(shell) };
                    input.set_status = true;
                }
                break;
            }
            Line::IoError(error) => {
                say!(input.label, b": ", error);
                return 1;
            }
            Line::Interrupted => None,
            Line::TooLong => Some("line too long"),
            Line::Nul => Some("NUL byte in input"),
            Line::Ok => {
                if shell.option(OPT_VERBOSE) {
                    // `set -v`
                    err_raw!(line, b"\n");
                }
                if !interactive && (number == 1 || (number == 2 && shebang)) && !supported_version(&line) {
                    Some("unsupported Slopsh language version")
                } else if used + usize::from(used != 0) + line.len() > INPUT_MAX {
                    Some("command too long")
                } else {
                    None
                }
            }
        };
        if number == 1 {
            shebang = line.starts_with(b"#!");
        }

        match message {
            None => {
                if used == 0 {
                    first_line = number;
                } else {
                    text.push(b'\n');
                }
                text.extend_from_slice(&line);
                let source = Rc::new(text.clone());
                match parse::parse(&source) {
                    Ok(list) => {
                        text.clear();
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
                        continue;
                    }
                    Err(error) => report_at(input, first_line, &text, &error),
                }
            }
            Some(message) => report(input, number, 1, message),
        }
        text.clear();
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
