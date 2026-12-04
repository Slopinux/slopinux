//! Signals and traps (D-030). Slopsh installs no asynchronous handlers: a signal it
//! handles is blocked and read from a signalfd at safe points (after each pipeline,
//! at the prompt, inside `wait`). So trap actions run between commands, as POSIX
//! describes: a trap that arrives while a foreground command runs waits for it.
//!
//! Blocked, and read from the descriptor:
//!   - SIGCHLD whenever the descriptor exists, so `wait` cannot miss an exit;
//!   - every signal with a trap action;
//!   - in an interactive shell, SIGINT (cancels the prompt or the running command),
//!     and SIGQUIT, SIGTERM, SIGTSTP, SIGTTIN, SIGTTOU, which are ignored unless
//!     trapped.
//!
//! `trap '' SIG` sets SIG_IGN, which commands inherit. A forked child drops the
//! actions (ignored signals stay ignored) and gets the mask Slopsh started with back.

use alloc::rc::Rc;
use alloc::vec::Vec;

use sloplibc::fd::Fd;
use sloplibc::process::_exit;
use sloplibc::signal::{
    self, Disposition, SigSet, SFD_CLOEXEC, SFD_NONBLOCK, SIGCHLD, SIGINT, SIGKILL, SIGQUIT, SIGSTOP, SIGTERM, SIGTSTP,
    SIGTTIN, SIGTTOU, SIG_BLOCK, SIG_SETMASK,
};

use crate::process::{close_fd, move_fd};
use crate::shell::{Shell, FD_MAX};
use crate::variables::print_quoted;
use crate::{eval, jobs, out, parse, say};

/// 0 is EXIT; 1..31 are the standard signals.
const SIGNAL_COUNT: usize = 32;

const NAMES: [&str; SIGNAL_COUNT] = [
    "EXIT", "HUP", "INT", "QUIT", "ILL", "TRAP", "ABRT", "BUS", "FPE", "KILL", "USR1", "SEGV", "USR2", "PIPE", "ALRM",
    "TERM", "STKFLT", "CHLD", "CONT", "STOP", "TSTP", "TTIN", "TTOU", "URG", "XCPU", "XFSZ", "VTALRM", "PROF", "WINCH",
    "IO", "PWR", "SYS",
];

pub struct Signals {
    /// `None`: default; empty: ignored; else the action.
    actions: [Option<Vec<u8>>; SIGNAL_COUNT],
    /// Non-interactive: cannot be trapped or reset.
    ignored_on_entry: u64,
    /// Received and not yet handled.
    pending: u64,
    startup_mask: SigSet,
    interactive: bool,
    fd: Fd,
    in_trap: bool,
}

impl Signals {
    pub fn new() -> Signals {
        Signals {
            actions: core::array::from_fn(|_| None),
            ignored_on_entry: 0,
            pending: 0,
            startup_mask: SigSet::empty(),
            interactive: false,
            fd: -1,
            in_trap: false,
        }
    }

    fn trapped_set(&self) -> u64 {
        let mut set = 0;
        for (signum, action) in self.actions.iter().enumerate().skip(1) {
            if action.as_ref().is_some_and(|action| !action.is_empty()) {
                set |= bit(signum as i32);
            }
        }
        set
    }

    /// Applies the mask and keeps the descriptor in step with it.
    fn apply(&mut self, want_fd: bool) -> Result<(), ()> {
        let mut blocked = self.trapped_set() | if self.interactive { interactive_set() } else { 0 };
        if blocked != 0 || want_fd || self.fd >= 0 {
            blocked |= bit(SIGCHLD);
        }
        let mask = SigSet(self.startup_mask.0 | blocked);
        if let Err(error) = signal::sigprocmask(SIG_SETMASK, Some(&mask)) {
            say!(b"sigprocmask: ", error);
            return Err(());
        }
        if blocked == 0 {
            return Ok(());
        }
        let fd = match signal::signalfd(self.fd, &SigSet(blocked), SFD_NONBLOCK | SFD_CLOEXEC) {
            Ok(fd) => fd,
            Err(error) => {
                say!(b"signalfd: ", error);
                return Err(());
            }
        };
        if self.fd < 0 {
            match move_fd(fd, FD_MAX + 1) {
                Ok(fd) => self.fd = fd,
                Err(error) => {
                    say!(b"signalfd: ", error);
                    return Err(());
                }
            }
        }
        Ok(())
    }

    fn trap_pending(&self) -> i32 {
        let trapped = self.pending & self.trapped_set();
        (1..SIGNAL_COUNT as i32).find(|&signum| trapped & bit(signum) != 0).unwrap_or(0)
    }

    fn action(&self, signum: i32) -> Option<&Vec<u8>> {
        self.actions[signum as usize].as_ref()
    }
}

impl Default for Signals {
    fn default() -> Self {
        Signals::new()
    }
}

fn bit(signum: i32) -> u64 {
    1 << (signum - 1)
}

fn interactive_set() -> u64 {
    bit(SIGINT) | bit(SIGQUIT) | bit(SIGTERM) | bit(SIGTSTP) | bit(SIGTTIN) | bit(SIGTTOU)
}

pub fn init(shell: &mut Shell) -> Result<(), ()> {
    let signals = &mut shell.signals;
    signals.interactive = shell.interactive;
    match signal::sigprocmask(SIG_BLOCK, None) {
        Ok(mask) => signals.startup_mask = mask,
        Err(error) => {
            say!(b"sigprocmask: ", error);
            return Err(());
        }
    }
    for signum in 1..SIGNAL_COUNT as i32 {
        if signal::sigaction(signum, None) == Ok(Disposition::Ignore) {
            signals.ignored_on_entry |= bit(signum);
        }
    }
    // With SIGCHLD ignored the kernel reaps children itself and waitpid fails, so
    // the shell could report no exit status at all: restore the default (D-030).
    if signals.ignored_on_entry & bit(SIGCHLD) != 0 {
        if let Err(error) = signal::sigaction(SIGCHLD, Some(Disposition::Default)) {
            say!(b"sigaction: ", error);
            return Err(());
        }
        signals.ignored_on_entry &= !bit(SIGCHLD);
    }
    if signals.interactive {
        signals.ignored_on_entry = 0; // an interactive shell may trap them anyway
    }
    // A script creates the descriptor only when `trap` or `wait` needs it.
    let interactive = signals.interactive;
    signals.apply(interactive)
}

fn set_disposition(signum: i32, ignore: bool) {
    if signum != SIGKILL && signum != SIGSTOP {
        let _ = signal::sigaction(signum, Some(if ignore { Disposition::Ignore } else { Disposition::Default }));
    }
}

/// In a forked child: drops the actions and the descriptor, and restores the
/// startup mask.
pub fn child(shell: &mut Shell, ignore_interrupts: bool) {
    let signals = &mut shell.signals;
    for action in signals.actions.iter_mut() {
        if action.as_ref().is_some_and(|action| !action.is_empty()) {
            *action = None;
        }
    }
    if signals.fd >= 0 {
        let _ = close_fd(signals.fd);
    }
    signals.fd = -1;
    signals.pending = 0;
    signals.interactive = false;
    signals.in_trap = false;
    if ignore_interrupts {
        // Asynchronous lists without job control.
        set_disposition(SIGINT, true);
        set_disposition(SIGQUIT, true);
    }
    let _ = signal::sigprocmask(SIG_SETMASK, Some(&signals.startup_mask));
}

/// The mask a program starts with.
pub fn exec_mask(shell: &Shell) {
    let _ = signal::sigprocmask(SIG_SETMASK, Some(&shell.signals.startup_mask));
}

/// After an `exec` that failed.
pub fn resume(shell: &mut Shell) -> Result<(), ()> {
    shell.signals.apply(false)
}

/// The signal descriptor, created if needed; -1 if it cannot be.
pub fn fd(shell: &mut Shell) -> Fd {
    if shell.signals.fd < 0 && shell.signals.apply(true).is_err() {
        return -1;
    }
    shell.signals.fd
}

pub fn child_changed(received: u64) -> bool {
    received & bit(SIGCHLD) != 0
}

/// Reads every signal that arrived; returns the set.
pub fn read(shell: &mut Shell) -> u64 {
    let signals = &mut shell.signals;
    let mut received = 0;
    if signals.fd < 0 {
        return 0;
    }
    while let Ok(info) = signal::read_siginfo(signals.fd) {
        if (1..SIGNAL_COUNT as u32).contains(&info.ssi_signo) {
            received |= bit(info.ssi_signo as i32);
        }
    }
    let mut kept = received & signals.trapped_set();
    if signals.interactive && received & bit(SIGINT) != 0 && signals.action(SIGINT).is_none() {
        kept |= bit(SIGINT);
    }
    signals.pending |= kept;
    received
}

/// A Ctrl-C that cancels: consumed when true.
pub fn take_interrupt(shell: &mut Shell) -> bool {
    let signals = &mut shell.signals;
    // A trapped or ignored (`trap '' INT`) SIGINT does not cancel anything.
    if !signals.interactive || signals.pending & bit(SIGINT) == 0 || signals.action(SIGINT).is_some() {
        return false;
    }
    signals.pending &= !bit(SIGINT);
    true
}

/// Did `received` hold a trapped (not ignored) SIGINT? Ctrl-C then still cancels
/// the input being typed at the prompt, after the action runs.
pub fn cancels_input(shell: &Shell, received: u64) -> bool {
    received & bit(SIGINT) != 0 && shell.signals.action(SIGINT).is_some_and(|action| !action.is_empty())
}

/// Ends a forked child of the shell, running an EXIT trap the child itself set.
pub fn child_exit(shell: &mut Shell, status: i32) -> ! {
    let status = exit(shell, status);
    _exit(status)
}

pub fn trap_pending(shell: &Shell) -> i32 {
    shell.signals.trap_pending()
}

/// Runs `text` as commands; `$?` and the unwinding state are kept around it.
fn run_action(shell: &mut Shell, text: Vec<u8>) {
    let breaking = shell.breaking;
    let continuing = shell.continuing;
    let returning = shell.returning;
    let aborting = shell.aborting;
    let interrupted = shell.interrupted;
    let loop_depth = shell.loop_depth;
    let status = shell.status;
    shell.breaking = 0;
    shell.continuing = false;
    shell.returning = false;
    shell.aborting = false;
    shell.interrupted = false;
    shell.loop_depth = 0;
    shell.signals.in_trap = true;
    let source = Rc::new(text);
    match parse::parse(&source) {
        Ok(list) => {
            let outer = core::mem::replace(&mut shell.source, source);
            let _ = eval::execute(shell, &list);
            drop(list);
            shell.source = outer;
        }
        Err(error) => say!(b"trap: ", error.message),
    }
    shell.signals.in_trap = false;
    shell.breaking = breaking;
    shell.continuing = continuing;
    shell.returning = returning;
    shell.aborting = aborting;
    shell.interrupted |= interrupted;
    shell.loop_depth = loop_depth;
    if !shell.exiting {
        shell.status = status;
    }
}

pub fn run_traps(shell: &mut Shell) {
    if shell.signals.in_trap {
        return;
    }
    while !shell.exiting {
        let signum = shell.signals.trap_pending();
        if signum == 0 {
            break;
        }
        shell.signals.pending &= !bit(signum);
        // The action may replace itself with `trap`; run a private copy.
        let action = match shell.signals.action(signum) {
            Some(action) if !action.is_empty() => action.clone(),
            _ => continue,
        };
        let jobs_before = if signum == SIGCHLD { jobs::poll(shell) } else { 0 };
        run_action(shell, action);
        if signum == SIGCHLD {
            // Children of the action itself raise SIGCHLD again; acting on that would
            // run the action forever (PR #28 review). Discard it, but run the action
            // once more if a background job changed state meanwhile: the action's own
            // foreground commands are reaped by now, so only the shell's jobs can
            // still have one to report.
            let _ = read(shell);
            shell.signals.pending &= !bit(SIGCHLD);
            if jobs::poll(shell) != jobs_before {
                shell.signals.pending |= bit(SIGCHLD);
            }
        }
    }
}

/// Between commands: handles what arrived.
pub fn check(shell: &mut Shell) {
    if shell.signals.fd >= 0 {
        check_received(shell);
    }
}

/// Not inlined: [`check`] runs after every command, in frames that nest.
#[inline(never)]
fn check_received(shell: &mut Shell) {
    let _ = read(shell);
    if take_interrupt(shell) {
        shell.interrupted = true;
    }
    run_traps(shell);
}

/// Runs the EXIT trap, once; returns the status the shell exits with.
pub fn exit(shell: &mut Shell, status: i32) -> i32 {
    if shell.signals.in_trap {
        return status;
    }
    // Runs once, even if it calls `exit`.
    let Some(action) = shell.signals.actions[0].take() else {
        return status;
    };
    shell.status = status;
    shell.exiting = false;
    run_action(shell, action);
    if shell.exiting {
        shell.status
    } else {
        status
    }
}

pub fn name(signum: i32) -> &'static str {
    if (1..SIGNAL_COUNT as i32).contains(&signum) {
        NAMES[signum as usize]
    } else {
        "?"
    }
}

/// EXIT, 0, a name with or without SIG, or a number.
fn parse_condition(text: &[u8]) -> Option<usize> {
    if text.first().is_some_and(|c| c.is_ascii_digit()) {
        let mut value = 0;
        for &digit in text {
            if !digit.is_ascii_digit() || value >= SIGNAL_COUNT {
                return None;
            }
            value = value * 10 + usize::from(digit - b'0');
        }
        return if value < SIGNAL_COUNT { Some(value) } else { None };
    }
    let mut text = text;
    if text.starts_with(b"SIG") && text != b"SIGEXIT" {
        text = &text[3..];
    }
    NAMES.iter().position(|name| name.as_bytes() == text)
}

fn all_digits(text: &[u8]) -> bool {
    !text.is_empty() && text.iter().all(|c| c.is_ascii_digit())
}

fn list_traps(shell: &Shell) {
    for (signum, action) in shell.signals.actions.iter().enumerate() {
        if let Some(action) = action {
            let _ = out!(b"trap -- ");
            let _ = print_quoted(action);
            let _ = out!(b" ", NAMES[signum], b"\n");
        }
    }
}

/// Why a trap could not be set.
enum TrapError {
    CannotTrap,
}

fn set_trap(shell: &mut Shell, signum: usize, action: Option<&[u8]>) -> Result<(), TrapError> {
    let signum_i = signum as i32;
    if signum_i == SIGKILL || signum_i == SIGSTOP {
        return Err(TrapError::CannotTrap);
    }
    if signum != 0 && shell.signals.ignored_on_entry & bit(signum_i) != 0 {
        return Ok(()); // POSIX: silently left ignored
    }
    shell.signals.actions[signum] = action.map(|action| action.to_vec());
    // SIGCHLD keeps its default disposition: SIG_IGN would make the kernel reap
    // children, and the shell could no longer wait for them (PR #28 review).
    // `trap '' CHLD` is only recorded.
    if signum != 0 && signum_i != SIGCHLD {
        set_disposition(signum_i, action.is_some_and(|action| action.is_empty()));
    }
    Ok(())
}

/// ```text
/// trap                       list the traps
/// trap ACTION CONDITION...   set an action ("" ignores, "-" restores the default)
/// trap N CONDITION...        when the first operand is a number, reset them all
/// ```
pub fn trap(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let mut first = 1;
    if argv.get(1).is_some_and(|arg| arg == b"--") {
        first = 2;
    }
    if argv.len() <= first {
        list_traps(shell);
        return 0;
    }
    let mut action: Option<&[u8]> = Some(&argv[first]);
    let mut conditions = first + 1;
    if all_digits(&argv[first]) {
        action = Some(b"-");
        conditions = first;
    } else if argv.len() <= conditions {
        say!(b"usage: trap [ACTION CONDITION...]");
        return 2;
    }
    if action == Some(b"-") {
        action = None;
    }
    let mut status = 0;
    for condition in &argv[conditions..] {
        match parse_condition(condition) {
            None => {
                say!(b"trap: ", condition, b": invalid signal");
                status = 1;
            }
            Some(signum) => {
                if let Err(TrapError::CannotTrap) = set_trap(shell, signum, action) {
                    say!(b"trap: ", condition, b": cannot be trapped");
                    status = 1;
                }
            }
        }
    }
    if shell.signals.apply(false).is_err() {
        status = 1;
    }
    status
}
