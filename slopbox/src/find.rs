//! find: walk directory trees without following symbolic links (Stage 4 #5).

use sloplibc::fs::{self, S_IFDIR, S_IFLNK, S_IFMT, S_IFREG};

use crate::common::{basename, error, glob_match, is_dot, open_dir, outln, path_join, perror, usage};
use crate::Args;

struct Options<'a> {
    name: Option<&'a [u8]>,
    /// `f`, `d`, `l`, or `None` for any type.
    file_type: Option<u8>,
}

fn matches_type(mode: u32, file_type: Option<u8>) -> bool {
    match file_type {
        Some(b'f') => mode & S_IFMT == S_IFREG,
        Some(b'd') => mode & S_IFMT == S_IFDIR,
        Some(b'l') => mode & S_IFMT == S_IFLNK,
        _ => true,
    }
}

/// Prints `path` if it matches, then descends into it if it is a directory.
/// Returns false if anything failed (after reporting it).
fn find_path(path: &[u8], options: &Options) -> bool {
    let st = match fs::lstat(path) {
        Ok(st) => st,
        Err(e) => {
            perror(path, e);
            return false;
        }
    };
    let name_matches = match options.name {
        Some(pattern) => glob_match(pattern, basename(path)),
        None => true,
    };
    if name_matches && matches_type(st.st_mode, options.file_type) && outln(path).is_err() {
        error(&[b"write error"]);
        return false;
    }
    if !st.is_dir() {
        return true;
    }
    let mut dir = match open_dir(path) {
        Ok(dir) => dir,
        Err(e) => {
            perror(path, e);
            return false;
        }
    };
    let mut ok = true;
    loop {
        let entry = match dir.next_entry() {
            Ok(Some(entry)) => entry,
            Ok(None) => break,
            Err(e) => {
                perror(path, e);
                ok = false;
                break;
            }
        };
        if is_dot(entry.name) {
            continue;
        }
        let Some(child) = path_join(path, entry.name) else {
            error(&[b"out of memory"]);
            ok = false;
            break;
        };
        if !find_path(&child, options) {
            ok = false;
        }
    }
    if let Err(e) = dir.close() {
        perror(path, e);
        ok = false;
    }
    ok
}

pub fn find(args: Args) -> i32 {
    const USAGE: &[u8] = b"[PATH...] [-name PATTERN] [-type f|d|l]";
    let mut options = Options { name: None, file_type: None };
    let mut first = 1;
    while first < args.len() && args[first].first() != Some(&b'-') {
        first += 1;
    }
    let paths_end = first;
    while first < args.len() {
        match args[first] {
            b"--" => {
                first += 1;
                if first != args.len() {
                    return usage(USAGE);
                }
                break;
            }
            b"-name" => {
                first += 1;
                let Some(&pattern) = args.get(first) else { return usage(USAGE) };
                options.name = Some(pattern);
            }
            b"-type" => {
                first += 1;
                match args.get(first) {
                    Some(&[c @ (b'f' | b'd' | b'l')]) => options.file_type = Some(*c),
                    _ => return usage(USAGE),
                }
            }
            b"-print" => {}
            _ => return usage(USAGE),
        }
        first += 1;
    }
    let roots: &[&[u8]] = if paths_end == 1 { &[b"."] } else { &args[1..paths_end] };
    let mut result = 0;
    for &root in roots {
        if !find_path(root, &options) {
            result = 1;
        }
    }
    result
}
