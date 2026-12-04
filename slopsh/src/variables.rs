//! Shell variables live in `locals`; exported ones live only in the environment.
//! `readonly` keeps a separate list of names, so a name can be readonly while unset;
//! such a name can then never be set.

use alloc::vec::Vec;

use sloplibc::env;
use sloplibc::errno::Errno;

use crate::shell::{Frame, Shell, OPT_ALLEXPORT};
use crate::word::{name_char, name_start, valid_name};
use crate::{out, say};

pub struct Variable {
    pub name: Vec<u8>,
    pub value: Vec<u8>,
}

/// A variable saved by `local`, or by a prefix assignment to a function or regular
/// builtin; restored when its frame ends.
pub struct Saved {
    pub name: Vec<u8>,
    /// `None` if it was unset.
    pub value: Option<Vec<u8>>,
    pub exported: bool,
}

/// Why a variable could not be changed.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum VarError {
    /// The name is readonly; this was reported.
    Readonly,
    Errno(Errno),
}

fn find_local(shell: &Shell, name: &[u8]) -> Option<usize> {
    shell.locals.iter().position(|variable| variable.name == name)
}

fn remove_local(shell: &mut Shell, name: &[u8]) {
    if let Some(index) = find_local(shell, name) {
        shell.locals.remove(index);
    }
}

/// The value of a variable, or `None` if it is unset.
pub fn get(shell: &Shell, name: &[u8]) -> Option<Vec<u8>> {
    match find_local(shell, name) {
        Some(index) => Some(shell.locals[index].value.clone()),
        None => env::get(name),
    }
}

pub fn is_readonly(shell: &Shell, name: &[u8]) -> bool {
    shell.readonly.iter().any(|mark| mark == name)
}

pub fn readonly_error(name: &[u8]) -> VarError {
    say!(name, b": readonly variable");
    VarError::Readonly
}

fn set_variable(shell: &mut Shell, name: &[u8], value: &[u8], exported: bool) -> Result<(), Errno> {
    if exported || env::is_set(name) {
        env::set(name, value, true)?;
        remove_local(shell, name);
        return Ok(());
    }
    match find_local(shell, name) {
        Some(index) => shell.locals[index].value = value.to_vec(),
        None => shell.locals.push(Variable { name: name.to_vec(), value: value.to_vec() }),
    }
    Ok(())
}

fn unset_variable(shell: &mut Shell, name: &[u8]) -> Result<(), Errno> {
    env::unset(name)?;
    remove_local(shell, name);
    Ok(())
}

pub fn set(shell: &mut Shell, name: &[u8], value: &[u8], exported: bool) -> Result<(), VarError> {
    if is_readonly(shell, name) {
        return Err(readonly_error(name));
    }
    if name == b"OPTIND" {
        shell.getopts_offset = 0;
    }
    let exported = exported || shell.option(OPT_ALLEXPORT);
    set_variable(shell, name, value, exported).map_err(VarError::Errno)
}

pub fn unset(shell: &mut Shell, name: &[u8]) -> Result<(), VarError> {
    if is_readonly(shell, name) {
        return Err(readonly_error(name));
    }
    if name == b"OPTIND" {
        shell.getopts_offset = 0;
    }
    unset_variable(shell, name).map_err(VarError::Errno)
}

/// `export NAME`: keeps the value (empty if unset), so a readonly name that is set
/// may be exported.
pub fn export(shell: &mut Shell, name: &[u8]) -> Result<(), VarError> {
    match find_local(shell, name) {
        Some(index) => {
            let value = shell.locals[index].value.clone();
            set_variable(shell, name, &value, true).map_err(VarError::Errno)
        }
        None if env::is_set(name) => Ok(()),
        None => set(shell, name, b"", true),
    }
}

/// Restores a saved variable even if it was made readonly since, and drops the mark.
pub fn restore(shell: &mut Shell, saved: &Saved) -> Result<(), Errno> {
    if let Some(index) = shell.readonly.iter().position(|mark| *mark == saved.name) {
        shell.readonly.remove(index);
    }
    unset_variable(shell, &saved.name)?;
    if let Some(value) = &saved.value {
        set_variable(shell, &saved.name, value, saved.exported)?;
    }
    Ok(())
}

/// Saves `name` in `frame` unless it is saved there already (true then).
pub fn save(shell: &Shell, frame: &mut Frame, name: &[u8]) -> bool {
    if frame.iter().any(|saved| saved.name == name) {
        return true;
    }
    frame.push(Saved { name: name.to_vec(), value: get(shell, name), exported: env::is_set(name) });
    false
}

/// Restores a frame, the most recently saved variable first. A variable made
/// readonly while saved loses the mark: it was the saved one.
pub fn restore_frame(shell: &mut Shell, frame: Frame) {
    for saved in frame.iter().rev() {
        if let Err(error) = restore(shell, saved) {
            say!(b"restore ", saved.name, b": ", error);
        }
    }
}

fn mark_readonly(shell: &mut Shell, name: &[u8]) {
    if !is_readonly(shell, name) {
        shell.readonly.push(name.to_vec());
    }
}

/// Writes `text` in single quotes so the shell can read it back.
pub fn print_quoted(text: &[u8]) -> Result<(), ()> {
    let mut quoted = Vec::with_capacity(text.len() + 2);
    quoted.push(b'\'');
    for &c in text {
        if c == b'\'' {
            quoted.extend_from_slice(b"'\\''");
        } else {
            quoted.push(c);
        }
    }
    quoted.push(b'\'');
    crate::diag::stdout(&quoted)
}

fn list_readonly(shell: &Shell) -> i32 {
    for mark in &shell.readonly {
        let value = get(shell, mark);
        let written = out!(b"readonly ", mark).and_then(|()| match &value {
            Some(value) => out!(b"=").and_then(|()| print_quoted(value)),
            None => Ok(()),
        });
        if written.and_then(|()| out!(b"\n")).is_err() {
            return 1;
        }
    }
    0
}

/// `readonly [-p]` lists; `readonly NAME[=VALUE]...` sets and marks each name.
pub fn readonly(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let mut operands = &argv[1..];
    if operands.first().is_some_and(|first| first == b"--") {
        operands = &operands[1..];
    } else if operands.len() == 1 && operands[0] == b"-p" {
        return list_readonly(shell);
    }
    if operands.is_empty() {
        return list_readonly(shell);
    }
    for operand in operands {
        let (name, value) = match operand.iter().position(|&c| c == b'=') {
            Some(equals) => (&operand[..equals], Some(&operand[equals + 1..])),
            None => (&operand[..], None),
        };
        if !valid_name(name) {
            if operand.first() == Some(&b'-') {
                say!(b"usage: readonly [-p] [NAME[=VALUE] ...]");
            } else {
                say!(operand, b": invalid variable name");
            }
            return 2;
        }
        let result = match value {
            Some(value) => set(shell, name, value, false),
            None => Ok(()),
        };
        match result {
            Ok(()) => mark_readonly(shell, name),
            Err(VarError::Readonly) => return 1,
            Err(VarError::Errno(error)) => {
                say!(b"readonly ", name, b": ", error);
                return 1;
            }
        }
    }
    0
}

/// `set` without operands: every variable, sorted by byte value (C locale), as
/// NAME='VALUE'. Names that are not valid shell names (possible in an inherited
/// environment) are left out; they cannot be read back.
pub fn list(shell: &Shell) -> i32 {
    let mut listed: Vec<(Vec<u8>, Vec<u8>)> =
        shell.locals.iter().map(|local| (local.name.clone(), local.value.clone())).collect();
    env::for_each(|entry| {
        let Some(equals) = entry.iter().position(|&c| c == b'=') else {
            return;
        };
        let name = &entry[..equals];
        let valid = !name.is_empty() && name_start(name[0]) && name[1..].iter().all(|&c| name_char(c));
        if valid {
            listed.push((name.to_vec(), entry[equals + 1..].to_vec()));
        }
    });
    listed.sort_by(|a, b| a.0.cmp(&b.0));
    for (name, value) in &listed {
        if out!(name, b"=").and_then(|()| print_quoted(value)).and_then(|()| out!(b"\n")).is_err() {
            return 1;
        }
    }
    0
}
