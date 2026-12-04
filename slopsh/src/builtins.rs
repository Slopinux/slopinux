//! Special builtins (POSIX XCU 2.14) are found before functions; a redirection
//! error on one stops a non-interactive shell. `cd`, `local`, `true`, `false`,
//! `test` and `[` (D-029), `jobs`, `fg`, `bg` and `wait` (D-030), `command`
//! (D-034), and `read`, `umask` and `getopts` (D-039) are regular builtins, found
//! after functions. `exec` and `command` are run by eval.rs, which owns the
//! descriptors and prefix assignments they change.

use alloc::vec;
use alloc::vec::Vec;

use sloplibc::fs;

use crate::diag::flush_stdout;
use crate::shell::Shell;
use crate::variables::{self, VarError};
use crate::word::valid_name;
use crate::{functions, jobs, out, say, script, signals, testcmd, utilities};

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum BuiltinKind {
    None,
    Regular,
    Special,
}

const BUILTINS: [(&[u8], BuiltinKind); 29] = [
    (b":", BuiltinKind::Special),
    (b"break", BuiltinKind::Special),
    (b"continue", BuiltinKind::Special),
    (b"exit", BuiltinKind::Special),
    (b"export", BuiltinKind::Special),
    (b"return", BuiltinKind::Special),
    (b"unset", BuiltinKind::Special),
    (b"trap", BuiltinKind::Special),
    (b"readonly", BuiltinKind::Special),
    (b"exec", BuiltinKind::Special),
    (b"set", BuiltinKind::Special),
    (b"shift", BuiltinKind::Special),
    (b"eval", BuiltinKind::Special),
    (b".", BuiltinKind::Special),
    (b"times", BuiltinKind::Special),
    (b"command", BuiltinKind::Regular),
    (b"read", BuiltinKind::Regular),
    (b"umask", BuiltinKind::Regular),
    (b"getopts", BuiltinKind::Regular),
    (b"cd", BuiltinKind::Regular),
    (b"jobs", BuiltinKind::Regular),
    (b"fg", BuiltinKind::Regular),
    (b"bg", BuiltinKind::Regular),
    (b"wait", BuiltinKind::Regular),
    (b"local", BuiltinKind::Regular),
    (b"true", BuiltinKind::Regular),
    (b"false", BuiltinKind::Regular),
    (b"test", BuiltinKind::Regular),
    (b"[", BuiltinKind::Regular),
];

pub fn kind(name: &[u8]) -> BuiltinKind {
    BUILTINS.iter().find(|(builtin, _)| *builtin == name).map_or(BuiltinKind::None, |(_, kind)| *kind)
}

fn change_variable(shell: &mut Shell, arg: &[u8], exported: bool, unset: bool) -> i32 {
    let equals = if unset { None } else { arg.iter().position(|&c| c == b'=') };
    let name = &arg[..equals.unwrap_or(arg.len())];
    if !valid_name(name) {
        say!(name, b": invalid variable name");
        return 2;
    }
    let result = if unset {
        variables::unset(shell, name)
    } else {
        match equals {
            None => variables::export(shell, name),
            Some(equals) => variables::set(shell, name, &arg[equals + 1..], exported),
        }
    };
    match result {
        Ok(()) => 0,
        Err(VarError::Readonly) => 1,
        Err(VarError::Errno(error)) => {
            say!(name, b": ", error);
            1
        }
    }
}

/// `export` and `unset`.
fn change_variables(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let exported = argv[0] == b"export";
    if argv.len() < 2 {
        say!(b"usage: ", argv[0], b" NAME", if exported { "[=VALUE]" } else { "" }, b" ...");
        return 2;
    }
    for arg in &argv[1..] {
        let status = change_variable(shell, arg, exported, !exported);
        if status != 0 {
            return status;
        }
    }
    0
}

/// A decimal operand `argv[1]` in `minimum..=maximum`, `fallback` if absent; -1 if
/// invalid.
pub fn operand(argv: &[Vec<u8>], fallback: i64, minimum: i64, maximum: i64) -> i64 {
    let Some(text) = argv.get(1) else {
        return fallback;
    };
    if argv.len() > 2 || text.is_empty() {
        return -1;
    }
    let mut value: i64 = 0;
    for &digit in text {
        if !digit.is_ascii_digit() {
            return -1;
        }
        value = value * 10 + i64::from(digit - b'0');
        if value > maximum {
            return -1;
        }
    }
    if value < minimum {
        -1
    } else {
        value
    }
}

fn shell_exit(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let status = operand(argv, i64::from(shell.status), 0, 255);
    if status < 0 {
        say!(b"usage: exit [0..255]");
        if !shell.interactive {
            shell.exiting = true;
        }
        return 2;
    }
    shell.exiting = true;
    status as i32
}

fn shell_return(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    if shell.frames.is_empty() && shell.dot_depth == 0 {
        say!(b"return: not in a function or . file");
        return 1;
    }
    let mut status = operand(argv, i64::from(shell.status), 0, 255);
    if status < 0 {
        say!(b"usage: return [0..255]");
        status = 2;
    }
    shell.returning = true;
    status as i32
}

/// `break [n]` leaves n loops; `continue [n]` leaves n - 1 and continues the next.
fn loop_control(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let is_break = argv[0] == b"break";
    if shell.loop_depth == 0 {
        say!(argv[0], b": not in a loop");
        return 1;
    }
    let count = operand(argv, 1, 1, 1000000);
    if count < 0 {
        say!(b"usage: ", argv[0], b" [1..]");
        return 2;
    }
    let count = (count as u32).min(shell.loop_depth);
    shell.breaking = count - u32::from(!is_break);
    shell.continuing = !is_break;
    0
}

const PATH_BYTES: usize = 4096;

/// Physical directories: PWD is the result of getcwd after chdir.
#[inline(never)]
fn change_directory(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    if argv.len() > 2 {
        say!(b"usage: cd [DIRECTORY | -]");
        return 2;
    }
    let mut print = false;
    let target = match argv.get(1) {
        None => match variables::get(shell, b"HOME") {
            Some(home) if !home.is_empty() => home,
            _ => {
                say!(b"cd: HOME is not set");
                return 1;
            }
        },
        Some(arg) if arg == b"-" => match variables::get(shell, b"OLDPWD") {
            Some(old) if !old.is_empty() => {
                print = true;
                old
            }
            _ => {
                say!(b"cd: OLDPWD is not set");
                return 1;
            }
        },
        Some(arg) => arg.clone(),
    };
    let mut buffer = vec![0u8; PATH_BYTES];
    let previous = match variables::get(shell, b"PWD") {
        Some(pwd) if pwd.len() < PATH_BYTES => pwd,
        _ => fs::getcwd(&mut buffer).map(|cwd| cwd.to_vec()).unwrap_or_default(),
    };
    if let Err(error) = fs::chdir(&target) {
        say!(b"cd: ", target, b": ", error);
        return 1;
    }
    let current = match fs::getcwd(&mut buffer) {
        Ok(cwd) => cwd.to_vec(),
        Err(error) => {
            say!(b"cd: getcwd: ", error);
            return 1;
        }
    };
    let mut result = Ok(());
    if !previous.is_empty() {
        result = variables::set(shell, b"OLDPWD", &previous, false);
    }
    if result.is_ok() {
        result = variables::set(shell, b"PWD", &current, false);
    }
    match result {
        Ok(()) => {}
        Err(VarError::Readonly) => return 1,
        Err(VarError::Errno(error)) => {
            say!(b"cd: ", error);
            return 1;
        }
    }
    if print && out!(current, b"\n").is_err() {
        return 1;
    }
    0
}

/// Runs the builtin `argv[0]`: its status, or `None` if there is no such builtin.
/// Not inlined: function calls nest through its caller.
#[inline(never)]
pub fn run(shell: &mut Shell, argv: &[Vec<u8>]) -> Option<i32> {
    let mut status = match argv[0].as_slice() {
        b":" | b"true" => 0,
        b"false" => 1,
        b"exit" => shell_exit(shell, argv),
        b"export" | b"unset" => change_variables(shell, argv),
        b"return" => shell_return(shell, argv),
        b"break" | b"continue" => loop_control(shell, argv),
        b"cd" => change_directory(shell, argv),
        b"local" => functions::local(shell, argv),
        b"trap" => signals::trap(shell, argv),
        b"readonly" => variables::readonly(shell, argv),
        b"set" => script::set(shell, argv),
        b"shift" => script::shift(shell, argv),
        b"eval" => script::eval(shell, argv),
        b"." => script::dot(shell, argv),
        b"times" => script::times(argv),
        b"read" => utilities::read(shell, argv),
        b"umask" => utilities::umask(argv),
        b"getopts" => utilities::getopts(shell, argv),
        b"jobs" => jobs::jobs_builtin(shell, argv),
        b"fg" => jobs::fg(shell, argv),
        b"bg" => jobs::bg(shell, argv),
        b"wait" => jobs::wait_builtin(shell, argv),
        b"test" | b"[" => testcmd::test(argv),
        _ => return None,
    };
    // Builtins write to the buffered standard output; it is flushed before the
    // descriptors are restored.
    if !flush_stdout() && status == 0 {
        status = 1;
    }
    Some(status)
}
