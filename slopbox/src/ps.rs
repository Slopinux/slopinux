//! Process commands: ps reads /proc, kill sends signals (Stage 4 #5).

use alloc::vec::Vec;

use sloplibc::process;

use crate::common::{error, open_dir, out, parse_uint, perror, usage, Line};
use crate::proc::{read_process, Outcome, Process};
use crate::Args;

pub fn ps(args: Args) -> i32 {
    for &arg in &args[1..] {
        if arg != b"-e" && arg != b"-A" && arg != b"-a" {
            return usage(b"[-e]");
        }
    }
    let mut directory = match open_dir(b"/proc") {
        Ok(directory) => directory,
        Err(e) => {
            perror(b"/proc", e);
            return 1;
        }
    };
    let mut result = 0;
    let mut processes: Vec<Process> = Vec::new();
    loop {
        let entry = match directory.next_entry() {
            Ok(Some(entry)) => entry,
            Ok(None) => break,
            Err(e) => {
                perror(b"/proc", e);
                result = 1;
                break;
            }
        };
        if !entry.name.first().is_some_and(|c| c.is_ascii_digit()) {
            continue;
        }
        let process = match read_process(entry.name) {
            Outcome::Read(process) => process,
            Outcome::Gone => continue,
            Outcome::Failed => {
                result = 1;
                continue;
            }
        };
        if processes.try_reserve(1).is_err() {
            error(&[b"out of memory"]);
            result = 1;
            break;
        }
        processes.push(process);
    }
    if let Err(e) = directory.close() {
        perror(b"/proc", e);
        result = 1;
    }
    // Insertion sort by PID, which keeps the reading order for equal PIDs and needs
    // no memory.
    for i in 1..processes.len() {
        let mut j = i;
        while j > 0 && processes[j - 1].pid > processes[j].pid {
            processes.swap(j - 1, j);
            j -= 1;
        }
    }
    if out(b"  PID  PPID STAT COMMAND\n").is_err() {
        error(&[b"write error"]);
        result = 1;
    }
    for process in &processes {
        let line = Line::new()
            .d(format_args!("{:5} {:5} ", process.pid, process.ppid))
            .b(&[process.state, b' '])
            .b(&process.command)
            .b(b"\n");
        if out(&line.0).is_err() {
            error(&[b"write error"]);
            result = 1;
            break;
        }
    }
    result
}

/// Signal names without `SIG`, in number order from 1.
const SIGNALS: [&[u8]; 31] = [
    b"HUP", b"INT", b"QUIT", b"ILL", b"TRAP", b"ABRT", b"BUS", b"FPE", b"KILL", b"USR1",
    b"SEGV", b"USR2", b"PIPE", b"ALRM", b"TERM", b"STKFLT", b"CHLD", b"CONT", b"STOP",
    b"TSTP", b"TTIN", b"TTOU", b"URG", b"XCPU", b"XFSZ", b"VTALRM", b"PROF", b"WINCH",
    b"IO", b"PWR", b"SYS",
];

/// A signal number (0 to 64) or a name with or without `SIG`, in any case.
fn parse_signal(text: &[u8]) -> Option<i32> {
    let first = *text.first()?;
    if first.is_ascii_digit() {
        return parse_uint(text).filter(|&n| n <= 64).map(|n| n as i32);
    }
    let name = if text.len() >= 3 && text[..3].eq_ignore_ascii_case(b"SIG") {
        &text[3..]
    } else {
        text
    };
    SIGNALS
        .iter()
        .position(|known| known.eq_ignore_ascii_case(name))
        .map(|index| index as i32 + 1)
}

pub fn kill(args: Args) -> i32 {
    const USAGE: &[u8] = b"[-SIGNAL] PID...";
    if args.len() < 2 {
        return usage(USAGE);
    }
    if args[1] == b"-l" {
        if args.len() != 2 {
            return usage(USAGE);
        }
        let mut line = Line::new();
        for (i, name) in SIGNALS.iter().enumerate() {
            line = line.b(if i == 0 { b"" } else { b" " }).b(name);
        }
        if out(&line.b(b"\n").0).is_err() {
            error(&[b"write error"]);
            return 1;
        }
        return 0;
    }
    let mut signal = 15;
    let mut first = 1;
    if args[1] == b"-s" {
        match args.get(2).and_then(|text| parse_signal(text)) {
            Some(number) if args.len() >= 4 => signal = number,
            _ => return usage(USAGE),
        }
        first = 3;
    } else if args[1].len() > 1 && args[1][0] == b'-' {
        if args[1] != b"--" {
            match parse_signal(&args[1][1..]) {
                Some(number) => signal = number,
                None => return usage(USAGE),
            }
        }
        first = 2;
    }
    if first >= args.len() {
        return usage(USAGE);
    }
    let mut result = 0;
    for &text in &args[first..] {
        let Some(pid) = parse_uint(text).and_then(|pid| i32::try_from(pid).ok()) else {
            error(&[b"invalid pid '", text, b"'"]);
            return 2;
        };
        if let Err(e) = process::kill(pid, signal) {
            perror(text, e);
            result = 1;
        }
    }
    result
}
