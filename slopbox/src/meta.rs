//! Commands that show or change file metadata: stat, touch, chmod, chown (Stage 4,
//! D-021).

use sloplibc::errno::Errno;
use sloplibc::fd::{self, AT_FDCWD, O_CLOEXEC, O_CREAT, O_WRONLY};
use sloplibc::fs::{self, UTIME_OMIT};
use sloplibc::time::{self, Timespec, CLOCK_REALTIME};

use crate::common::{mode_string, out, parse_octal, parse_owner, perror, usage, Line};
use crate::fileops::is_option;
use crate::Args;

pub fn stat(args: Args) -> i32 {
    if args.len() < 2 {
        return usage(b"PATH...");
    }
    let mut result = 0;
    for &path in &args[1..] {
        let st = match fs::stat(path) {
            Ok(st) => st,
            Err(e) => {
                perror(path, e);
                result = 1;
                continue;
            }
        };
        let mut line = Line::new().b(b"  File: ").b(path).b(b"\n");
        line = line.d(format_args!("  Size: {}\n", st.st_size));
        line = line.d(format_args!("  Mode: ({:04o}) ", st.st_mode & 0o7777));
        line = line.b(&mode_string(st.st_mode)).b(b"\n");
        line = line.d(format_args!("  Links: {}\n", st.st_nlink));
        line = line.d(format_args!("  Uid: {} Gid: {}\n", st.st_uid, st.st_gid));
        line = line.d(format_args!("  Device: {} Inode: {}\n", st.st_dev, st.st_ino));
        let _ = out(&line.0);
    }
    result
}

/// Makes sure `path` exists for touch. Returns false after reporting a failure.
fn create(path: &[u8]) -> bool {
    match fd::open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0o666) {
        Ok(file) => match fd::close(file) {
            Ok(()) => true,
            Err(e) => {
                perror(path, e);
                false
            }
        },
        Err(e) => {
            perror(path, e);
            false
        }
    }
}

pub fn touch(args: Args) -> i32 {
    const USAGE: &[u8] = b"[-a] [-c] [-m] FILE...";
    let mut no_create = false;
    let mut set_atime = false;
    let mut set_mtime = false;
    let mut first = 1;
    while first < args.len() && is_option(args[first]) {
        for &c in &args[first][1..] {
            match c {
                b'c' => no_create = true,
                b'a' => set_atime = true,
                b'm' => set_mtime = true,
                _ => return usage(USAGE),
            }
        }
        first += 1;
    }
    if first >= args.len() {
        return usage(USAGE);
    }
    if !set_atime && !set_mtime {
        set_atime = true;
        set_mtime = true;
    }
    let mut result = 0;
    for &path in &args[first..] {
        // stat follows symbolic links, so a dangling link creates its target.
        if let Err(e) = fs::stat(path) {
            if no_create && e == Errno::ENOENT {
                continue;
            }
            if e != Errno::ENOENT {
                perror(path, e);
                result = 1;
                continue;
            }
            if !create(path) {
                result = 1;
                continue;
            }
        }
        let now = match time::clock_gettime(CLOCK_REALTIME) {
            Ok(now) => now,
            Err(e) => {
                perror(b"clock_gettime", e);
                result = 1;
                continue;
            }
        };
        let omit = Timespec { tv_sec: 0, tv_nsec: UTIME_OMIT };
        let times = [
            if set_atime { now } else { omit },
            if set_mtime { now } else { omit },
        ];
        if let Err(e) = fs::utimensat(AT_FDCWD, path, Some(&times), 0) {
            perror(path, e);
            result = 1;
        }
    }
    result
}

pub fn chmod(args: Args) -> i32 {
    const USAGE: &[u8] = b"MODE FILE...";
    if args.len() < 3 {
        return usage(USAGE);
    }
    let Some(mode) = parse_octal(args[1]) else { return usage(USAGE) };
    let mut result = 0;
    for &path in &args[2..] {
        if let Err(e) = fs::chmod(path, mode) {
            perror(path, e);
            result = 1;
        }
    }
    result
}

pub fn chown(args: Args) -> i32 {
    const USAGE: &[u8] = b"OWNER[:GROUP] FILE...";
    if args.len() < 3 {
        return usage(USAGE);
    }
    let Some((uid, gid)) = parse_owner(args[1]) else { return usage(USAGE) };
    let mut result = 0;
    for &path in &args[2..] {
        if let Err(e) = fs::chown(path, uid, gid) {
            perror(path, e);
            result = 1;
        }
    }
    result
}
