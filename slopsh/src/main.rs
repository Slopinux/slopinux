//! Slopsh, the Slopinux shell: an interactive command interpreter and script runner
//! implementing the Slopsh language (docs/SLOPSH.md).

#![no_std]
#![no_main]

extern crate alloc;

mod arith;
mod ast;
mod builtins;
mod command;
mod complete;
mod compound;
mod diag;
mod display;
mod editor;
mod editor_config;
mod eval;
mod exec;
#[cfg(slop_fault_injection)]
mod faults;
mod functions;
mod glob;
mod glyph;
mod highlight;
mod history;
mod input;
mod jobs;
mod options;
mod param;
mod parse;
mod pipeline;
mod process;
mod redirect;
mod script;
mod shell;
mod signals;
mod subst;
mod testcmd;
mod tilde;
mod trace;
mod utilities;
mod variables;
mod word;

use alloc::vec::Vec;

use sloplibc::env;
use sloplibc::fd::{self, O_CLOEXEC, O_RDONLY};
use sloplibc::termios;

use crate::diag::{emit, stdout};
use crate::input::Input;
use crate::process::{close_fd, move_fd};
use crate::shell::{Shell, FD_MAX};

sloplibc::entry!(main);

const USAGE: &[u8] = b"usage: slopsh [-+abCefhmnuvx] [-+o option] [-c command [name [arg ...]] |\n              [--] script [arg ...]]\n";

fn is_terminal(fd: fd::Fd) -> bool {
    termios::tcgetattr(fd).is_ok()
}

fn main() -> i32 {
    let args: Vec<&[u8]> = env::args().collect();
    let argc = args.len();
    let mut shell = Shell::new(args.first().copied().unwrap_or(b"slopsh"));
    let mut first_arg = 1;
    let mut command_mode = false;
    let mut end_options = false;
    // -m or +m given: applied with job control.
    let mut monitor: Option<bool> = None;

    // XCU: OPTIND is 1 when the shell starts (before options such as -a apply).
    if variables::set(&mut shell, b"OPTIND", b"1", false).is_err() {
        return 1;
    }
    if argc > 1 && args[1] == b"--help" {
        let _ = stdout(USAGE);
        return 0;
    }
    if argc > 1 && args[1] == b"--version" {
        return if stdout(b"Slopsh (language version 1)\n").is_err() { 1 } else { 0 };
    }
    // The `set` options, and -c, as invocation options (XCU sh).
    while first_arg < argc && matches!(args[first_arg].first(), Some(b'-' | b'+')) && args[first_arg].len() > 1 {
        if args[first_arg] == b"--" {
            first_arg += 1;
            end_options = true;
            break;
        }
        let arg = args[first_arg];
        let on = arg[0] == b'-';
        for (position, &letter) in arg.iter().enumerate().skip(1) {
            let mut status = 0;
            if letter == b'c' && on {
                command_mode = true;
            } else if letter == b'm' {
                monitor = Some(on);
            } else if letter == b'o' {
                let name = if first_arg + 1 < argc {
                    first_arg += 1;
                    Some(args[first_arg])
                } else {
                    None
                };
                match name {
                    Some(name) if position + 1 == arg.len() => {
                        if name == b"monitor" {
                            monitor = Some(on);
                        } else {
                            status = options::name(&mut shell, name, on);
                        }
                    }
                    _ => status = 2,
                }
                if status == 0 {
                    break;
                }
            } else {
                status = options::letter(&mut shell, letter, on);
            }
            if status != 0 {
                emit(USAGE);
                return 2;
            }
        }
        first_arg += 1;
    }
    let mut script: Option<&[u8]> = None;
    let mut input = Input::from_fd(0, b"stdin".to_vec(), true);
    if command_mode {
        if first_arg == argc {
            emit(USAGE);
            return 2;
        }
        input = Input::from_text(args[first_arg].to_vec(), b"-c".to_vec());
        first_arg += 1;
        if first_arg < argc {
            shell.name = args[first_arg].to_vec();
            first_arg += 1;
        }
    } else if first_arg < argc {
        let name = args[first_arg];
        first_arg += 1;
        if !end_options && name == b"-" {
            emit(USAGE);
            return 2;
        }
        script = Some(name);
    } else {
        shell.interactive = is_terminal(0) && is_terminal(2);
    }

    shell.pid = sloplibc::process::getpid();
    if signals::init(&mut shell).is_err() {
        return 1;
    }
    jobs::init(&mut shell);
    if let Some(on) = monitor {
        let _ = jobs::monitor(&mut shell, on);
    }
    if let Some(script) = script {
        let opened = fd::open(script, O_RDONLY | O_CLOEXEC, 0).and_then(|fd| move_fd(fd, FD_MAX + 1));
        match opened {
            Ok(fd) => input = Input::from_fd(fd, script.to_vec(), true),
            Err(error) => {
                say!(script, b": ", error);
                return 1;
            }
        }
        shell.name = script.to_vec();
    }
    if first_arg < argc {
        shell.positionals = args[first_arg..].iter().map(|arg| arg.to_vec()).collect();
    }
    let status = input::run(&mut input, &mut shell);
    let mut status = signals::exit(&mut shell, status);
    jobs::finish(&shell);
    if input.fd() != 0 {
        if let Err(error) = close_fd(input.fd()) {
            say!(input.label, b": close: ", error);
            if status == 0 {
                status = 1;
            }
        }
    }
    status
}
