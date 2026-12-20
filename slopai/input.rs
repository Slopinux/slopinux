use crate::Result;
use alloc::{string::String, vec::Vec};
use sloplibc::{ffi, io};
use spam::fs;

// Linux x86_64 layout, sloplibc/include/termios.h.
#[derive(Clone, Copy, Default)]
#[repr(C)]
struct Termios {
    input: u32,
    output: u32,
    control: u32,
    local: u32,
    line: u8,
    chars: [u8; 19],
}

extern "C" {
    fn tcgetattr(fd: i32, attr: *mut Termios) -> i32;
    fn tcsetattr(fd: i32, when: i32, attr: *const Termios) -> i32;
}

pub struct Secret(pub Vec<u8>);
impl Drop for Secret {
    fn drop(&mut self) {
        fs::wipe(&mut self.0);
    }
}

fn read(buf: &mut Vec<u8>) -> Result<bool> {
    loop {
        let mut b = 0u8;
        // SAFETY: b is writable for exactly one byte.
        match unsafe { ffi::read(0, (&mut b as *mut u8).cast(), 1) } {
            0 => return Ok(!buf.is_empty()),
            1 if b == b'\n' => return Ok(true),
            1 if buf.len() < buf.capacity() => buf.push(b),
            1 => return Err("input line too long"),
            _ => return Err("stdin read failed"),
        }
    }
}

pub fn prompt() -> Result<Option<String>> {
    io::write_all(2, b"you> ").map_err(|_| "output failed")?;
    let mut data = Vec::with_capacity(16384);
    if !read(&mut data)? {
        return Ok(None);
    }
    String::from_utf8(data)
        .map(Some)
        .map_err(|_| "expected UTF-8 input")
}

pub fn require_terminal() -> Result<()> {
    // SAFETY: isatty takes plain descriptors.
    if unsafe { ffi::isatty(0) != 1 || ffi::isatty(2) != 1 } {
        return Err("agent requires an interactive terminal");
    }
    Ok(())
}

pub fn confirm(question: &str) -> Result<bool> {
    require_terminal()?;
    let mut mode = Termios::default();
    // SAFETY: same terminal, valid termios. TCSAFLUSH discards any typeahead
    // so pasted prompts cannot also approve the next action.
    if unsafe { tcgetattr(0, &mut mode) != 0 || tcsetattr(0, 2, &mode) != 0 } {
        return Err("cannot prepare confirmation");
    }
    io::write_all(2, question.as_bytes()).map_err(|_| "output failed")?;
    let mut data = Vec::with_capacity(64);
    Ok(read(&mut data)? && data == b"yes")
}

fn hidden() -> Result<Secret> {
    let mut old = Termios::default();
    // SAFETY: old is a writable sloplibc termios.
    if unsafe { tcgetattr(0, &mut old) } != 0 {
        return Err("need a terminal or --key-file PATH");
    }
    let mut quiet = old;
    // ECHO, ECHONL, ISIG
    quiet.local &= !(0o10 | 0o100 | 1);
    // SAFETY: valid termios from tcgetattr, TCSANOW.
    if unsafe { tcsetattr(0, 0, &quiet) } != 0 {
        return Err("cannot hide input");
    }
    let mut key = Secret(Vec::with_capacity(512));
    let result = io::write_all(2, b"OpenCode Go API key (hidden): ")
        .map_err(|_| "output failed")
        .and_then(|_| read(&mut key.0));
    // SAFETY: old holds the previous attributes for the same descriptor.
    if unsafe { tcsetattr(0, 0, &old) } != 0 {
        return Err("cannot restore terminal");
    }
    io::write_all(2, b"\n").map_err(|_| "output failed")?;
    result?;
    Ok(key)
}

pub fn key(path: Option<&str>) -> Result<Secret> {
    let mut data = match path {
        Some(path) => Secret(
            fs::read_secret(path, 513)
                .map_err(|_| "cannot read private key file (use chmod 600)")?,
        ),
        None => hidden()?,
    };
    if data.0.last() == Some(&b'\n') {
        data.0.pop();
    }
    if data.0.is_empty() || data.0.len() > 512 || !data.0.iter().all(u8::is_ascii_graphic) {
        return Err("invalid API key format");
    }
    Ok(data)
}
