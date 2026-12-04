//! Disk and mount commands: df, mount, umount (Stage 4 #5).

use alloc::vec::Vec;

use sloplibc::fs::{
    self, MNT_DETACH, MNT_FORCE, MS_BIND, MS_DIRSYNC, MS_MOVE, MS_NOATIME, MS_NODEV,
    MS_NODIRATIME, MS_NOEXEC, MS_NOSUID, MS_PRIVATE, MS_RDONLY, MS_REC, MS_RELATIME,
    MS_REMOUNT, MS_SHARED, MS_SILENT, MS_SLAVE, MS_STRICTATIME, MS_SYNCHRONOUS,
};
use sloplibc::io;

use crate::common::{error, out, outln, perror, usage, Line};
use crate::Args;

/// `blocks` units of `unit` bytes in KiB, rounded up. `None` when the byte count
/// does not fit in 64 bits.
fn blocks_to_1k(blocks: u64, unit: u64) -> Option<u64> {
    if unit == 0 || blocks > u64::MAX / unit {
        return None;
    }
    // The rounding addition wraps like the unsigned arithmetic it stands for.
    Some((blocks * unit).wrapping_add(1023) / 1024)
}

/// A KiB count with a unit suffix: 1023K, 1M, ... rounded to the nearest unit.
fn human_size(kilobytes: u64) -> Vec<u8> {
    // A count of 1024 EiB or more (only reachable from a corrupt statfs result)
    // runs past `E` to the terminating NUL byte, which is then printed as the unit.
    const UNITS: &[u8] = b"KMGTPE\0";
    let mut value = kilobytes;
    let mut unit = 0;
    while value >= 1024 && unit + 1 < UNITS.len() {
        value = value.wrapping_add(512) / 1024;
        unit += 1;
    }
    Line::new().d(value).b(&[UNITS[unit]]).0
}

/// Appends `text` padded with spaces to `width` bytes, on the left or the right.
fn padded(line: Line, text: &[u8], width: usize, left: bool) -> Line {
    let pad = width.saturating_sub(text.len());
    let spaces = [b' '; 16];
    if left {
        line.b(text).b(&spaces[..pad.min(16)])
    } else {
        line.b(&spaces[..pad.min(16)]).b(text)
    }
}

/// Prints one df line. Returns false after reporting a failure.
fn show_filesystem(path: &[u8], human: bool) -> bool {
    let st = match fs::statfs(path) {
        Ok(st) => st,
        Err(e) => {
            perror(path, e);
            return false;
        }
    };
    // The kernel's sizes are unsigned; a nonsensical negative block size is read as
    // a huge one, which then fails the range check.
    let unit = if st.f_frsize > 0 { st.f_frsize as u64 } else { st.f_bsize as u64 };
    let (Some(total), Some(free), Some(available)) = (
        blocks_to_1k(st.f_blocks, unit),
        blocks_to_1k(st.f_bfree, unit),
        blocks_to_1k(st.f_bavail, unit),
    ) else {
        error(&[path, b": filesystem size is out of range"]);
        return false;
    };
    let used = total.saturating_sub(free);
    let percent = if used.wrapping_add(available) == 0 {
        0
    } else if available > u64::MAX - used || used > u64::MAX / 100 {
        100
    } else {
        used * 100 / (used + available)
    };
    let mut line = padded(Line::new(), path, 16, true);
    if human {
        for size in [total, used, available] {
            line = padded(line.b(b" "), &human_size(size), 8, false);
        }
    } else {
        line = line.d(format_args!(" {:10} {:10} {:10}", total, used, available));
    }
    line = line.d(format_args!(" {:3}% ", percent)).b(path).b(b"\n");
    if out(&line.0).is_err() {
        error(&[b"write error"]);
        return false;
    }
    true
}

pub fn df(args: Args) -> i32 {
    let mut human = false;
    let mut first = 1;
    while first < args.len() {
        let argument = args[first];
        if argument == b"--" {
            first += 1;
            break;
        }
        if argument.len() < 2 || argument[0] != b'-' {
            break;
        }
        for &c in &argument[1..] {
            if c == b'h' {
                human = true;
            } else {
                return usage(b"[-h] [PATH...]");
            }
        }
        first += 1;
    }
    let header: &[u8] = if human {
        b"Filesystem           Size     Used    Avail Use% Mounted on"
    } else {
        b"Filesystem         1K-blocks       Used  Available Use% Mounted on"
    };
    if outln(header).is_err() {
        error(&[b"write error"]);
        return 1;
    }
    let mut result = 0;
    let paths: &[&[u8]] = if first == args.len() { &[b"/"] } else { &args[first..] };
    for &path in paths {
        if !show_filesystem(path, human) {
            result = 1;
        }
    }
    if io::stdout().flush().is_err() {
        error(&[b"write error"]);
        result = 1;
    }
    result
}

/// A `-o` option: the flags it sets and the flags it clears.
struct MountOption {
    name: &'static [u8],
    set: u64,
    clear: u64,
}

const fn opt(name: &'static [u8], set: u64, clear: u64) -> MountOption {
    MountOption { name, set, clear }
}

const MOUNT_OPTIONS: &[MountOption] = &[
    opt(b"ro", MS_RDONLY, 0),
    opt(b"rw", 0, MS_RDONLY),
    opt(b"nosuid", MS_NOSUID, 0),
    opt(b"suid", 0, MS_NOSUID),
    opt(b"nodev", MS_NODEV, 0),
    opt(b"dev", 0, MS_NODEV),
    opt(b"noexec", MS_NOEXEC, 0),
    opt(b"exec", 0, MS_NOEXEC),
    opt(b"sync", MS_SYNCHRONOUS, 0),
    opt(b"async", 0, MS_SYNCHRONOUS),
    opt(b"dirsync", MS_DIRSYNC, 0),
    opt(b"noatime", MS_NOATIME, 0),
    opt(b"atime", 0, MS_NOATIME),
    opt(b"nodiratime", MS_NODIRATIME, 0),
    opt(b"diratime", 0, MS_NODIRATIME),
    opt(b"relatime", MS_RELATIME, MS_STRICTATIME),
    opt(b"norelatime", 0, MS_RELATIME),
    opt(b"strictatime", MS_STRICTATIME, MS_RELATIME),
    opt(b"nostrictatime", 0, MS_STRICTATIME),
    opt(b"remount", MS_REMOUNT, 0),
    opt(b"bind", MS_BIND, 0),
    opt(b"move", MS_MOVE, 0),
    opt(b"rec", MS_REC, 0),
    opt(b"silent", MS_SILENT, 0),
    opt(b"private", MS_PRIVATE, 0),
    opt(b"slave", MS_SLAVE, 0),
    opt(b"shared", MS_SHARED, 0),
];

/// Applies a comma-separated `-o` list: known names change `flags`, anything else
/// is passed to the filesystem in `data`, comma-separated. Returns false after
/// reporting a failure.
fn parse_mount_options(text: &[u8], flags: &mut u64, data: &mut Vec<u8>) -> bool {
    for option in text.split(|&c| c == b',') {
        if option.is_empty() || option == b"defaults" {
            continue;
        }
        if let Some(known) = MOUNT_OPTIONS.iter().find(|known| known.name == option) {
            *flags |= known.set;
            *flags &= !known.clear;
            continue;
        }
        let needed = option.len() + usize::from(!data.is_empty());
        if data.try_reserve(needed).is_err() {
            error(&[b"out of memory"]);
            return false;
        }
        if !data.is_empty() {
            data.push(b',');
        }
        data.extend_from_slice(option);
    }
    true
}

pub fn mount(args: Args) -> i32 {
    const USAGE: &[u8] = b"[-r] [-t TYPE] [-o OPTIONS] SOURCE TARGET";
    let mut fstype: Option<&[u8]> = None;
    let mut flags: u64 = 0;
    let mut data: Vec<u8> = Vec::new();
    let mut first = 1;
    while first < args.len() {
        let argument = args[first];
        if argument == b"--" {
            first += 1;
            break;
        }
        if argument.len() < 2 || argument[0] != b'-' {
            break;
        }
        match argument {
            b"-r" => flags |= MS_RDONLY,
            b"-w" => flags &= !MS_RDONLY,
            b"-t" => {
                first += 1;
                let Some(&text) = args.get(first) else { return usage(USAGE) };
                fstype = Some(text);
            }
            b"-o" => {
                first += 1;
                let Some(&text) = args.get(first) else { return usage(USAGE) };
                if !parse_mount_options(text, &mut flags, &mut data) {
                    return 1;
                }
            }
            _ => return usage(USAGE),
        }
        first += 1;
    }
    if args.len() - first != 2 {
        return usage(USAGE);
    }
    let (source, target) = (args[first], args[first + 1]);
    let data = if data.is_empty() { None } else { Some(&data[..]) };
    match fs::mount_with_type(source, target, fstype, flags, data) {
        Ok(()) => 0,
        Err(e) => {
            perror(target, e);
            1
        }
    }
}

pub fn umount(args: Args) -> i32 {
    let mut flags = 0;
    let mut first = 1;
    while first < args.len() {
        let argument = args[first];
        if argument == b"--" {
            first += 1;
            break;
        }
        if argument.len() < 2 || argument[0] != b'-' {
            break;
        }
        for &c in &argument[1..] {
            match c {
                b'f' => flags |= MNT_FORCE,
                b'l' => flags |= MNT_DETACH,
                _ => return usage(b"[-f] [-l] TARGET..."),
            }
        }
        first += 1;
    }
    if first >= args.len() {
        return usage(b"[-f] [-l] TARGET...");
    }
    let mut result = 0;
    for &target in &args[first..] {
        if let Err(e) = fs::umount2(target, flags) {
            perror(target, e);
            result = 1;
        }
    }
    result
}
