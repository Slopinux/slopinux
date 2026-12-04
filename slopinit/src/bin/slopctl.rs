//! slopctl: command-line client for slopinit's control socket (D-019).
//!
//! `slopctl COMMAND [NAME]` sends `COMMAND NAME` (the command in upper case) and
//! prints the body of an `OK` response on standard output, or the message of an `ERR`
//! response on standard error. Exit status: 0 on success, 1 when PID 1 refused the
//! request or could not be reached, 2 for a usage error.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::vec::Vec;

use sloplibc::bytes::Lossy;
use sloplibc::errno::{Errno, Result};
use sloplibc::fd::{self, Fd};
use sloplibc::socket::{self, AF_UNIX, SOCK_CLOEXEC, SOCK_STREAM};
use sloplibc::{env, eprintln, print};

#[path = "../protocol.rs"]
mod protocol;

use protocol::{CONTROL_LINE_MAX, CONTROL_SOCKET};

sloplibc::entry!(main);

/// Longest command word, plus one byte (the size of the buffer it must fit in).
const COMMAND_MAX: usize = 32;

/// Largest response read, plus one byte.
const RESPONSE_MAX: usize = 65536;

fn usage() {
    print!(
        "usage: slopctl list|status NAME|start NAME|stop NAME|restart NAME|\
         enable NAME|disable NAME|poweroff|reboot\n"
    );
}

fn connect_control() -> Result<Fd> {
    let fd = socket::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)?;
    if let Err(error) = socket::connect_unix(fd, CONTROL_SOCKET) {
        let _ = fd::close(fd);
        return Err(error);
    }
    Ok(fd)
}

/// The part of `text` before its first NUL byte: the response is a C string.
fn until_nul(text: &[u8]) -> &[u8] {
    match text.iter().position(|&byte| byte == 0) {
        Some(end) => &text[..end],
        None => text,
    }
}

/// Reads the response until the server closes the connection or the buffer is full.
fn read_response(fd: Fd) -> Result<Vec<u8>> {
    let mut response = alloc::vec![0u8; RESPONSE_MAX - 1];
    let mut used = 0;
    while used < response.len() {
        match fd::read(fd, &mut response[used..]) {
            Ok(0) => break,
            Ok(got) => used += got,
            Err(Errno::EINTR) => {}
            Err(error) => return Err(error),
        }
    }
    response.truncate(used);
    Ok(response)
}

fn main() -> i32 {
    let argc = env::argc();
    let command = env::arg(1).unwrap_or(b"");

    if argc == 2 && command == b"--help" {
        usage();
        return 0;
    }
    if !(2..=3).contains(&argc) || command.len() >= COMMAND_MAX {
        usage();
        return 2;
    }
    let mut request: Vec<u8> = command.to_ascii_uppercase();
    if let Some(name) = env::arg(2) {
        request.push(b' ');
        request.extend_from_slice(name);
    }
    request.push(b'\n');
    if request.len() >= CONTROL_LINE_MAX {
        eprintln!("slopctl: request too long");
        return 2;
    }

    let fd = match connect_control() {
        Ok(fd) => fd,
        Err(error) => {
            eprintln!("slopctl: cannot connect to {}: errno {}", Lossy(CONTROL_SOCKET), error.raw());
            return 1;
        }
    };
    // The request is sent with a single write, as the server expects a short line.
    match fd::write(fd, &request) {
        Ok(sent) if sent == request.len() => {}
        result => {
            // A short write has no errno of its own; report EIO for it.
            let error = result.err().unwrap_or(Errno::EIO);
            eprintln!("slopctl: cannot send the request: errno {}", error.raw());
            let _ = fd::close(fd);
            return 1;
        }
    }
    let response = match read_response(fd) {
        Ok(response) => response,
        Err(error) => {
            eprintln!("slopctl: read failed: errno {}", error.raw());
            let _ = fd::close(fd);
            return 1;
        }
    };
    let _ = fd::close(fd);
    let response = until_nul(&response);

    if let Some(message) = response.strip_prefix(b"ERR ") {
        let mut line = Vec::with_capacity(message.len() + 9);
        line.extend_from_slice(b"slopctl: ");
        line.extend_from_slice(message);
        let _ = fd::write_all(fd::STDERR, &line);
        return 1;
    }
    let Some(body) = response.strip_prefix(b"OK\n") else {
        eprintln!("slopctl: malformed response");
        return 1;
    };
    // The body ends before the END line; for LIST and STATUS that is "\nEND\n".
    let body = if body == b"END\n" {
        &body[..0]
    } else {
        match body.windows(5).position(|window| window == b"\nEND\n") {
            Some(end) => &body[..=end],
            None => body,
        }
    };
    let _ = fd::write(fd::STDOUT, body);
    0
}
