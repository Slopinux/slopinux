//! Shell options (`set -e`, `set -o pipefail`, `slopsh -x script`; XCU 2.15 `set`,
//! D-036). The options are a bit set in the shell state: a forked subshell inherits
//! a copy.

use alloc::vec::Vec;

use crate::diag::Byte;
use crate::shell::*;
use crate::{jobs, out, say};

struct Option_ {
    /// 0: only a -o name.
    letter: u8,
    name: Option<&'static str>,
    bit: u32,
}

const OPTIONS: [Option_; 15] = [
    Option_ { letter: b'a', name: Some("allexport"), bit: OPT_ALLEXPORT },
    Option_ { letter: b'e', name: Some("errexit"), bit: OPT_ERREXIT },
    Option_ { letter: 0, name: Some("ignoreeof"), bit: OPT_IGNOREEOF },
    Option_ { letter: b'm', name: Some("monitor"), bit: OPT_MONITOR },
    Option_ { letter: b'C', name: Some("noclobber"), bit: OPT_NOCLOBBER },
    Option_ { letter: b'n', name: Some("noexec"), bit: OPT_NOEXEC },
    Option_ { letter: b'f', name: Some("noglob"), bit: OPT_NOGLOB },
    Option_ { letter: 0, name: Some("nolog"), bit: OPT_NOLOG },
    Option_ { letter: b'b', name: Some("notify"), bit: OPT_NOTIFY },
    Option_ { letter: b'u', name: Some("nounset"), bit: OPT_NOUNSET },
    Option_ { letter: 0, name: Some("pipefail"), bit: OPT_PIPEFAIL },
    Option_ { letter: b'v', name: Some("verbose"), bit: OPT_VERBOSE },
    Option_ { letter: 0, name: Some("vi"), bit: OPT_VI },
    Option_ { letter: b'x', name: Some("xtrace"), bit: OPT_XTRACE },
    Option_ { letter: b'h', name: None, bit: OPT_HASHALL },
];

/// The letters of `$-`, in this order.
const DASH_LETTERS: &[u8] = b"abCefhmnuvx";

/// 0, or 1 for an error, 2 for a usage error, after reporting.
fn apply(shell: &mut Shell, bit: u32, on: bool, spelling: &[u8]) -> i32 {
    if bit == OPT_VI && on {
        say!(spelling, b": vi editing is not implemented yet (Stage 5 #8)");
        return 2;
    }
    if bit == OPT_MONITOR {
        return if jobs::monitor(shell, on).is_err() { 1 } else { 0 };
    }
    if on {
        shell.options |= bit;
    } else {
        shell.options &= !bit;
    }
    0
}

/// `-x` or `+x`: 0, 1 or 2 as [`apply`].
pub fn letter(shell: &mut Shell, letter: u8, on: bool) -> i32 {
    let sign = if on { b'-' } else { b'+' };
    for option in &OPTIONS {
        if option.letter == letter && letter != 0 {
            return apply(shell, option.bit, on, &[sign, letter]);
        }
    }
    say!(Byte(sign), Byte(letter), b": unknown option");
    2
}

/// `-o NAME` or `+o NAME`.
pub fn name(shell: &mut Shell, name: &[u8], on: bool) -> i32 {
    for option in &OPTIONS {
        if option.name.is_some_and(|known| known.as_bytes() == name) {
            return apply(shell, option.bit, on, name);
        }
    }
    say!(name, b": unknown option name");
    2
}

/// `set -o` prints "name on|off"; `set +o` prints commands that restore them.
pub fn list(shell: &Shell, restorable: bool) -> i32 {
    for option in &OPTIONS {
        let Some(name) = option.name else {
            continue;
        };
        let on = shell.option(option.bit);
        let written = if restorable {
            out!(b"set ", Byte(if on { b'-' } else { b'+' }), b"o ", name, b"\n")
        } else {
            let mut padded = Vec::from(name.as_bytes());
            while padded.len() < 11 {
                padded.push(b' ');
            }
            out!(padded, b" ", if on { "on" } else { "off" }, b"\n")
        };
        if written.is_err() {
            return 1;
        }
    }
    0
}

/// `$-`: the letters of the options that are on, then `i` in an interactive shell.
pub fn dash(shell: &Shell) -> Vec<u8> {
    let mut letters = Vec::new();
    for &letter in DASH_LETTERS {
        for option in &OPTIONS {
            if option.letter == letter && shell.option(option.bit) {
                letters.push(letter);
            }
        }
    }
    if shell.interactive {
        letters.push(b'i');
    }
    letters
}
