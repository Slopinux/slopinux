//! One approved, noninteractive Slopsh process. This is not a sandbox.
use crate::Result;
use alloc::{ffi::CString, format, string::String, vec::Vec};
use core::{ffi::CStr, ptr};
use sloplibc::ffi;
use spam::{fs::Fd, net::now_ms};

fn child(command: &CStr, output: i32) -> ! {
    let args = [
        c"slopsh".as_ptr(),
        c"-c".as_ptr(),
        command.as_ptr(),
        ptr::null(),
    ];
    let env = [
        c"PATH=/var/lib/spam/profiles/default/current/tree/bin:/bin".as_ptr(),
        c"TERM=dumb".as_ptr(),
        ptr::null(),
    ];
    // SAFETY: single-threaded fork child; pointers are live, nul-terminated
    // strings and pointer arrays. Only descriptor operations before exec/_exit.
    unsafe {
        let null = ffi::openat(ffi::AT_FDCWD, c"/dev/null".as_ptr(), ffi::O_NOFOLLOW);
        if null < 0
            || ffi::setsid() < 0
            || ffi::dup2(null, 0) < 0
            || ffi::dup2(output, 1) < 0
            || ffi::dup2(output, 2) < 0
            || ffi::close_range(3, u32::MAX, 0) != 0
        {
            ffi::_exit(126);
        }
        ffi::execve(c"/bin/slopsh".as_ptr(), args.as_ptr(), env.as_ptr());
        ffi::_exit(127);
    }
}

fn capture(pid: i32, fd: Fd, deadline: u64) -> Result<String> {
    let mut output = Vec::new();
    let mut buf = [0u8; 2048];
    let mut eof = false;
    loop {
        let remaining = deadline.saturating_sub(now_ms().map_err(|_| "clock failed")?);
        if remaining == 0 {
            return Err("shell timed out");
        }
        if !eof {
            // SAFETY: buf is writable and fd is our non-blocking read end.
            let n = unsafe { ffi::read(fd.0, buf.as_mut_ptr().cast(), buf.len()) };
            if n > 0 {
                if output.len() + n as usize > 16384 {
                    return Err("shell output exceeds 16 KiB");
                }
                output.extend_from_slice(&buf[..n as usize]);
                continue;
            }
            if n < 0 && !matches!(ffi::errno(), ffi::EAGAIN | ffi::EINTR) {
                return Err("cannot read shell output");
            }
            eof = n == 0;
        }
        if eof {
            let mut status = 0;
            // SAFETY: pid is our unreaped child; status is writable. WNOHANG=1.
            let waited = unsafe { ffi::waitpid(pid, &mut status, 1) };
            if waited == pid {
                let code = if status & 127 == 0 {
                    status >> 8
                } else {
                    128 + (status & 127)
                };
                return Ok(format!("exit {code}\n{}", String::from_utf8_lossy(&output)));
            }
            if waited < 0 && ffi::errno() != ffi::EINTR {
                return Err("cannot wait for shell");
            }
        }
        let mut p = ffi::Pollfd {
            fd: if eof { -1 } else { fd.0 },
            events: ffi::POLLIN,
            revents: 0,
        };
        // SAFETY: one writable pollfd; negative descriptor delays the next waitpid.
        if unsafe { ffi::poll(&mut p, 1, remaining.min(20) as i32) } < 0
            && ffi::errno() != ffi::EINTR
        {
            return Err("cannot poll shell");
        }
    }
}

pub fn run(text: &str) -> Result<String> {
    let command = CString::new(text).map_err(|_| "invalid command")?;
    // Keep ownership of the child PID until waitpid, even if the invoking
    // shell ignored SIGCHLD. Cleanup must never target a recycled PID.
    let action = ffi::SigAction::default();
    // SAFETY: default action is SIG_DFL without SA_NOCLDWAIT, no output requested.
    if unsafe { ffi::sigaction(ffi::SIGCHLD, &action, ptr::null_mut()) } != 0 {
        return Err("cannot configure child supervision");
    }
    let mut pipe = [-1; 2];
    // SAFETY: pipe has space for both file descriptors.
    if unsafe { ffi::pipe2(pipe.as_mut_ptr(), ffi::O_CLOEXEC) } != 0 {
        return Err("pipe failed");
    }
    let (reader, writer) = (Fd(pipe[0]), Fd(pipe[1]));
    // SAFETY: F_SETFL takes an integer; keep the child's writes blocking.
    if unsafe { ffi::fcntl(reader.0, ffi::F_SETFL, ffi::O_NONBLOCK) } < 0 {
        return Err("cannot configure pipe");
    }
    let deadline = now_ms().map_err(|_| "clock failed")?.saturating_add(15000);
    // SAFETY: single-threaded program; the child goes straight to exec or _exit.
    let pid = unsafe { ffi::fork() };
    match pid {
        -1 => return Err("fork failed"),
        0 => child(&command, writer.0),
        _ => (),
    }
    let result = writer
        .close()
        .map_err(|_| "cannot close pipe")
        .and_then(|_| capture(pid, reader, deadline));
    if result.is_err() {
        // SAFETY: only this process reaps pid. Target its new process group
        // and the child itself in case it has not yet reached setsid().
        unsafe {
            let group = ffi::kill(-pid, 9);
            if ffi::kill(pid, 9) < 0 && group < 0 {
                return Err("cannot stop shell");
            }
            while ffi::waitpid(pid, ptr::null_mut(), 0) < 0 {
                if ffi::errno() != ffi::EINTR {
                    return Err("cannot reap shell");
                }
            }
        }
    }
    result
}
