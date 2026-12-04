//! The special builtins that change what the shell is running: `set` (options,
//! operands and the variable listing), `shift`, `eval`, `.` and `times` (XCU 2.15).

use alloc::boxed::Box;
use alloc::rc::Rc;
use alloc::vec::Vec;

use sloplibc::fd::{self, O_CLOEXEC, O_RDONLY};
use sloplibc::fs::R_OK;
use sloplibc::process::{self, CLOCK_TICKS};

use crate::builtins::operand;
use crate::diag::Byte;
use crate::input::{self, Input};
use crate::process::{close_fd, find_file, move_fd};
use crate::shell::{Shell, DEFAULT_PATH, DOT_DEPTH_MAX, EXEC_DEPTH_MAX, FD_MAX, OPT_VERBOSE, OPT_XTRACE};
use crate::{eval, options, out, parse, say, variables};

/// A syntax error in `eval` or `.` ends a non-interactive shell, as at top level.
pub fn syntax_error_status(shell: &mut Shell) -> i32 {
    if !shell.interactive {
        shell.exiting = true;
    }
    2
}

/// `set` lists the variables. `set [-+abCefhmnuvx] [-+o NAME]... [--] [ARG...]`
/// changes options, then, if ARG or `--` is given, the positional parameters.
/// `set -o` and `set +o` alone list the options; `set -` ends the options and
/// turns -v and -x off (XCU, obsolescent but required).
pub fn set(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    if argv.len() < 2 {
        return variables::list(shell);
    }
    let mut index = 1;
    let mut replace = false;
    while index < argv.len() && matches!(argv[index].first(), Some(b'-' | b'+')) {
        let arg = &argv[index];
        let on = arg[0] == b'-';
        if arg == b"--" {
            index += 1;
            replace = true;
            break;
        }
        if arg == b"-" {
            shell.options &= !(OPT_VERBOSE | OPT_XTRACE);
            index += 1;
            break;
        }
        if arg.len() == 1 {
            say!(b"usage: set [-+abCefhmnuvx] [-+o NAME] [--] [ARG ...]");
            return 2;
        }
        let mut letter = 1;
        while letter < arg.len() {
            if arg[letter] == b'o' {
                if index + 1 >= argv.len() {
                    if letter + 1 < arg.len() || index != 1 {
                        say!(b"set: -o needs an option name");
                        return 2;
                    }
                    return options::list(shell, !on);
                }
                if letter + 1 < arg.len() {
                    say!(b"set: -o must end a group of option letters");
                    return 2;
                }
                index += 1;
                let status = options::name(shell, &argv[index], on);
                if status != 0 {
                    return status;
                }
                break;
            }
            let status = options::letter(shell, arg[letter], on);
            if status != 0 {
                return status;
            }
            letter += 1;
        }
        index += 1;
    }
    if index >= argv.len() && !replace {
        return 0;
    }
    shell.positionals = argv[index..].to_vec();
    0
}

/// `shift [N]` drops the first N (default 1) positional parameters.
pub fn shift(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let count = operand(argv, 1, 0, 1000000000);
    if count < 0 {
        say!(b"usage: shift [0..]");
        return 2;
    }
    let count = count as usize;
    if count > shell.positionals.len() {
        say!(b"shift: ", count, b": there are only ", shell.positionals.len(), b" positional parameters");
        return 1;
    }
    shell.positionals.drain(..count);
    0
}

fn too_deep(shell: &mut Shell, name: &[u8]) -> i32 {
    say!(name, b": nested too deeply");
    shell.aborting = true;
    1
}

/// `eval ARG...` joins its arguments with spaces and runs the result as commands in
/// the current shell.
pub fn eval(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    if argv.len() < 2 {
        return 0;
    }
    if shell.exec_depth == EXEC_DEPTH_MAX {
        return too_deep(shell, b"eval");
    }
    let text = run_text(argv);
    let source = Rc::new(text);
    match parse::parse(&source) {
        Err(error) => {
            say!(b"eval: ", error.message);
            syntax_error_status(shell)
        }
        Ok(list) if list.is_empty() => 0,
        Ok(list) => {
            let outer = core::mem::replace(&mut shell.source, source);
            shell.exec_depth += 1;
            let status = eval::execute(shell, &list);
            shell.exec_depth -= 1;
            shell.source = outer;
            status
        }
    }
}

/// The arguments joined with spaces.
#[inline(never)]
fn run_text(argv: &[Vec<u8>]) -> Vec<u8> {
    let mut text = Vec::new();
    for (i, arg) in argv[1..].iter().enumerate() {
        if i > 0 {
            text.push(b' ');
        }
        text.extend_from_slice(arg);
    }
    text
}

/// `. FILE` reads and runs FILE in the current shell; a FILE without a slash is
/// searched for in PATH. `return` ends it.
#[inline(never)]
pub fn dot(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let mut operands = &argv[1..];
    if operands.first().is_some_and(|first| first == b"--") {
        operands = &operands[1..];
    }
    if operands.len() != 1 {
        say!(b"usage: . FILE");
        return 2;
    }
    if shell.dot_depth == DOT_DEPTH_MAX || shell.exec_depth == EXEC_DEPTH_MAX {
        return too_deep(shell, b".");
    }
    let path = variables::get(shell, b"PATH").unwrap_or_else(|| DEFAULT_PATH.to_vec());
    let Some(file) = find_file(&operands[0], &path, R_OK) else {
        say!(b".: ", operands[0], b": not found");
        return 1;
    };
    let fd = match fd::open(&file, O_RDONLY | O_CLOEXEC, 0).and_then(|fd| move_fd(fd, FD_MAX + 1)) {
        Ok(fd) => fd,
        Err(error) => {
            say!(b".: ", file, b": ", error);
            return 1;
        }
    };
    let mut input = Box::new(Input::from_fd(fd, file, false));
    shell.dot_depth += 1;
    shell.exec_depth += 1;
    let mut status = input::run(&mut input, shell);
    if !input.set_status {
        status = 0; // a file with no commands gives 0
    }
    shell.exec_depth -= 1;
    shell.dot_depth -= 1;
    shell.returning = false; // `return` ended this file only
    if let Err(error) = close_fd(fd) {
        say!(b".: ", input.label, b": close: ", error);
        if status == 0 {
            status = 1;
        }
    }
    status
}

fn print_time(ticks: i64, end: u8) -> Result<(), ()> {
    let minutes = ticks / (CLOCK_TICKS * 60);
    let rest = ticks % (CLOCK_TICKS * 60);
    let hundredths = rest % CLOCK_TICKS;
    // POSIX's "%dm%fs", exactly: ticks are hundredths of a second.
    let pad = if hundredths < 10 { "0" } else { "" };
    out!(minutes, b"m", rest / CLOCK_TICKS, b".", pad, hundredths, b"0000s", Byte(end))
}

/// `times` prints the user and system time of the shell, then of its children.
pub fn times(argv: &[Vec<u8>]) -> i32 {
    if argv.len() > 1 {
        say!(b"usage: times");
        return 2;
    }
    let tms = match process::times() {
        Ok((_, tms)) => tms,
        Err(error) => {
            say!(b"times: ", error);
            return 1;
        }
    };
    let printed = print_time(tms.tms_utime, b' ')
        .and_then(|()| print_time(tms.tms_stime, b'\n'))
        .and_then(|()| print_time(tms.tms_cutime, b' '))
        .and_then(|()| print_time(tms.tms_cstime, b'\n'));
    if printed.is_err() {
        1
    } else {
        0
    }
}
