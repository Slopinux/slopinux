//! `command -v NAME...` prints how each NAME would be found, in execution order:
//! reserved word, special builtin, function, regular builtin, then a program found
//! through PATH (its path name). `command -V` says the same in a sentence. A name
//! found nowhere gives status 1; with -V it is also reported.

use alloc::vec::Vec;

use sloplibc::fs::X_OK;

use crate::builtins::{self, BuiltinKind};
use crate::process::find_file;
use crate::shell::{Shell, DEFAULT_PATH};
use crate::{functions, out, say, variables};

const RESERVED_WORDS: [&[u8]; 16] = [
    b"!", b"{", b"}", b"case", b"do", b"done", b"elif", b"else", b"esac", b"fi", b"for", b"if", b"in", b"then",
    b"until", b"while",
];

#[inline(never)]
pub fn describe(shell: &mut Shell, names: &[Vec<u8>], verbose: bool, path: Option<&[u8]>) -> i32 {
    let path = match path {
        Some(path) => path.to_vec(),
        None => variables::get(shell, b"PATH").unwrap_or_else(|| DEFAULT_PATH.to_vec()),
    };
    let mut status = 0;
    for name in names {
        let builtin = builtins::kind(name);
        let kind: Option<&str> = if RESERVED_WORDS.contains(&name.as_slice()) {
            Some("a reserved word")
        } else if builtin == BuiltinKind::Special {
            Some("a special shell builtin")
        } else if functions::find(shell, name).is_some() {
            Some("a function")
        } else if builtin == BuiltinKind::Regular {
            Some("a shell builtin")
        } else {
            None
        };
        let found = match kind {
            Some(_) => name.clone(),
            None => match if name.is_empty() { None } else { find_file(name, &path, X_OK) } {
                Some(file) => file,
                None => {
                    if verbose {
                        say!(b"command: ", name, b": not found");
                    }
                    status = 1;
                    continue;
                }
            },
        };
        let written = if !verbose {
            out!(found, b"\n")
        } else if let Some(kind) = kind {
            out!(name, b" is ", kind, b"\n")
        } else {
            out!(name, b" is ", found, b"\n")
        };
        if written.is_err() {
            return 1;
        }
    }
    status
}
