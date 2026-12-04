//! ls: list directories and files, sorted by name, optionally in long format
//! (Stage 4, D-021).

use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fs;
use sloplibc::time;

use crate::common::{error, mode_string, open_dir, out, outln, path_join, perror, usage, Line};
use crate::Args;

/// The names in `directory`, sorted by byte value. Hidden names (starting with `.`)
/// only with `all`. An empty or all-hidden directory is not an error.
fn collect_names(directory: &[u8], all: bool) -> Result<Vec<Vec<u8>>, Errno> {
    let mut dir = open_dir(directory)?;
    let mut names: Vec<Vec<u8>> = Vec::new();
    while let Some(entry) = dir.next_entry()? {
        if !all && entry.name.first() == Some(&b'.') {
            continue;
        }
        let mut name = Vec::new();
        if names.try_reserve(1).is_err() || name.try_reserve_exact(entry.name.len()).is_err() {
            return Err(Errno::ENOMEM);
        }
        name.extend_from_slice(entry.name);
        names.push(name);
    }
    drop(dir);
    // Insertion sort: stable, and needs no memory.
    for i in 1..names.len() {
        let mut j = i;
        while j > 0 && names[j - 1] > names[j] {
            names.swap(j - 1, j);
            j -= 1;
        }
    }
    Ok(names)
}

/// The modification time column: `YYYY-MM-DD HH:MM` in local time, or `?`.
fn when(seconds: i64) -> Vec<u8> {
    let mut buffer = [0u8; 31];
    let formatted = time::localtime(seconds)
        .ok()
        .and_then(|tm| time::strftime(&mut buffer, b"%Y-%m-%d %H:%M", &tm))
        .filter(|&length| length != 0);
    match formatted {
        Some(length) => buffer[..length].to_vec(),
        None => b"?".to_vec(),
    }
}

/// One long-format line for `path`, shown as `name`. Returns false after reporting
/// a failure.
fn print_long(path: &[u8], name: &[u8]) -> bool {
    let st = match fs::lstat(path) {
        Ok(st) => st,
        Err(e) => {
            perror(path, e);
            return false;
        }
    };
    let mut target_buffer = [0u8; 4095];
    let mut target: Option<&[u8]> = None;
    if st.is_symlink() {
        match fs::readlink(path, &mut target_buffer) {
            Ok(length) => target = Some(&target_buffer[..length]),
            Err(e) => {
                perror(path, e);
                return false;
            }
        }
    }
    let mut line = Line::new()
        .b(&mode_string(st.st_mode))
        .d(format_args!(
            " {:3} {:5} {:5} {:10} ",
            st.st_nlink, st.st_uid, st.st_gid, st.st_size
        ))
        .b(&when(st.st_mtim.tv_sec))
        .b(b" ")
        .b(name);
    if let Some(target) = target {
        line = line.b(b" -> ").b(target);
    }
    let _ = out(&line.b(b"\n").0);
    true
}

/// Lists one directory. Returns false if anything failed (after reporting it).
fn list_directory(path: &[u8], all: bool, long_format: bool, show_header: bool) -> bool {
    let names = match collect_names(path, all) {
        Ok(names) => names,
        Err(e) => {
            perror(path, e);
            return false;
        }
    };
    if show_header {
        let _ = out(&Line::new().b(path).b(b":\n").0);
    }
    let mut ok = true;
    for name in &names {
        let Some(child) = path_join(path, name) else {
            error(&[b"out of memory"]);
            return false;
        };
        if long_format {
            if !print_long(&child, name) {
                ok = false;
            }
        } else {
            let _ = outln(name);
        }
    }
    ok
}

pub fn ls(args: Args) -> i32 {
    let mut all = false;
    let mut long_format = false;
    let mut directory_only = false;
    let mut first = 1;
    for (i, &arg) in args.iter().enumerate().skip(1) {
        if arg == b"--" {
            first = i + 1;
            break;
        }
        if arg.len() < 2 || arg[0] != b'-' {
            break;
        }
        for &c in &arg[1..] {
            match c {
                b'a' => all = true,
                b'l' => long_format = true,
                b'd' => directory_only = true,
                b'1' => {}
                _ => return usage(b"[-a] [-1] [-d] [-l] [PATH...]"),
            }
        }
        first = i + 1;
    }
    let paths: &[&[u8]] = if first == args.len() { &[b"."] } else { &args[first..] };
    let mut result = 0;
    for &path in paths {
        let st = match fs::lstat(path) {
            Ok(st) => st,
            Err(e) => {
                perror(path, e);
                result = 1;
                continue;
            }
        };
        if st.is_dir() && !directory_only {
            if !list_directory(path, all, long_format, paths.len() > 1) {
                result = 1;
            }
        } else if long_format {
            if !print_long(path, path) {
                result = 1;
            }
        } else {
            let _ = outln(path);
        }
    }
    result
}
