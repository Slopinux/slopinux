//! Functions keep a reference to the source they were defined in, which their
//! syntax tree refers to. A running call holds its own references, so a function
//! may be redefined, even by itself, while it runs.
//!
//! `local` gives a variable dynamic scope: its previous value and export state are
//! saved in the call frame and restored when the function returns.

use alloc::rc::Rc;
use alloc::vec::Vec;

use crate::ast::{Command, Word};
use crate::builtins::{self, BuiltinKind};
use crate::eval::execute_command;
use crate::say;
use crate::shell::{span, Shell, Source, CALL_DEPTH_MAX, EXEC_DEPTH_MAX};
use crate::variables::{self, VarError};
use crate::word::valid_name;

pub struct Function {
    pub name: Vec<u8>,
    body: Rc<Command>,
    source: Source,
}

pub fn find(shell: &Shell, name: &[u8]) -> Option<usize> {
    shell.functions.iter().position(|function| function.name == name)
}

#[inline(never)]
pub fn define(shell: &mut Shell, name: &Word, body: &Rc<Command>) -> i32 {
    let name = span(&shell.source, name.start, name.start + name.len).to_vec();
    if builtins::kind(&name) == BuiltinKind::Special {
        say!(name, b": a special builtin cannot be redefined");
        return 1;
    }
    let source = shell.source.clone();
    match find(shell, &name) {
        Some(index) => {
            let function = &mut shell.functions[index];
            function.body = body.clone();
            function.source = source;
        }
        None => shell.functions.push(Function { name, body: body.clone(), source }),
    }
    0
}

/// Calls the function `argv[0]` with the rest as its positional parameters.
#[inline(never)]
pub fn call(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    if shell.call_depth == CALL_DEPTH_MAX || shell.exec_depth == EXEC_DEPTH_MAX {
        say!(argv[0], b": function calls nested too deeply");
        shell.aborting = true;
        return 1;
    }
    let Some(index) = find(shell, &argv[0]) else {
        return 127;
    };
    let body = shell.functions[index].body.clone();
    let source = shell.functions[index].source.clone();
    let caller_source = core::mem::replace(&mut shell.source, source);
    let caller_positionals = core::mem::replace(&mut shell.positionals, argv[1..].to_vec());
    let caller_loops = shell.loop_depth;
    shell.loop_depth = 0;
    shell.frames.push(Vec::new());
    shell.call_depth += 1;
    shell.exec_depth += 1;

    let status = execute_command(shell, &body, false);

    shell.call_depth -= 1;
    shell.exec_depth -= 1;
    let frame = shell.frames.pop().unwrap_or_default();
    variables::restore_frame(shell, frame);
    shell.loop_depth = caller_loops;
    shell.positionals = caller_positionals;
    shell.returning = false;
    shell.source = caller_source;
    status
}

/// `local NAME[=VALUE]...`: without a value, a newly local variable starts unset;
/// declaring it local again in the same call keeps its value.
pub fn local(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    if shell.frames.is_empty() {
        say!(b"local: not in a function");
        return 2;
    }
    if argv.len() < 2 {
        say!(b"usage: local NAME[=VALUE] ...");
        return 2;
    }
    for operand in &argv[1..] {
        let (name, value) = match operand.iter().position(|&c| c == b'=') {
            Some(equals) => (&operand[..equals], Some(&operand[equals + 1..])),
            None => (&operand[..], None),
        };
        if !valid_name(name) {
            say!(name, b": invalid variable name");
            return 2;
        }
        // Checked first: saving it would drop the mark when the call returns.
        if variables::is_readonly(shell, name) {
            let _ = variables::readonly_error(name);
            return 1;
        }
        let mut frame = shell.frames.pop().unwrap_or_default();
        let already = variables::save(shell, &mut frame, name);
        shell.frames.push(frame);
        let result = match value {
            Some(value) => variables::set(shell, name, value, false),
            None if !already => variables::unset(shell, name),
            None => Ok(()),
        };
        match result {
            Ok(()) => {}
            Err(VarError::Readonly) => return 1,
            Err(VarError::Errno(error)) => {
                say!(b"local ", name, b": ", error);
                return 1;
            }
        }
    }
    0
}
