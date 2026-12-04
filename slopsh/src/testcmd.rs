//! The `test` and `[` builtins (D-029), written from the POSIX `test` utility
//! description (XCU). The result depends on the number of arguments, so `test`
//! never has to guess whether an operand such as "-n" or "!" is an operator:
//!
//! ```text
//!   0 arguments  false
//!   1 argument   true if it is not empty
//!   2 arguments  `! X`, or a unary primary such as `-f FILE`
//!   3 arguments  a binary primary, then `! X Y`, then `( X )`
//!   4 arguments  `! X Y Z`, or `( X Y )`
//! ```
//!
//! More than four arguments (the obsolescent `-a`, `-o` and nested parentheses)
//! are rejected; scripts combine tests with `&&`, `||` and `!` instead. Results are
//! 0 (true), 1 (false) and 2 (usage error).

use alloc::vec::Vec;

use sloplibc::fs::{self, Stat, R_OK, S_ISGID, S_ISUID, W_OK, X_OK};
use sloplibc::termios;

use crate::say;

const TRUE: i32 = 0;
const FALSE: i32 = 1;
const ERROR: i32 = 2;

/// "test" or "[" for diagnostics.
struct Run<'a> {
    name: &'a [u8],
}

impl Run<'_> {
    fn error(&self, what: &str, operand: Option<&[u8]>) -> i32 {
        match operand {
            Some(operand) => say!(self.name, b": ", operand, b": ", what),
            None => say!(self.name, b": ", what),
        }
        ERROR
    }

    /// An optionally signed decimal integer; anything else is a usage error.
    fn integer(&self, text: &[u8]) -> Result<i64, i32> {
        let mut digits = text;
        let mut negative = false;
        if let Some(&sign) = digits.first() {
            if sign == b'+' || sign == b'-' {
                negative = sign == b'-';
                digits = &digits[1..];
            }
        }
        if digits.is_empty() {
            return Err(self.error("integer expected", Some(text)));
        }
        let limit = i64::MAX as u64;
        let mut magnitude: u64 = 0;
        for &digit in digits {
            if !digit.is_ascii_digit() {
                return Err(self.error("integer expected", Some(text)));
            }
            let d = u64::from(digit - b'0');
            if magnitude > (limit + u64::from(negative) - d) / 10 {
                return Err(self.error("integer out of range", Some(text)));
            }
            magnitude = magnitude * 10 + d;
        }
        Ok(if !negative {
            magnitude as i64
        } else if magnitude > limit {
            i64::MIN
        } else {
            -(magnitude as i64)
        })
    }
}

fn truth(condition: bool) -> i32 {
    if condition {
        TRUE
    } else {
        FALSE
    }
}

fn negate(result: i32) -> i32 {
    if result == ERROR {
        result
    } else {
        truth(result == FALSE)
    }
}

fn is_unary(op: &[u8]) -> bool {
    op.len() == 2 && op[0] == b'-' && b"bcdefghLnprSstuwxz".contains(&op[1])
}

fn unary(run: &Run, op: &[u8], operand: &[u8]) -> i32 {
    let kind = op[1];
    match kind {
        b'n' => return truth(!operand.is_empty()),
        b'z' => return truth(operand.is_empty()),
        b't' => {
            return match run.integer(operand) {
                Err(status) => status,
                Ok(fd) => truth((0..=i64::from(i32::MAX)).contains(&fd) && termios::tcgetattr(fd as i32).is_ok()),
            }
        }
        b'r' => return truth(fs::access(operand, R_OK).is_ok()),
        b'w' => return truth(fs::access(operand, W_OK).is_ok()),
        b'x' => return truth(fs::access(operand, X_OK).is_ok()),
        b'h' | b'L' => return truth(fs::lstat(operand).is_ok_and(|status| status.is_symlink())),
        _ => {}
    }
    let Ok(status) = fs::stat(operand) else {
        return FALSE;
    };
    match kind {
        b'b' => truth(status.is_block_device()),
        b'c' => truth(status.is_char_device()),
        b'd' => truth(status.is_dir()),
        b'e' => TRUE,
        b'f' => truth(status.is_file()),
        b'g' => truth(status.st_mode & S_ISGID != 0),
        b'p' => truth(status.is_fifo()),
        b'S' => truth(status.is_socket()),
        b's' => truth(status.st_size > 0),
        b'u' => truth(status.st_mode & S_ISUID != 0),
        _ => ERROR, // unreachable: is_unary lists the letters
    }
}

const BINARY_OPS: [&[u8]; 13] =
    [b"=", b"!=", b"<", b">", b"-eq", b"-ne", b"-gt", b"-ge", b"-lt", b"-le", b"-ef", b"-nt", b"-ot"];

fn is_binary(op: &[u8]) -> bool {
    BINARY_OPS.contains(&op)
}

/// The order of the modification times of `a` and `b`.
fn compare_mtime(a: &Stat, b: &Stat) -> core::cmp::Ordering {
    (a.st_mtim.tv_sec, a.st_mtim.tv_nsec).cmp(&(b.st_mtim.tv_sec, b.st_mtim.tv_nsec))
}

fn files(op: &[u8], left: &[u8], right: &[u8]) -> i32 {
    let a = fs::stat(left).ok();
    let b = fs::stat(right).ok();
    match op {
        b"-ef" => truth(match (&a, &b) {
            (Some(a), Some(b)) => a.st_dev == b.st_dev && a.st_ino == b.st_ino,
            _ => false,
        }),
        b"-nt" => truth(match (&a, &b) {
            (Some(a), Some(b)) => compare_mtime(a, b).is_gt(),
            (Some(_), None) => true,
            _ => false,
        }),
        _ => truth(match (&a, &b) {
            (Some(a), Some(b)) => compare_mtime(a, b).is_lt(),
            (None, Some(_)) => true,
            _ => false,
        }),
    }
}

fn binary(run: &Run, left: &[u8], op: &[u8], right: &[u8]) -> i32 {
    match op {
        b"=" => return truth(left == right),
        b"!=" => return truth(left != right),
        // Byte order: Slopinux has only the C locale.
        b"<" => return truth(left < right),
        b">" => return truth(left > right),
        b"-ef" | b"-nt" | b"-ot" => return files(op, left, right),
        _ => {}
    }
    let a = match run.integer(left) {
        Ok(value) => value,
        Err(status) => return status,
    };
    let b = match run.integer(right) {
        Ok(value) => value,
        Err(status) => return status,
    };
    truth(match op {
        b"-eq" => a == b,
        b"-ne" => a != b,
        b"-gt" => a > b,
        b"-ge" => a >= b,
        b"-lt" => a < b,
        _ => a <= b, // -le
    })
}

fn one(arg: &[Vec<u8>]) -> i32 {
    truth(!arg[0].is_empty())
}

fn two(run: &Run, arg: &[Vec<u8>]) -> i32 {
    if arg[0] == b"!" {
        return negate(one(&arg[1..]));
    }
    if is_unary(&arg[0]) {
        return unary(run, &arg[0], &arg[1]);
    }
    run.error("unknown unary operator", Some(&arg[0]))
}

fn three(run: &Run, arg: &[Vec<u8>]) -> i32 {
    if is_binary(&arg[1]) {
        return binary(run, &arg[0], &arg[1], &arg[2]);
    }
    if arg[0] == b"!" {
        return negate(two(run, &arg[1..]));
    }
    if arg[0] == b"(" && arg[2] == b")" {
        return one(&arg[1..]);
    }
    run.error("unknown binary operator", Some(&arg[1]))
}

fn evaluate(run: &Run, arg: &[Vec<u8>]) -> i32 {
    match arg.len() {
        0 => FALSE,
        1 => one(arg),
        2 => two(run, arg),
        3 => three(run, arg),
        4 => {
            if arg[0] == b"!" {
                return negate(three(run, &arg[1..]));
            }
            if arg[0] == b"(" && arg[3] == b")" {
                return two(run, &arg[1..3]);
            }
            run.error("syntax error (four arguments)", None)
        }
        _ => run.error("too many arguments (combine tests with && and ||)", None),
    }
}

#[inline(never)]
pub fn test(argv: &[Vec<u8>]) -> i32 {
    let run = Run { name: &argv[0] };
    let mut arguments = &argv[1..];
    if argv[0] == b"[" {
        match arguments.last() {
            Some(last) if last == b"]" => arguments = &arguments[..arguments.len() - 1],
            _ => return run.error("missing ]", None),
        }
    }
    evaluate(&run, arguments)
}
