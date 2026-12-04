//! The XCU utilities Slopsh runs as regular builtins because they change the shell
//! itself (D-039): `read` sets variables, `umask` the file-mode mask, `getopts`
//! OPTIND and OPTARG.

use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd;
use sloplibc::fs;

use crate::diag::Byte;
use crate::input::{await_input, Ready};
use crate::shell::{decimal, Shell};
use crate::variables::{self, VarError};
use crate::word::valid_name;
use crate::{out, say};

/// The longest line `read` accepts.
const READ_MAX: usize = 1 << 20;

/// Assigns one variable; 0, or 2 after reporting (XCU: >1 is an error).
fn assign(shell: &mut Shell, name: &[u8], value: &[u8]) -> i32 {
    match variables::set(shell, name, value, false) {
        Ok(()) => 0,
        Err(VarError::Readonly) => 2,
        Err(VarError::Errno(error)) => {
            say!(name, b": ", error);
            2
        }
    }
}

/// One byte read from fd 0.
enum Got {
    Byte(u8),
    End,
    Error(Errno),
    Interrupted,
}

/// Byte by byte, so a later command still sees the rest of the input.
fn read_byte(shell: &mut Shell) -> Got {
    if shell.interactive {
        match await_input(shell, None) {
            Ready::Input => {}
            Ready::Exit => return Got::End,
            Ready::Interrupted => return Got::Interrupted,
        }
    }
    let mut byte = [0u8; 1];
    loop {
        match fd::read(0, &mut byte) {
            Err(Errno::EINTR) => continue,
            Err(error) => return Got::Error(error),
            Ok(0) => return Got::End,
            Ok(_) => return Got::Byte(byte[0]),
        }
    }
}

const READ_USAGE: &[u8] = b"usage: read [-r] [-d DELIM] NAME ...";

/// The options of `read`: (raw, delimiter, index of the first NAME), or `None`
/// for a usage error.
fn read_options(argv: &[Vec<u8>]) -> Option<(bool, u8, usize)> {
    let mut raw = false;
    let mut delimiter = b'\n';
    let mut index = 1;
    while index < argv.len() && argv[index].first() == Some(&b'-') && argv[index].len() > 1 {
        let arg = &argv[index];
        if arg == b"--" {
            index += 1;
            break;
        }
        let mut option = 1;
        while option < arg.len() {
            match arg[option] {
                b'r' => raw = true,
                b'd' => {
                    let value: &[u8] = if option + 1 < arg.len() {
                        &arg[option + 1..]
                    } else {
                        index += 1;
                        argv.get(index)?
                    };
                    if value.len() > 1 {
                        return None;
                    }
                    delimiter = value.first().copied().unwrap_or(0);
                    break;
                }
                _ => return None,
            }
            option += 1;
        }
        index += 1;
    }
    if index >= argv.len() {
        return None;
    }
    Some((raw, delimiter, index))
}

/// `read [-r] [-d DELIM] NAME...` reads one line (up to DELIM, a newline by
/// default; `-d ''` is NUL). Without -r a backslash protects the next byte and a
/// backslash-newline continues the line. The line is split at unprotected blanks
/// (space, tab, newline; Slopsh has no IFS, D-027): each NAME but the last gets one
/// field, the last gets the rest of the line without its trailing blanks, and NAMEs
/// left over are set empty. Status 0, 1 at end of file (the partial line is still
/// assigned), 2 on an error.
pub fn read(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let Some((raw, delimiter, first)) = read_options(argv) else {
        say!(READ_USAGE);
        return 2;
    };
    for name in &argv[first..] {
        if !valid_name(name) {
            say!(name, b": invalid variable name");
            return 2;
        }
    }
    // Each byte with whether a backslash protected it.
    let mut text: Vec<u8> = Vec::new();
    let mut escaped: Vec<bool> = Vec::new();
    let mut status = 0;
    loop {
        let mut c = match read_byte(shell) {
            Got::Interrupted => {
                // Ctrl-C at the prompt: cancel the command line.
                shell.interrupted = true;
                return 128 + 2;
            }
            Got::Error(error) => {
                say!(b"read: ", error);
                return 2;
            }
            Got::End => {
                status = 1;
                break;
            }
            Got::Byte(c) => c,
        };
        if c == delimiter {
            break;
        }
        if c == 0 {
            continue; // NUL cannot be in a variable
        }
        let mut protected = false;
        if c == b'\\' && !raw {
            c = match read_byte(shell) {
                // The same for both reads (PR #36 review).
                Got::Interrupted => {
                    shell.interrupted = true;
                    return 128 + 2;
                }
                Got::Error(_) => return 2,
                Got::End => {
                    status = 1;
                    break;
                }
                Got::Byte(c) => c,
            };
            // As outside an escape (PR #36 review): backslash-newline continues the
            // line whatever the delimiter, and NUL cannot be in a variable.
            if c == b'\n' || c == 0 {
                continue;
            }
            protected = true;
        }
        // One byte stays spare, as a C string's terminator would.
        if text.len() + 1 >= READ_MAX {
            say!(b"read: line too long");
            return 2;
        }
        text.push(c);
        escaped.push(protected);
    }

    let blank = |i: usize| !escaped[i] && matches!(text[i], b' ' | b'\t' | b'\n');
    let mut i = 0;
    let names = &argv[first..];
    for (n, name) in names.iter().enumerate() {
        while i < text.len() && blank(i) {
            i += 1;
        }
        let start = i;
        let end = if n + 1 == names.len() {
            let mut last = text.len();
            while last > start && blank(last - 1) {
                last -= 1;
            }
            last
        } else {
            while i < text.len() && !blank(i) {
                i += 1;
            }
            i
        };
        let result = assign(shell, name, &text[start..end]);
        if result != 0 {
            status = result;
            break;
        }
    }
    status
}

fn print_symbolic(allowed: u32) -> Result<(), ()> {
    let names = b"ugo";
    let mut text = Vec::new();
    for who in 0..3 {
        let bits = allowed >> (6 - 3 * who);
        if who > 0 {
            text.push(b',');
        }
        text.push(names[who as usize]);
        text.push(b'=');
        if bits & 4 != 0 {
            text.push(b'r');
        }
        if bits & 2 != 0 {
            text.push(b'w');
        }
        if bits & 1 != 0 {
            text.push(b'x');
        }
    }
    text.push(b'\n');
    crate::diag::stdout(&text)
}

/// A permission class of `allowed` copied to all three classes (g=u).
fn copied(allowed: u32, from: u8) -> u32 {
    let shift = match from {
        b'u' => 6,
        b'g' => 3,
        _ => 0,
    };
    let bits = (allowed >> shift) & 7;
    bits << 6 | bits << 3 | bits
}

/// A symbolic mode (as for chmod) applied to the allowed bits, the complement of
/// the mask; `None` if `text` is not one.
fn symbolic(text: &[u8], mut allowed: u32) -> Option<u32> {
    let mut p = 0;
    let at = |p: usize| text.get(p).copied().unwrap_or(0);
    loop {
        let mut who = 0;
        while matches!(at(p), b'u' | b'g' | b'o' | b'a') {
            who |= match at(p) {
                b'u' => 0o700,
                b'g' => 0o070,
                b'o' => 0o007,
                _ => 0o777,
            };
            p += 1;
        }
        if who == 0 {
            who = 0o777;
        }
        if !matches!(at(p), b'+' | b'-' | b'=') {
            return None;
        }
        while matches!(at(p), b'+' | b'-' | b'=') {
            let op = at(p);
            p += 1;
            let mut bits = 0;
            if matches!(at(p), b'u' | b'g' | b'o') {
                bits = copied(allowed, at(p));
                p += 1;
            } else {
                while matches!(at(p), b'r' | b'w' | b'x' | b'X' | b's' | b't') {
                    bits |= match at(p) {
                        b'r' => 0o444,
                        b'w' => 0o222,
                        b'x' | b'X' => 0o111,
                        _ => 0, // s, t: no mask bits
                    };
                    p += 1;
                }
            }
            bits &= who;
            match op {
                b'+' => allowed |= bits,
                b'-' => allowed &= !bits,
                _ => allowed = (allowed & !who) | bits,
            }
        }
        if at(p) == b',' {
            p += 1;
            if at(p) != 0 {
                continue;
            }
        }
        break;
    }
    if at(p) == 0 {
        Some(allowed)
    } else {
        None
    }
}

/// The mask in octal, at least four digits ("%04o").
fn octal_mask(mask: u32) -> Vec<u8> {
    let mut digits = Vec::new();
    let mut rest = mask;
    while rest != 0 || digits.len() < 4 {
        digits.push(b'0' + (rest & 7) as u8);
        rest >>= 3;
    }
    digits.reverse();
    digits
}

/// `umask [-S] [MASK]`: prints the mask (octal, or symbolic with -S) or sets it
/// from an octal number or a symbolic mode.
pub fn umask(argv: &[Vec<u8>]) -> i32 {
    let mut operands = &argv[1..];
    let mut symbolic_output = false;
    if operands.first().is_some_and(|arg| arg == b"-S") {
        symbolic_output = true;
        operands = &operands[1..];
    } else if operands.first().is_some_and(|arg| arg == b"--") {
        operands = &operands[1..];
    }
    if let Some(arg) = operands.first() {
        if operands.len() > 1 || (arg.first() == Some(&b'-') && arg.len() > 1) {
            say!(b"usage: umask [-S] [MASK]");
            return 2;
        }
    }
    let mask = fs::umask(0);
    fs::umask(mask);
    let Some(text) = operands.first() else {
        let _ = if symbolic_output {
            print_symbolic(!mask & 0o777)
        } else {
            out!(octal_mask(mask), b"\n")
        };
        return 0;
    };
    let mut value: u32 = 0;
    let mut octal = !text.is_empty();
    for &c in text.iter() {
        if !octal {
            break;
        }
        octal = (b'0'..=b'7').contains(&c);
        value = value.wrapping_mul(8).wrapping_add(u32::from(c.wrapping_sub(b'0')));
        if value > 0o777 {
            octal = false;
        }
    }
    if !octal {
        if text.first().is_some_and(|c| c.is_ascii_digit()) {
            say!(b"umask: ", text, b": invalid mask");
            return 1;
        }
        let Some(allowed) = symbolic(text, !mask & 0o777) else {
            say!(b"umask: ", text, b": invalid mode");
            return 1;
        };
        value = !allowed & 0o777;
    }
    fs::umask(value);
    0
}

/// `getopts OPTSTRING NAME [ARG...]` (XCU): the next option of ARG..., or of the
/// positional parameters.
pub fn getopts(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    if argv.len() < 3 {
        say!(b"usage: getopts OPTSTRING NAME [ARG ...]");
        return 2;
    }
    let optstring = &argv[1];
    let name = &argv[2];
    if !valid_name(name) {
        say!(name, b": invalid variable name");
        return 2;
    }
    let args: Vec<Vec<u8>> = if argv.len() > 3 { argv[3..].to_vec() } else { shell.positionals.clone() };
    let count = args.len();

    let text = variables::get(shell, b"OPTIND").unwrap_or_else(|| b"1".to_vec());
    let mut index: i64 = 0;
    for &c in &text {
        if !c.is_ascii_digit() || index > 1000000000 {
            index = 0;
            break;
        }
        index = index * 10 + i64::from(c - b'0');
    }
    if index < 1 {
        say!(b"getopts: OPTIND: invalid value");
        return 2;
    }

    let silent = optstring.first() == Some(&b':');
    let mut letter = [0u8; 1];
    let mut result: Vec<u8> = b"?".to_vec();
    let mut argument: Option<Vec<u8>> = None; // OPTARG; None unsets it
    let mut status = 0;
    let i = (index - 1) as usize;
    let word: Option<&Vec<u8>> = args.get(i);
    let mut offset = shell.getopts_offset;
    // A place remembered for another word (other arguments) is not used.
    if offset != 0 && word.is_none_or(|word| word.first() != Some(&b'-') || offset >= word.len()) {
        offset = 0;
    }
    match word {
        Some(word) if offset != 0 || (word.first() == Some(&b'-') && word.len() > 1 && word != b"--") => {
            if offset == 0 {
                offset = 1;
            }
            letter[0] = word[offset];
            offset += 1;
            let spec = if letter[0] == b':' {
                None
            } else {
                optstring[usize::from(silent)..].iter().position(|&c| c == letter[0]).map(|p| p + usize::from(silent))
            };
            match spec {
                None => {
                    if silent {
                        argument = Some(letter.to_vec());
                    } else {
                        say!(b"getopts: illegal option -- ", Byte(letter[0]));
                    }
                }
                Some(spec) if optstring.get(spec + 1) == Some(&b':') => {
                    if offset < word.len() {
                        argument = Some(word[offset..].to_vec());
                        result = letter.to_vec();
                    } else if i + 1 < count {
                        argument = Some(args[i + 1].clone());
                        index += 1;
                        result = letter.to_vec();
                    } else if silent {
                        result = b":".to_vec();
                        argument = Some(letter.to_vec());
                    } else {
                        say!(b"getopts: option requires an argument -- ", Byte(letter[0]));
                    }
                    offset = 0;
                    index += 1;
                }
                Some(_) => result = letter.to_vec(),
            }
            if offset != 0 && offset >= word.len() {
                offset = 0;
                index += 1;
            }
        }
        _ => {
            if word.is_some_and(|word| word == b"--") {
                index += 1;
            }
            status = 1; // no more options
        }
    }

    let mut error = assign(shell, b"OPTIND", &decimal(index));
    shell.getopts_offset = offset; // getopts' own update is not a reset
    if error == 0 {
        error = assign(shell, name, &result);
    }
    if error == 0 {
        match &argument {
            None => {
                if variables::unset(shell, b"OPTARG") == Err(VarError::Readonly) {
                    error = 2;
                }
            }
            Some(argument) => error = assign(shell, b"OPTARG", argument),
        }
    }
    if error != 0 {
        error
    } else {
        status
    }
}
