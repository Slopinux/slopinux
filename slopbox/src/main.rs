//! slopbox: one binary for the Slopinux core utilities (Stage 4, D-021).
//!
//! Invoke as `slopbox CMD ...` or through a symlink named after CMD. Each command is
//! a function that takes its argument vector (the command name first) and returns
//! its exit status.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::vec::Vec;

use sloplibc::env;

mod common;
mod date;
mod disk;
mod dmesg;
mod find;
mod fileops;
mod grep;
mod guard;
mod ls;
mod meta;
mod printf;
mod proc;
mod ps;
mod sort;
mod system;
mod text;

use common::{basename, error, Line};

sloplibc::entry!(main);

/// A command's arguments: the command name, then its operands.
pub type Args<'a> = &'a [&'static [u8]];

struct Command {
    name: &'static [u8],
    run: fn(Args) -> i32,
    usage: &'static [u8],
}

const COMMANDS: &[Command] = &[
    Command { name: b"cat", run: text::cat, usage: b"FILE..." },
    Command { name: b"chmod", run: meta::chmod, usage: b"MODE FILE..." },
    Command { name: b"chown", run: meta::chown, usage: b"OWNER[:GROUP] FILE..." },
    Command { name: b"cp", run: fileops::cp, usage: b"[-p] SOURCE DEST" },
    Command { name: b"date", run: date::date, usage: b"[-u] [+FORMAT]" },
    Command { name: b"df", run: disk::df, usage: b"[-h] [PATH...]" },
    Command { name: b"dmesg", run: dmesg::dmesg, usage: b"[-c]" },
    Command { name: b"echo", run: text::echo, usage: b"[-n] [-e] [STRING...]" },
    Command { name: b"env", run: system::env, usage: b"" },
    Command {
        name: b"find",
        run: find::find,
        usage: b"[PATH...] [-name PATTERN] [-type f|d|l]",
    },
    Command {
        name: b"grep",
        run: grep::grep,
        usage: b"[-c] [-F] [-i] [-l] [-n] [-q] [-v] PATTERN [FILE...]",
    },
    Command { name: b"head", run: text::head, usage: b"[-n COUNT] [FILE...]" },
    Command { name: b"id", run: system::id, usage: b"" },
    Command { name: b"kill", run: ps::kill, usage: b"[-SIGNAL] PID..." },
    Command { name: b"ln", run: fileops::ln, usage: b"[-s] [-f] TARGET LINK" },
    Command { name: b"ls", run: ls::ls, usage: b"[-a] [-1] [-d] [-l] [PATH...]" },
    Command { name: b"mkdir", run: fileops::mkdir, usage: b"[-p] [-m MODE] DIR..." },
    Command {
        name: b"mount",
        run: disk::mount,
        usage: b"[-r] [-t TYPE] [-o OPTIONS] SOURCE TARGET",
    },
    Command { name: b"mv", run: fileops::mv, usage: b"SOURCE DEST" },
    Command { name: b"printf", run: printf::printf, usage: b"FORMAT [ARG...]" },
    Command { name: b"ps", run: ps::ps, usage: b"[-e]" },
    Command { name: b"pwd", run: fileops::pwd, usage: b"" },
    Command { name: b"readlink", run: fileops::readlink, usage: b"PATH" },
    Command { name: b"rm", run: fileops::rm, usage: b"[-f] [-r] PATH..." },
    Command { name: b"rmdir", run: fileops::rmdir, usage: b"DIR..." },
    Command { name: b"sort", run: sort::sort, usage: b"[-n] [-r] [-u] [FILE...]" },
    Command { name: b"stat", run: meta::stat, usage: b"PATH..." },
    Command { name: b"tail", run: text::tail, usage: b"[-n COUNT] [FILE...]" },
    Command { name: b"touch", run: meta::touch, usage: b"[-a] [-c] [-m] FILE..." },
    Command { name: b"umount", run: disk::umount, usage: b"[-f] [-l] TARGET..." },
    Command { name: b"uname", run: system::uname, usage: b"[-a] [-s] [-n] [-r] [-v] [-m]" },
    Command { name: b"wc", run: text::wc, usage: b"[-c] [-l] [-w] [FILE...]" },
    Command { name: b"whoami", run: system::whoami, usage: b"" },
];

/// `usage: slopbox COMMAND [ARG...]` and the command list.
fn overview() -> Vec<u8> {
    let mut line = Line::new().b(b"usage: slopbox COMMAND [ARG...]\ncommands:");
    for command in COMMANDS {
        line = line.b(b" ").b(command.name);
    }
    line.b(b"\n").0
}

fn run_command(command: &Command, args: Args) -> i32 {
    if args.len() == 2 && (args[1] == b"--help" || args[1] == b"-h") {
        let mut line = Line::new().b(b"usage: ").b(command.name);
        if !command.usage.is_empty() {
            line = line.b(b" ").b(command.usage);
        }
        let _ = common::out(&line.b(b"\n").0);
        return 0;
    }
    common::set_progname(command.name);
    (command.run)(args)
}

fn main() -> i32 {
    let args: Vec<&'static [u8]> = env::args().collect();
    let Some(&argv0) = args.first() else {
        error(&[b"missing argv"]);
        return 2;
    };
    let mut name = basename(argv0);
    let mut shift = 0;
    if name == b"slopbox" {
        if args.len() < 2 {
            let _ = sloplibc::io::stderr().write_all(&overview());
            return 2;
        }
        name = args[1];
        shift = 1;
    }
    if name == b"--help" || name == b"-h" {
        let _ = common::out(&overview());
        return 0;
    }
    for command in COMMANDS {
        if name == command.name {
            return run_command(command, &args[shift..]);
        }
    }
    error(&[b"unknown command '", name, b"'"]);
    2
}
