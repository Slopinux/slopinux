//! System-information commands: uname, env, id, whoami (Stage 4, D-021). date is in
//! date.rs.

use sloplibc::{env as environment, process, sys};

use crate::common::{out, outln, perror, usage, Line};
use crate::Args;

pub fn uname(args: Args) -> i32 {
    let (mut all, mut s, mut n, mut r, mut v, mut m) = (false, false, false, false, false, false);
    for &arg in &args[1..] {
        match arg {
            b"-a" => all = true,
            b"-s" => s = true,
            b"-n" => n = true,
            b"-r" => r = true,
            b"-v" => v = true,
            b"-m" => m = true,
            _ => return usage(b"[-a] [-s] [-n] [-r] [-v] [-m]"),
        }
    }
    let u = match sys::uname() {
        Ok(u) => u,
        Err(e) => {
            perror(b"uname", e);
            return 1;
        }
    };
    if all {
        (s, n, r, v, m) = (true, true, true, true, true);
    } else if !s && !n && !r && !v && !m {
        s = true;
    }
    let mut line = Line::new();
    let mut sep: &[u8] = b"";
    for (wanted, field) in
        [(s, u.sysname()), (n, u.nodename()), (r, u.release()), (v, u.version()), (m, u.machine())]
    {
        if wanted {
            line = line.b(sep).b(field);
            sep = b" ";
        }
    }
    let _ = outln(&line.0);
    0
}

pub fn env(args: Args) -> i32 {
    if args.len() != 1 {
        return usage(b"");
    }
    environment::for_each(|entry| {
        let _ = outln(entry);
    });
    0
}

pub fn id(args: Args) -> i32 {
    let mut only_uid = false;
    let mut only_gid = false;
    let uid = process::getuid();
    let gid = process::getgid();
    for &arg in &args[1..] {
        match arg {
            b"-u" => only_uid = true,
            b"-g" => only_gid = true,
            _ => return usage(b"[-u] [-g]"),
        }
    }
    if only_uid && only_gid {
        return usage(b"[-u] [-g]");
    }
    let line = if only_uid {
        Line::new().d(uid)
    } else if only_gid {
        Line::new().d(gid)
    } else {
        Line::new().d(format_args!("uid={} gid={}", uid, gid))
    };
    let _ = out(&line.b(b"\n").0);
    0
}

pub fn whoami(args: Args) -> i32 {
    if args.len() != 1 {
        return usage(b"");
    }
    let uid = process::getuid();
    if uid == 0 {
        let _ = outln(b"root");
    } else {
        let _ = out(&Line::new().d(uid).b(b"\n").0);
    }
    0
}
