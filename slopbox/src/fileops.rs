//! Commands that create, remove, copy and link files: mkdir, rmdir, rm, cp, mv, ln,
//! readlink, pwd (Stage 4, D-021).

use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fs;

use crate::common::{
    copy_file, error, outln, parse_octal, path_join, perror, remove_tree, usage,
};
use crate::guard::removal_allowed;
use crate::Args;

/// True for an argument that looks like an option: `-` followed by something.
pub fn is_option(arg: &[u8]) -> bool {
    arg.len() > 1 && arg[0] == b'-'
}

/// A zero-filled buffer of `size` bytes, or `None` when out of memory.
pub fn zeroed(size: usize) -> Option<Vec<u8>> {
    let mut buffer = Vec::new();
    buffer.try_reserve_exact(size).ok()?;
    buffer.resize(size, 0);
    Some(buffer)
}

/// Creates one directory. Returns `Ok(true)` when it was created, `Ok(false)` when
/// a directory of that name already existed, `Err(())` after reporting a failure.
fn make_one(path: &[u8], mode: u32, explicit_mode: bool) -> Result<bool, ()> {
    match fs::mkdir(path, 0o777) {
        Ok(()) => {
            // An explicit mode is applied with chmod, so the umask does not mask it.
            if explicit_mode {
                if let Err(e) = fs::chmod(path, mode) {
                    perror(path, e);
                    return Err(());
                }
            }
            Ok(true)
        }
        Err(Errno::EEXIST) => match fs::stat(path) {
            Ok(st) if st.is_dir() => Ok(false),
            _ => {
                error(&[path, b": exists and is not a directory"]);
                Err(())
            }
        },
        Err(e) => {
            perror(path, e);
            Err(())
        }
    }
}

/// `mkdir -p`: every missing parent gets the default mode, the final directory the
/// requested one.
fn make_parents(path: &[u8], mode: u32, explicit_mode: bool) -> bool {
    for end in 1..path.len() {
        if path[end] == b'/' && make_one(&path[..end], 0, false).is_err() {
            return false;
        }
    }
    make_one(path, mode, explicit_mode).is_ok()
}

pub fn mkdir(args: Args) -> i32 {
    const USAGE: &[u8] = b"[-p] [-m MODE] DIR...";
    let mut parents = false;
    let mut explicit_mode = false;
    let mut mode = 0o777;
    let mut first = 1;
    while first < args.len() && is_option(args[first]) {
        match args[first] {
            b"-p" => parents = true,
            b"-m" => {
                first += 1;
                match args.get(first).and_then(|text| parse_octal(text)) {
                    Some(parsed) => mode = parsed,
                    None => return usage(USAGE),
                }
                explicit_mode = true;
            }
            _ => return usage(USAGE),
        }
        first += 1;
    }
    if first >= args.len() {
        return usage(USAGE);
    }
    let mut result = 0;
    for &path in &args[first..] {
        if parents {
            if !make_parents(path, mode, explicit_mode) {
                result = 1;
            }
        } else if let Err(e) = fs::mkdir(path, 0o777) {
            perror(path, e);
            result = 1;
        } else if explicit_mode {
            if let Err(e) = fs::chmod(path, mode) {
                perror(path, e);
                result = 1;
            }
        }
    }
    result
}

pub fn rmdir(args: Args) -> i32 {
    if args.len() < 2 {
        return usage(b"DIR...");
    }
    let mut result = 0;
    for &path in &args[1..] {
        if let Err(e) = fs::rmdir(path) {
            perror(path, e);
            result = 1;
        }
    }
    result
}

pub fn rm(args: Args) -> i32 {
    const USAGE: &[u8] = b"[-f] [-r] PATH...";
    let mut force = false;
    let mut recursive = false;
    let mut first = 1;
    while first < args.len() && is_option(args[first]) {
        if args[first] == b"--" {
            first += 1;
            break;
        }
        for &c in &args[first][1..] {
            match c {
                b'f' => force = true,
                b'r' | b'R' => recursive = true,
                _ => return usage(USAGE),
            }
        }
        first += 1;
    }
    if first >= args.len() {
        return usage(USAGE);
    }
    let mut result = 0;
    for &path in &args[first..] {
        if !removal_allowed(path) {
            error(&[b"refusing to remove '", path, b"'"]);
            result = 1;
            continue;
        }
        if recursive {
            if !remove_tree(path, force) {
                result = 1;
            }
            continue;
        }
        match fs::lstat(path) {
            Err(e) => {
                if !(force && e == Errno::ENOENT) {
                    perror(path, e);
                    result = 1;
                }
            }
            Ok(st) if st.is_dir() => {
                error(&[path, b": is a directory (use -r)"]);
                result = 1;
            }
            Ok(_) => {
                if let Err(e) = fs::unlink(path) {
                    if !(force && e == Errno::ENOENT) {
                        perror(path, e);
                        result = 1;
                    }
                }
            }
        }
    }
    result
}

/// The final path component of `source`, trailing slashes removed; `None` when
/// there is none (`/`, the empty string).
fn source_name(source: &[u8]) -> Option<&[u8]> {
    let mut end = source.len();
    while end > 1 && source[end - 1] == b'/' {
        end -= 1;
    }
    let mut start = end;
    while start > 0 && source[start - 1] != b'/' {
        start -= 1;
    }
    if start == end {
        None
    } else {
        Some(&source[start..end])
    }
}

/// The path cp and mv write to: `destination` itself, or `destination/NAME` when it
/// is a directory. `None` after reporting why there is none.
fn target_path(source: &[u8], destination: &[u8]) -> Option<Vec<u8>> {
    let into_directory = matches!(fs::stat(destination), Ok(st) if st.is_dir());
    if !into_directory {
        return Some(destination.to_vec());
    }
    let Some(name) = source_name(source) else {
        error(&[source, b": cannot determine the file name"]);
        return None;
    };
    let target = path_join(destination, name);
    if target.is_none() {
        error(&[b"out of memory"]);
    }
    target
}

pub fn cp(args: Args) -> i32 {
    const USAGE: &[u8] = b"[-p] SOURCE DEST";
    let mut preserve = false;
    let mut first = 1;
    while first < args.len() && is_option(args[first]) {
        if args[first] == b"-p" {
            preserve = true;
        } else {
            return usage(USAGE);
        }
        first += 1;
    }
    if args.len() - first != 2 {
        return usage(USAGE);
    }
    let (source, destination) = (args[first], args[first + 1]);
    let Some(target) = target_path(source, destination) else { return 1 };
    if copy_file(source, &target, preserve) {
        0
    } else {
        1
    }
}

pub fn mv(args: Args) -> i32 {
    if args.len() != 3 {
        return usage(b"SOURCE DEST");
    }
    let Some(target) = target_path(args[1], args[2]) else { return 1 };
    match fs::rename(args[1], &target) {
        Ok(()) => 0,
        Err(e) => {
            perror(args[1], e);
            1
        }
    }
}

pub fn ln(args: Args) -> i32 {
    const USAGE: &[u8] = b"[-s] [-f] TARGET LINK";
    let mut symbolic = false;
    let mut force = false;
    let mut first = 1;
    while first < args.len() && is_option(args[first]) {
        for &c in &args[first][1..] {
            match c {
                b's' => symbolic = true,
                b'f' => force = true,
                _ => return usage(USAGE),
            }
        }
        first += 1;
    }
    if args.len() - first != 2 {
        return usage(USAGE);
    }
    let (target, link) = (args[first], args[first + 1]);
    if force {
        if let Err(e) = fs::unlink(link) {
            if e != Errno::ENOENT {
                perror(link, e);
                return 1;
            }
        }
    }
    let made = if symbolic { fs::symlink(target, link) } else { fs::link(target, link) };
    match made {
        Ok(()) => 0,
        Err(e) => {
            perror(link, e);
            1
        }
    }
}

pub fn readlink(args: Args) -> i32 {
    if args.len() != 2 {
        return usage(b"PATH");
    }
    let path = args[1];
    let mut capacity = 256usize;
    loop {
        let Some(mut buffer) = zeroed(capacity) else {
            error(&[b"out of memory"]);
            return 1;
        };
        let length = match fs::readlink(path, &mut buffer[..capacity - 1]) {
            Ok(length) => length,
            Err(e) => {
                perror(path, e);
                return 1;
            }
        };
        // A result that filled the buffer may have been truncated: try a larger one.
        if length + 1 < capacity {
            let _ = outln(&buffer[..length]);
            return 0;
        }
        if capacity > usize::MAX / 2 {
            error(&[b"out of memory"]);
            return 1;
        }
        capacity *= 2;
    }
}

pub fn pwd(args: Args) -> i32 {
    if args.len() != 1 {
        return usage(b"");
    }
    let mut capacity = 256usize;
    loop {
        let Some(mut buffer) = zeroed(capacity) else {
            error(&[b"out of memory"]);
            return 1;
        };
        match fs::getcwd(&mut buffer) {
            Ok(cwd) => {
                let _ = outln(cwd);
                return 0;
            }
            Err(Errno::ERANGE) => {}
            Err(e) => {
                perror(b"getcwd", e);
                return 1;
            }
        }
        if capacity > usize::MAX / 2 {
            error(&[b"out of memory"]);
            return 1;
        }
        capacity *= 2;
    }
}
