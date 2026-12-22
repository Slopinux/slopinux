//! Process creation and status for the native Slopinux target.
#![forbid(unsafe_op_in_unsafe_fn)]

use super::env::{CommandEnv, CommandEnvs, CommandResolvedEnvs};
pub use crate::ffi::OsString as EnvKey;
use crate::ffi::{CString, OsStr, OsString, c_char, c_int};
use crate::io;
use crate::num::NonZero;
use crate::path::Path;
use crate::process::StdioPipes;
use crate::sys::fs::File;
use crate::sys::pipe::Pipe;
use crate::fmt;

const O_CLOEXEC: c_int = 0o2000000;
const SIGKILL: c_int = 9;
const WNOHANG: c_int = 1;
const POLLIN: i16 = 1;

#[repr(C)]
struct PollFd {
    fd: c_int,
    events: i16,
    revents: i16,
}

unsafe extern "C" {
    fn poll(fds: *mut PollFd, count: usize, timeout: c_int) -> c_int;
    fn pipe2(fds: *mut c_int, flags: c_int) -> c_int;
    fn fork() -> c_int;
    fn dup2(old: c_int, new: c_int) -> c_int;
    fn close(fd: c_int) -> c_int;
    fn chdir(path: *const c_char) -> c_int;
    fn waitpid(pid: c_int, status: *mut c_int, options: c_int) -> c_int;
    fn kill(pid: c_int, sig: c_int) -> c_int;
    #[link_name = "getpid"]
    fn c_getpid() -> c_int;
    fn read(fd: c_int, buf: *mut crate::ffi::c_void, count: usize) -> isize;
    fn write(fd: c_int, buf: *const crate::ffi::c_void, count: usize) -> isize;
    fn _exit(status: c_int) -> !;
    fn slop_std_open_null() -> c_int;
    fn slop_std_dup(fd: c_int) -> c_int;
    fn slop_std_sigpipe(ignore: c_int) -> c_int;
    fn slop_std_execve_env(
        file: *const c_char,
        argv: *const *const c_char,
        envp: *const *const c_char,
    ) -> c_int;
}

use crate::sys::io::errno as os_errno;

#[derive(Debug)]
pub enum Stdio {
    Inherit,
    Null,
    MakePipe,
    ParentStdout,
    ParentStderr,
    InheritFile(File),
    Fd(c_int),
}

impl Stdio {
    fn source_for(&self, _target: c_int) -> io::Result<Option<c_int>> {
        Ok(match self {
            Stdio::Inherit => None,
            Stdio::Null => {
                // SAFETY: opens the null device; returned fd is owned here.
                let fd = unsafe { slop_std_open_null() };
                if fd < 0 {
                    return Err(io::Error::last_os_error());
                }
                Some(fd)
            }
            Stdio::MakePipe => unreachable!("pipe handled by spawn"),
            Stdio::ParentStdout => Some(1),
            Stdio::ParentStderr => Some(2),
            Stdio::InheritFile(file) => Some(file.raw_fd()),
            Stdio::Fd(fd) => Some(*fd),
        })
    }
}

impl Drop for Stdio {
    fn drop(&mut self) {
        if let Stdio::Fd(fd) = self {
            if *fd >= 0 {
                // SAFETY: this variant owns its descriptor.
                unsafe { close(*fd); }
            }
        }
    }
}

impl From<ChildPipe> for Stdio {
    fn from(pipe: ChildPipe) -> Stdio {
        Stdio::Fd(pipe.into_raw())
    }
}

impl From<io::Stdout> for Stdio {
    fn from(_: io::Stdout) -> Stdio { Stdio::ParentStdout }
}

impl From<io::Stderr> for Stdio {
    fn from(_: io::Stderr) -> Stdio { Stdio::ParentStderr }
}

impl From<File> for Stdio {
    fn from(file: File) -> Stdio { Stdio::InheritFile(file) }
}

pub struct Command {
    program: OsString,
    args: Vec<OsString>,
    env: CommandEnv,
    cwd: Option<OsString>,
    stdin: Option<Stdio>,
    stdout: Option<Stdio>,
    stderr: Option<Stdio>,
}

fn os_cstring(value: &OsStr) -> io::Result<CString> {
    CString::new(value.as_encoded_bytes())
        .map_err(|_| io::const_error!(io::ErrorKind::InvalidInput, "string contains NUL"))
}

impl Command {
    pub fn new(program: &OsStr) -> Command {
        Command {
            program: program.to_owned(),
            args: vec![program.to_owned()],
            env: Default::default(),
            cwd: None,
            stdin: None,
            stdout: None,
            stderr: None,
        }
    }

    pub fn arg(&mut self, arg: &OsStr) {
        self.args.push(arg.to_owned());
    }

    pub fn env_mut(&mut self) -> &mut CommandEnv {
        &mut self.env
    }

    pub fn cwd(&mut self, dir: &OsStr) {
        self.cwd = Some(dir.to_owned());
    }

    pub fn stdin(&mut self, stdin: Stdio) { self.stdin = Some(stdin); }
    pub fn stdout(&mut self, stdout: Stdio) { self.stdout = Some(stdout); }
    pub fn stderr(&mut self, stderr: Stdio) { self.stderr = Some(stderr); }

    pub fn get_program(&self) -> &OsStr { &self.program }
    pub fn get_args(&self) -> CommandArgs<'_> {
        let mut iter = self.args.iter();
        iter.next();
        CommandArgs { iter }
    }
    pub fn get_envs(&self) -> CommandEnvs<'_> { self.env.iter() }
    pub fn get_env_clear(&self) -> bool { self.env.does_clear() }
    pub fn get_resolved_envs(&self) -> CommandResolvedEnvs {
        CommandResolvedEnvs::new(self.env.capture())
    }
    pub fn get_current_dir(&self) -> Option<&Path> {
        self.cwd.as_ref().map(|cs| Path::new(cs))
    }

    pub fn spawn(
        &mut self,
        default: Stdio,
        needs_stdin: bool,
    ) -> io::Result<(Process, StdioPipes)> {
        let program = os_cstring(self.program.as_os_str())?;
        let mut arg_strings = Vec::with_capacity(self.args.len());
        let mut arg_ptrs = Vec::with_capacity(self.args.len() + 1);
        for arg in &self.args {
            let c = os_cstring(arg.as_os_str())?;
            arg_strings.push(c);
        }
        arg_ptrs.extend(arg_strings.iter().map(|s| s.as_ptr()));
        arg_ptrs.push(core::ptr::null());

        let env_strings = if self.env.is_unchanged() {
            None
        } else {
            let map = self.env.capture();
            let mut list = Vec::with_capacity(map.len());
            for (key, value) in map {
                let mut bytes = key.as_os_str().as_encoded_bytes().to_vec();
                bytes.push(b'=');
                bytes.extend_from_slice(value.as_os_str().as_encoded_bytes());
                let c = CString::new(bytes)
                    .map_err(|_| io::const_error!(io::ErrorKind::InvalidInput, "environment contains NUL"))?;
                list.push(c);
            }
            Some(list)
        };
        let mut env_ptrs: Vec<*const c_char> = Vec::new();
        let envp = match &env_strings {
            Some(list) => {
                env_ptrs.extend(list.iter().map(|s| s.as_ptr()));
                env_ptrs.push(core::ptr::null());
                env_ptrs.as_ptr()
            }
            None => core::ptr::null(),
        };
        let cwd = match &self.cwd {
            Some(path) => Some(os_cstring(path.as_os_str())?),
            None => None,
        };

        let null_default = Stdio::Null;
        let default_stdin = if needs_stdin { &default } else { &null_default };
        let stdin_cfg = self.stdin.as_ref().unwrap_or(default_stdin);
        let stdout_cfg = self.stdout.as_ref().unwrap_or(&default);
        let stderr_cfg = self.stderr.as_ref().unwrap_or(&default);

        let mut child_sources: [Option<c_int>; 3] = [None; 3];
        let mut parent_pipes: [Option<c_int>; 3] = [None; 3];
        let mut parent_close = Vec::new();
        let mut child_close = Vec::new();

        let configs = [stdin_cfg, stdout_cfg, stderr_cfg];
        for (index, cfg) in configs.into_iter().enumerate() {
            let target = index as c_int;
            match cfg {
                Stdio::MakePipe => {
                    let mut fds = [-1, -1];
                    // SAFETY: fds points to two c_int slots.
                    if unsafe { pipe2(fds.as_mut_ptr(), O_CLOEXEC) } != 0 {
                        let err = io::Error::last_os_error();
                        for fd in parent_close { unsafe { close(fd); } }
                        for fd in parent_pipes.into_iter().flatten() { unsafe { close(fd); } }
                        return Err(err);
                    }
                    if index == 0 {
                        child_sources[index] = Some(fds[0]);
                        parent_pipes[index] = Some(fds[1]);
                        child_close.push(fds[1]);
                        parent_close.push(fds[0]);
                    } else {
                        child_sources[index] = Some(fds[1]);
                        parent_pipes[index] = Some(fds[0]);
                        child_close.push(fds[0]);
                        parent_close.push(fds[1]);
                    }
                }
                other => {
                    match other.source_for(target) {
                        Ok(Some(fd)) => {
                            child_sources[index] = Some(fd);
                            if matches!(other, Stdio::Null) {
                                parent_close.push(fd);
                            }
                        }
                        Ok(None) => {}
                        Err(err) => {
                            for fd in parent_close { unsafe { close(fd); } }
                            for fd in parent_pipes.into_iter().flatten() { unsafe { close(fd); } }
                            return Err(err);
                        }
                    }
                }
            }
        }
        let mut error_pipe = [-1, -1];
        // SAFETY: two-element buffer; err_write is CLOEXEC so exec closes it.
        if unsafe { pipe2(error_pipe.as_mut_ptr(), O_CLOEXEC) } != 0 {
            let err = io::Error::last_os_error();
            for fd in parent_close { unsafe { close(fd); } }
            for fd in parent_pipes.into_iter().flatten() { unsafe { close(fd); } }
            return Err(err);
        }
        if error_pipe[1] <= 2 {
            // SAFETY: F_DUPFD_CLOEXEC with minimum 3 keeps exec errors
            // separate from all three targets of the child's dup2 calls.
            let high = unsafe { slop_std_dup(error_pipe[1]) };
            if high < 0 {
                let err = io::Error::last_os_error();
                for fd in parent_close { unsafe { close(fd); } }
                for fd in parent_pipes.into_iter().flatten() { unsafe { close(fd); } }
                unsafe { close(error_pipe[0]); close(error_pipe[1]); }
                return Err(err);
            }
            unsafe { close(error_pipe[1]); }
            error_pipe[1] = high;
        }
        child_close.push(error_pipe[0]);

        // SAFETY: fork() is the native process creation call; all data is prepared.
        let pid = unsafe { fork() };
        if pid < 0 {
            let err = io::Error::last_os_error();
            for fd in parent_close { unsafe { close(fd); } }
            for fd in parent_pipes.into_iter().flatten() { unsafe { close(fd); } }
            unsafe { close(error_pipe[0]); close(error_pipe[1]); }
            return Err(err);
        }
        if pid == 0 {
            // Child: only async-signal-safe operations and raw syscalls.
            for fd in child_close {
                // SAFETY: duplicate close is harmless in the child before exec.
                let _ = unsafe { close(fd); };
            }
            // Snapshot low sources before dup2 can overwrite them, even for
            // identity mappings (dup2(fd, fd) would preserve CLOEXEC).
            let mut fail = if unsafe { slop_std_sigpipe(0) } == 0 { 0 } else { os_errno() };
            for src in child_sources.iter_mut().flatten() {
                if *src <= 2 {
                    *src = unsafe { slop_std_dup(*src) };
                    if *src < 0 {
                        fail = os_errno();
                        break;
                    }
                }
            }
            for target_index in 0..3 {
                if fail != 0 { break; }
                let target = target_index as c_int;
                if let Some(src) = child_sources[target_index] {
                    if src != target {
                        // SAFETY: dup2 redirects a prepared source to the target stream.
                        if unsafe { dup2(src, target) } < 0 {
                            fail = os_errno();
                            break;
                        }
                    }
                }
            }
            if fail == 0 {
                let mut closed = [false; 64];
                let mut close_after = [0i8; 64];
                let mut count = 0usize;
                for src in child_sources.iter().flatten() {
                    let fd = *src;
                    if fd > 2 && fd < 64 && !closed[fd as usize] {
                        closed[fd as usize] = true;
                        close_after[count] = fd as i8;
                        count += 1;
                    }
                }
                for i in 0..count {
                    let _ = unsafe { close(close_after[i] as c_int) };
                }
                if let Some(ref cwd) = cwd {
                    // SAFETY: cwd is a prepared NUL-terminated path.
                    if unsafe { chdir(cwd.as_ptr()) } != 0 {
                        fail = os_errno();
                    }
                }
            }
            if fail == 0 {
                // SAFETY: argv/envp point to arrays that live in this image.
                fail = unsafe { slop_std_execve_env(program.as_ptr(), arg_ptrs.as_ptr(), envp) };
            }
            let bytes = fail.to_ne_bytes();
            // SAFETY: writes up to 4 bytes to the error pipe; failure ends child anyway.
            let _ = unsafe { write(error_pipe[1], bytes.as_ptr().cast(), bytes.len()) };
            // SAFETY: terminate the failed child without running parent destructors.
            unsafe { _exit(1) };
        }
        // Parent: discard the child side and collect any exec failure.
        for fd in parent_close { unsafe { close(fd); } }
        unsafe { close(error_pipe[1]); }
        let mut err_bytes = [0u8; 4];
        let mut err_len = 0usize;
        loop {
            // SAFETY: err_bytes is writable for its length.
            let n = unsafe {
                read(error_pipe[0], err_bytes[err_len..].as_mut_ptr().cast(), err_bytes.len() - err_len)
            };
            if n < 0 {
                if io::Error::last_os_error().raw_os_error() == Some(4) {
                    continue;
                }
                break;
            }
            if n == 0 {
                break;
            }
            err_len += n as usize;
            if err_len >= err_bytes.len() {
                break;
            }
        }
        unsafe { close(error_pipe[0]); }
        if err_len >= 4 {
            let err = io::Error::from_raw_os_error(i32::from_ne_bytes(err_bytes));
            let mut status = 0;
            while unsafe { waitpid(pid, &mut status, 0) } < 0 && os_errno() == 4 {}
            for fd in parent_pipes.into_iter().flatten() { unsafe { close(fd); } }
            return Err(err);
        }
        let stdin = parent_pipes[0].map(|fd| Pipe::from_raw(fd));
        let stdout = parent_pipes[1].map(|fd| Pipe::from_raw(fd));
        let stderr = parent_pipes[2].map(|fd| Pipe::from_raw(fd));
        Ok((
            Process { pid, status: None },
            StdioPipes { stdin, stdout, stderr },
        ))
    }
}

pub fn output(cmd: &mut Command) -> io::Result<(ExitStatus, Vec<u8>, Vec<u8>)> {
    let (mut process, mut pipes) = cmd.spawn(Stdio::MakePipe, false)?;
    drop(pipes.stdin.take());
    let mut stdout = Vec::new();
    let mut stderr = Vec::new();
    let captured = match (pipes.stdout.take(), pipes.stderr.take()) {
        (None, None) => Ok(()),
        (Some(out), None) => out.read_to_end(&mut stdout).map(|_| ()),
        (None, Some(err)) => err.read_to_end(&mut stderr).map(|_| ()),
        (Some(out), Some(err)) => read_output(out, &mut stdout, err, &mut stderr),
    };
    // Close both readers before waiting, including on error: the child
    // might still be blocked writing to a full pipe.
    let status = process.wait();
    captured?;
    Ok((status?, stdout, stderr))
}

impl fmt::Debug for Command {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("Command")
            .field("program", &self.program)
            .field("args", &self.args)
            .field("cwd", &self.cwd)
            .finish()
    }
}

#[derive(PartialEq, Eq, Clone, Copy, Debug, Default)]
pub struct ExitStatus {
    raw: c_int,
}

impl ExitStatus {
    pub fn exit_ok(&self) -> Result<(), ExitStatusError> {
        if self.code() == Some(0) { Ok(()) } else { Err(ExitStatusError(*self)) }
    }
    pub fn code(&self) -> Option<i32> {
        if self.raw & 0x7f == 0 { Some((self.raw >> 8) & 0xff) } else { None }
    }
}

impl fmt::Display for ExitStatus {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        if let Some(code) = self.code() {
            write!(f, "exit status: {code}")
        } else {
            write!(f, "signal: {}", self.raw & 0x7f)
        }
    }
}

#[derive(PartialEq, Eq, Clone, Copy, Debug)]
pub struct ExitStatusError(ExitStatus);

impl Into<ExitStatus> for ExitStatusError {
    fn into(self) -> ExitStatus { self.0 }
}

impl ExitStatusError {
    pub fn code(self) -> Option<NonZero<i32>> {
        self.0.code().and_then(NonZero::new)
    }
}

#[derive(PartialEq, Eq, Clone, Copy, Debug)]
pub struct ExitCode(u8);

impl ExitCode {
    pub const SUCCESS: ExitCode = ExitCode(0);
    pub const FAILURE: ExitCode = ExitCode(1);
    pub fn as_i32(&self) -> i32 { self.0 as i32 }
}

impl From<u8> for ExitCode {
    fn from(code: u8) -> Self { Self(code) }
}

pub struct Process {
    pid: c_int,
    status: Option<ExitStatus>,
}

impl Process {
    pub fn id(&self) -> u32 { self.pid as u32 }
    pub fn kill(&mut self) -> io::Result<()> {
        if self.status.is_some() { return Ok(()); }
        // SAFETY: sends SIGKILL to the child pid recorded at spawn.
        if unsafe { kill(self.pid, SIGKILL) } == 0 {
            Ok(())
        } else {
            Err(io::Error::last_os_error())
        }
    }
    pub fn wait(&mut self) -> io::Result<ExitStatus> {
        if let Some(status) = self.status {
            return Ok(status);
        }
        let mut raw = 0;
        loop {
            // SAFETY: raw is a valid wait status output.
            let rc = unsafe { waitpid(self.pid, &mut raw, 0) };
            if rc >= 0 {
                let status = ExitStatus { raw };
                self.status = Some(status);
                return Ok(status);
            }
            if io::Error::last_os_error().raw_os_error() == Some(4) {
                continue;
            }
            return Err(io::Error::last_os_error());
        }
    }
    pub fn try_wait(&mut self) -> io::Result<Option<ExitStatus>> {
        if let Some(status) = self.status {
            return Ok(Some(status));
        }
        let mut raw = 0;
        // SAFETY: raw is valid; WNOHANG requests a non-blocking poll.
        let rc = unsafe { waitpid(self.pid, &mut raw, WNOHANG) };
        if rc < 0 {
            let err = io::Error::last_os_error();
            if err.raw_os_error() == Some(4) {
                return Err(err);
            }
            return Err(err);
        }
        if rc == 0 {
            return Ok(None);
        }
        let status = ExitStatus { raw };
        self.status = Some(status);
        Ok(Some(status))
    }
}

pub struct CommandArgs<'a> {
    iter: crate::slice::Iter<'a, OsString>,
}

impl<'a> Iterator for CommandArgs<'a> {
    type Item = &'a OsStr;
    fn next(&mut self) -> Option<&'a OsStr> {
        self.iter.next().map(|os| os.as_os_str())
    }
    fn size_hint(&self) -> (usize, Option<usize>) { self.iter.size_hint() }
}

impl<'a> ExactSizeIterator for CommandArgs<'a> {
    fn len(&self) -> usize { self.iter.len() }
    fn is_empty(&self) -> bool { self.iter.is_empty() }
}

impl<'a> fmt::Debug for CommandArgs<'a> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_list().entries(self.iter.clone()).finish()
    }
}

pub type ChildPipe = Pipe;

pub fn read_output(
    out: ChildPipe,
    stdout: &mut Vec<u8>,
    err: ChildPipe,
    stderr: &mut Vec<u8>,
) -> io::Result<()> {
    let mut fds = [out.raw_fd(), err.raw_fd()].map(|fd| PollFd { fd, events: POLLIN, revents: 0 });
    let mut buf = [0; 8192];
    while fds.iter().any(|p| p.fd >= 0) {
        // SAFETY: both pipe owners stay live throughout poll.
        if unsafe { poll(fds.as_mut_ptr(), fds.len(), -1) } < 0 {
            let e = io::Error::last_os_error();
            if e.kind() == io::ErrorKind::Interrupted { continue; }
            return Err(e);
        }
        // One read per ready pipe, including on HUP (which can arrive
        // with buffered data). Only EOF removes a descriptor from poll.
        for (p, (pipe, dest)) in fds.iter_mut().zip([(&out, &mut *stdout), (&err, &mut *stderr)]) {
            if p.revents == 0 { continue; }
            match pipe.read(&mut buf) {
                Ok(0) => p.fd = -1,
                Ok(n) => dest.extend_from_slice(&buf[..n]),
                Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                Err(e) => return Err(e),
            }
        }
    }
    Ok(())
}

pub fn getpid() -> u32 {
    // SAFETY: getpid takes no arguments and always succeeds for a live process.
    let pid = unsafe { c_getpid() };
    if pid < 0 { crate::intrinsics::abort(); }
    pid as u32
}
