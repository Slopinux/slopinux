//! Buffered streams and the standard streams (D-015).
//!
//! Single-threaded. Streams are fully buffered except standard output (line buffered)
//! and standard error (unbuffered); reading standard input flushes standard output
//! first, so a prompt is visible before the program waits. Buffered output is flushed
//! when `main` returns or [`crate::rt::exit`] is called, not by `_exit` or `abort`.
//! Every stream opened by [`Stream::open`] has `O_CLOEXEC` set.
//!
//! A stream keeps an end-of-file and an error indicator, as C streams do: [`read`]
//! and [`write`] report how much was transferred, and [`Stream::eof`],
//! [`Stream::error`] and [`Stream::last_error`] say why a transfer was short.
//!
//! [`read`]: Stream::read
//! [`write`]: Stream::write

use alloc::alloc::{alloc_zeroed, dealloc, Layout};
use alloc::vec::Vec;
use core::fmt;
use core::ptr::{self, NonNull};

use crate::errno::{Errno, Result};
use crate::fd::{self, Fd, O_ACCMODE, O_APPEND, O_CLOEXEC, O_CREAT, O_EXCL, O_RDONLY, O_RDWR, O_TRUNC, O_WRONLY, SEEK_CUR};
use crate::global::Global;

/// Size of a stream buffer.
pub const BUFSIZ: usize = 4096;

const F_READ: u32 = 0x01; // opened for reading
const F_WRITE: u32 = 0x02; // opened for writing
const F_EOF: u32 = 0x04; // end-of-file indicator
const F_ERR: u32 = 0x08; // error indicator
const F_LINEBUF: u32 = 0x10; // flush after a newline
const F_STATIC: u32 = 0x20; // a standard stream: never freed
const F_STDIN: u32 = 0x40; // standard input: reading flushes standard output

/// What the buffer currently holds.
#[derive(Copy, Clone, PartialEq, Eq)]
enum State {
    Idle,
    /// `buf[pos..len]` is unread input.
    Reading,
    /// `buf[..pos]` is pending output.
    Writing,
}

struct Inner {
    fd: Fd,
    flags: u32,
    state: State,
    /// Usable bytes of `buf`; 0 means unbuffered.
    cap: usize,
    pos: usize,
    len: usize,
    /// The error behind the error indicator.
    last_error: Errno,
    /// Next heap-allocated stream, for `flush_all`.
    next: *mut Inner,
    buf: [u8; BUFSIZ],
}

static STDIN: Global<Inner> = Global::new(Inner::new(0, F_READ | F_STATIC | F_STDIN, BUFSIZ));
static STDOUT: Global<Inner> =
    Global::new(Inner::new(1, F_WRITE | F_LINEBUF | F_STATIC, BUFSIZ));
static STDERR: Global<Inner> = Global::new(Inner::new(2, F_WRITE | F_STATIC, 0));

/// Head of the list of heap-allocated streams.
static OPEN_STREAMS: Global<*mut Inner> = Global::new(ptr::null_mut());

/// Writes all of `data`, retrying short writes and `EINTR`. Returns the bytes written
/// and, if that is fewer than `data.len()`, the error.
fn write_fd(fd: Fd, data: &[u8]) -> (usize, Option<Errno>) {
    let mut done = 0;
    while done < data.len() {
        match fd::write(fd, &data[done..]) {
            // No progress and no error: report it instead of spinning.
            Ok(0) => return (done, Some(Errno::EIO)),
            Ok(n) => done += n,
            Err(Errno::EINTR) => {}
            Err(error) => return (done, Some(error)),
        }
    }
    (done, None)
}

impl Inner {
    const fn new(fd: Fd, flags: u32, cap: usize) -> Inner {
        Inner {
            fd,
            flags,
            state: State::Idle,
            cap,
            pos: 0,
            len: 0,
            last_error: Errno(0),
            next: ptr::null_mut(),
            buf: [0; BUFSIZ],
        }
    }

    fn fail(&mut self, error: Errno) {
        self.flags |= F_ERR;
        self.last_error = error;
    }

    /// Writes the pending output. Pending bytes are dropped on error.
    fn flush_output(&mut self) -> Result<()> {
        let pending = self.pos;
        self.pos = 0;
        if pending != 0 {
            if let (_, Some(error)) = write_fd(self.fd, &self.buf[..pending]) {
                self.fail(error);
                return Err(error);
            }
        }
        Ok(())
    }

    /// Gives unread input back to the file by seeking to the stream's logical
    /// position. On success the buffer is empty; on failure (unseekable) the input
    /// is kept.
    fn unread_input(&mut self) -> Result<()> {
        let unread = self.len - self.pos;
        if unread != 0 {
            fd::lseek(self.fd, -(unread as i64), SEEK_CUR)?;
        }
        self.pos = 0;
        self.len = 0;
        self.state = State::Idle;
        Ok(())
    }

    fn prepare_write(&mut self) -> bool {
        if self.flags & F_WRITE == 0 {
            self.fail(Errno::EBADF);
            return false;
        }
        if self.state == State::Reading && self.unread_input().is_err() {
            // An unseekable update stream simply drops its read-ahead.
            self.pos = 0;
            self.len = 0;
        }
        self.state = State::Writing;
        true
    }

    fn prepare_read(&mut self) -> bool {
        if self.flags & F_READ == 0 {
            self.fail(Errno::EBADF);
            return false;
        }
        if self.state == State::Writing {
            if self.flush_output().is_err() {
                return false;
            }
            self.len = 0;
        }
        self.state = State::Reading;
        true
    }

    /// Writes `data` through the buffer; returns how many bytes were accepted.
    fn write(&mut self, data: &[u8]) -> usize {
        if !self.prepare_write() {
            return 0;
        }
        let n = data.len();
        if n == 0 {
            return 0;
        }
        if self.cap == 0 || n >= self.cap {
            // Unbuffered, or larger than the buffer: write straight through, after
            // whatever is already pending.
            if self.cap != 0 && self.flush_output().is_err() {
                return 0;
            }
            let (done, error) = write_fd(self.fd, data);
            if let Some(error) = error {
                self.fail(error);
            }
            return done;
        }
        if n > self.cap - self.pos && self.flush_output().is_err() {
            return 0;
        }
        self.buf[self.pos..self.pos + n].copy_from_slice(data);
        self.pos += n;
        if self.flags & F_LINEBUF != 0 && data.contains(&b'\n') && self.flush_output().is_err() {
            return 0;
        }
        n
    }

    /// Interactive convention: show a pending prompt before waiting for standard
    /// input. Called before every `read(2)` on standard input, buffered or direct.
    fn flush_prompt(&self) {
        if self.flags & F_STDIN != 0 {
            STDOUT.try_with(|out| {
                if out.state == State::Writing && out.pos != 0 {
                    let _ = out.flush_output();
                }
            });
        }
    }

    /// Reads once into the buffer. Returns false at end of file or on error, with the
    /// matching indicator set.
    fn refill(&mut self) -> bool {
        self.flush_prompt();
        let result = loop {
            match fd::read(self.fd, &mut self.buf[..self.cap]) {
                Err(Errno::EINTR) => {}
                other => break other,
            }
        };
        self.pos = 0;
        self.len = 0;
        match result {
            Err(error) => {
                self.fail(error);
                false
            }
            Ok(0) => {
                self.flags |= F_EOF;
                false
            }
            Ok(n) => {
                self.len = n;
                true
            }
        }
    }

    /// Reads up to `out.len()` bytes. Stops early only at end of file or on an error.
    fn read(&mut self, out: &mut [u8]) -> usize {
        if !self.prepare_read() {
            return 0;
        }
        let n = out.len();
        let mut done = 0;
        while done < n {
            let avail = self.len - self.pos;
            if avail != 0 {
                let take = avail.min(n - done);
                out[done..done + take].copy_from_slice(&self.buf[self.pos..self.pos + take]);
                self.pos += take;
                done += take;
                continue;
            }
            // The end-of-file indicator is sticky until clear_err (C17 7.21.7.1).
            if self.flags & (F_EOF | F_ERR) != 0 {
                break;
            }
            if n - done >= self.cap {
                // Large request with an empty buffer: read straight into the caller's
                // memory.
                self.flush_prompt();
                match fd::read(self.fd, &mut out[done..]) {
                    Err(Errno::EINTR) => {}
                    Err(error) => {
                        self.fail(error);
                        break;
                    }
                    Ok(0) => {
                        self.flags |= F_EOF;
                        break;
                    }
                    Ok(got) => done += got,
                }
                continue;
            }
            if !self.refill() {
                break;
            }
        }
        done
    }

    /// Appends input to `out` up to and including the next newline. Returns the
    /// number of bytes appended; fewer than a whole line only at end of file or on
    /// an error. Fails with `ENOMEM` when `out` cannot grow; the input that did not
    /// fit stays in the stream.
    fn read_line(&mut self, out: &mut Vec<u8>) -> Result<usize> {
        let mut total = 0;
        loop {
            if self.state == State::Reading && self.pos < self.len {
                let avail = &self.buf[self.pos..self.len];
                let (take, complete) = match avail.iter().position(|&b| b == b'\n') {
                    Some(i) => (i + 1, true),
                    None => (avail.len(), false),
                };
                out.try_reserve(take).map_err(|_| Errno::ENOMEM)?;
                out.extend_from_slice(&avail[..take]);
                self.pos += take;
                total += take;
                if complete {
                    return Ok(total);
                }
                continue;
            }
            out.try_reserve(1).map_err(|_| Errno::ENOMEM)?;
            let mut byte = [0u8; 1];
            if self.read(&mut byte) != 1 {
                return Ok(total);
            }
            out.push(byte[0]);
            total += 1;
            if byte[0] == b'\n' {
                return Ok(total);
            }
        }
    }

    fn flush(&mut self) -> Result<()> {
        match self.state {
            State::Writing => self.flush_output(),
            State::Reading => {
                // POSIX: a seekable input stream gives its unread bytes back to the
                // file; an unseekable one keeps them. Neither is an error.
                let _ = self.unread_input();
                Ok(())
            }
            State::Idle => Ok(()),
        }
    }
}

enum Target {
    Static(&'static Global<Inner>),
    Heap(NonNull<Inner>),
}

/// A buffered stream over a file descriptor.
///
/// Streams from [`Stream::open`] and [`Stream::from_fd`] own their descriptor: they
/// flush and close it when dropped, or in [`Stream::close`], which also reports the
/// result. The handles returned by [`stdin`], [`stdout`] and [`stderr`] all refer to
/// the one process-wide stream each and close nothing when dropped.
pub struct Stream {
    target: Target,
}

/// Parses an `fopen` mode string into open(2) flags.
fn parse_mode(mode: &[u8]) -> Result<i32> {
    let (&kind, rest) = mode.split_first().ok_or(Errno::EINVAL)?;
    let mut flags = match kind {
        b'r' => O_RDONLY,
        b'w' => O_WRONLY | O_CREAT | O_TRUNC,
        b'a' => O_WRONLY | O_CREAT | O_APPEND,
        _ => return Err(Errno::EINVAL),
    };
    let (mut plus, mut binary, mut excl) = (false, false, false);
    for &c in rest {
        match c {
            b'+' if !plus => plus = true,
            b'b' if !binary => binary = true,
            b'x' if !excl && kind == b'w' => excl = true,
            _ => return Err(Errno::EINVAL),
        }
    }
    if plus {
        flags = (flags & !O_ACCMODE) | O_RDWR;
    }
    if excl {
        flags |= O_EXCL;
    }
    Ok(flags | O_CLOEXEC)
}

/// Allocates a zeroed stream state, or fails with `ENOMEM`.
fn allocate_inner() -> Result<NonNull<Inner>> {
    // SAFETY: Inner has a non-zero size; all-zero bytes are overwritten below before
    // the value is used.
    let raw = unsafe { alloc_zeroed(Layout::new::<Inner>()) }.cast::<Inner>();
    NonNull::new(raw).ok_or(Errno::ENOMEM)
}

impl Stream {
    /// Opens `path` as a stream.
    ///
    /// `mode` is `r`, `w` or `a`, optionally followed by `+`, `b` (ignored) and, with
    /// `w`, `x` (fail with `EEXIST` if the file exists), each at most once and in any
    /// order. Other modes fail with `EINVAL`. New files are created with mode 0666
    /// minus the umask.
    pub fn open(path: &[u8], mode: &[u8]) -> Result<Stream> {
        let oflags = parse_mode(mode)?;
        // Allocate before opening so a failed allocation leaves nothing to undo.
        let inner = allocate_inner()?;
        match fd::open(path, oflags, 0o666) {
            Ok(fd) => Ok(Stream::register(inner, fd, oflags)),
            Err(error) => {
                // SAFETY: `inner` came from allocate_inner and was never shared.
                unsafe { dealloc(inner.as_ptr().cast(), Layout::new::<Inner>()) };
                Err(error)
            }
        }
    }

    /// Wraps an open descriptor in a stream, which then owns it. `mode` is read as
    /// in [`Stream::open`] but only decides whether the stream reads, writes or
    /// both; the descriptor's own flags are not changed.
    pub fn from_fd(fd: Fd, mode: &[u8]) -> Result<Stream> {
        let oflags = parse_mode(mode)?;
        let inner = allocate_inner()?;
        Ok(Stream::register(inner, fd, oflags))
    }

    fn register(inner: NonNull<Inner>, fd: Fd, oflags: i32) -> Stream {
        let mut flags = 0;
        if oflags & O_ACCMODE != O_WRONLY {
            flags |= F_READ;
        }
        if oflags & O_ACCMODE != O_RDONLY {
            flags |= F_WRITE;
        }
        OPEN_STREAMS.with(|head| {
            // SAFETY: `inner` is a fresh zeroed allocation of the right layout; the
            // write initialises every field (the buffer is already zero).
            unsafe {
                let p = inner.as_ptr();
                (*p).fd = fd;
                (*p).flags = flags;
                (*p).state = State::Idle;
                (*p).cap = BUFSIZ;
                (*p).pos = 0;
                (*p).len = 0;
                (*p).last_error = Errno(0);
                (*p).next = *head;
            }
            *head = inner.as_ptr();
        });
        Stream { target: Target::Heap(inner) }
    }

    fn with<R>(&self, f: impl FnOnce(&mut Inner) -> R) -> R {
        match &self.target {
            Target::Static(cell) => cell.with(f),
            // SAFETY: a heap stream has exactly one handle, the process has one
            // thread, and no Inner method re-enters this stream, so this is the only
            // live reference.
            Target::Heap(inner) => f(unsafe { &mut *inner.as_ptr() }),
        }
    }

    /// The underlying file descriptor.
    pub fn fd(&self) -> Fd {
        self.with(|s| s.fd)
    }

    /// Writes `data` and returns how many bytes the stream accepted. Fewer than
    /// `data.len()` means an error: the error indicator is set and
    /// [`Stream::last_error`] holds the cause.
    pub fn write(&mut self, data: &[u8]) -> usize {
        self.with(|s| s.write(data))
    }

    /// Writes all of `data`, or fails with the stream's error.
    pub fn write_all(&mut self, data: &[u8]) -> Result<()> {
        self.with(|s| {
            if s.write(data) == data.len() {
                Ok(())
            } else {
                Err(s.last_error)
            }
        })
    }

    /// Writes one byte.
    pub fn putc(&mut self, byte: u8) -> Result<()> {
        self.write_all(&[byte])
    }

    /// Reads up to `buf.len()` bytes and returns how many were read. Fewer than
    /// `buf.len()` means end of file or an error; [`Stream::eof`] and
    /// [`Stream::error`] tell which.
    pub fn read(&mut self, buf: &mut [u8]) -> usize {
        self.with(|s| s.read(buf))
    }

    /// Reads one byte; `None` at end of file or on an error.
    pub fn getc(&mut self) -> Option<u8> {
        self.with(|s| {
            if s.state == State::Reading && s.pos < s.len {
                let byte = s.buf[s.pos];
                s.pos += 1;
                return Some(byte);
            }
            let mut byte = [0u8; 1];
            if s.read(&mut byte) == 1 {
                Some(byte[0])
            } else {
                None
            }
        })
    }

    /// Appends the next line, including its newline if it has one, to `line`.
    /// Returns `Ok(false)` at end of file when nothing was appended, and the
    /// stream's error if a read failed before anything was appended. Fails with
    /// `ENOMEM` if `line` cannot grow: what was appended so far stays in `line`, the
    /// rest of the line stays in the stream, and the stream's indicators are not set.
    pub fn read_line(&mut self, line: &mut Vec<u8>) -> Result<bool> {
        self.with(|s| {
            if s.read_line(line)? != 0 {
                Ok(true)
            } else if s.flags & F_ERR != 0 {
                Err(s.last_error)
            } else {
                Ok(false)
            }
        })
    }

    /// Writes pending output to the descriptor. On a stream that was last read,
    /// gives unread input back to a seekable file instead.
    pub fn flush(&mut self) -> Result<()> {
        self.with(|s| s.flush())
    }

    /// The end-of-file indicator: a read reached the end of the input. Sticky until
    /// [`Stream::clear_err`].
    pub fn eof(&self) -> bool {
        self.with(|s| s.flags & F_EOF != 0)
    }

    /// The error indicator: a read or write failed. Sticky until
    /// [`Stream::clear_err`].
    pub fn error(&self) -> bool {
        self.with(|s| s.flags & F_ERR != 0)
    }

    /// The error that last set the error indicator.
    pub fn last_error(&self) -> Errno {
        self.with(|s| s.last_error)
    }

    /// Clears the end-of-file and error indicators.
    pub fn clear_err(&mut self) {
        self.with(|s| s.flags &= !(F_EOF | F_ERR));
    }

    /// Flushes and closes the stream, reporting the first failure. Closing a
    /// standard stream leaves it unusable: later reads and writes fail with `EBADF`.
    pub fn close(self) -> Result<()> {
        let result = self.close_inner();
        core::mem::forget(self);
        result
    }

    fn close_inner(&self) -> Result<()> {
        let (flushed, fd) = self.with(|s| (s.flush(), s.fd));
        let closed = fd::close(fd);
        match &self.target {
            Target::Static(cell) => cell.with(|s| {
                s.flags = (s.flags & (F_STATIC | F_STDIN)) | F_ERR;
                s.last_error = Errno::EBADF;
                s.state = State::Idle;
                s.pos = 0;
                s.len = 0;
            }),
            Target::Heap(inner) => {
                let target = inner.as_ptr();
                OPEN_STREAMS.with(|head| {
                    // SAFETY: every pointer on the list is a live stream state; the
                    // walk unlinks `target`, which is then freed exactly once.
                    unsafe {
                        let mut link: *mut *mut Inner = head;
                        while !(*link).is_null() {
                            if *link == target {
                                *link = (*target).next;
                                break;
                            }
                            link = &mut (**link).next;
                        }
                        dealloc(target.cast(), Layout::new::<Inner>());
                    }
                });
            }
        }
        flushed.and(closed)
    }
}

impl Drop for Stream {
    fn drop(&mut self) {
        if let Target::Heap(_) = self.target {
            let _ = self.close_inner();
        }
    }
}

impl fmt::Write for Stream {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        if self.write(s.as_bytes()) == s.len() {
            Ok(())
        } else {
            Err(fmt::Error)
        }
    }
}

/// Standard input: descriptor 0, fully buffered. Reading it flushes standard output.
pub fn stdin() -> Stream {
    Stream { target: Target::Static(&STDIN) }
}

/// Standard output: descriptor 1, line buffered.
pub fn stdout() -> Stream {
    Stream { target: Target::Static(&STDOUT) }
}

/// Standard error: descriptor 2, unbuffered.
pub fn stderr() -> Stream {
    Stream { target: Target::Static(&STDERR) }
}

/// Flushes every stream with pending output. Returns the first error, after trying
/// them all.
pub fn flush_all() -> Result<()> {
    let mut result = Ok(());
    let mut flush = |s: &mut Inner| {
        if s.state == State::Writing {
            if let Err(error) = s.flush_output() {
                if result.is_ok() {
                    result = Err(error);
                }
            }
        }
    };
    for cell in [&STDIN, &STDOUT, &STDERR] {
        cell.try_with(&mut flush);
    }
    OPEN_STREAMS.try_with(|head| {
        let mut p = *head;
        while !p.is_null() {
            // SAFETY: every pointer on the list is a live stream state, and no
            // handle is in the middle of a call (single thread, no re-entry).
            unsafe {
                flush(&mut *p);
                p = (*p).next;
            }
        }
    });
    result
}

/// The flush that [`crate::rt::exit`] performs. Errors cannot be reported any more.
pub(crate) fn flush_all_at_exit() {
    let _ = flush_all();
}

/// Implementation of [`crate::print!`].
#[doc(hidden)]
pub fn print_stdout(args: fmt::Arguments<'_>) {
    let _ = fmt::Write::write_fmt(&mut stdout(), args);
}

/// Collects one formatted message so that it reaches an unbuffered stream in a
/// single `write(2)`, unless it is longer than the buffer.
struct Batch {
    stream: Stream,
    buf: [u8; 1024],
    len: usize,
}

impl Batch {
    fn flush(&mut self) {
        let _ = self.stream.write(&self.buf[..self.len]);
        self.len = 0;
    }
}

impl fmt::Write for Batch {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        let mut bytes = s.as_bytes();
        while !bytes.is_empty() {
            if self.len == self.buf.len() {
                self.flush();
            }
            let take = bytes.len().min(self.buf.len() - self.len);
            self.buf[self.len..self.len + take].copy_from_slice(&bytes[..take]);
            self.len += take;
            bytes = &bytes[take..];
        }
        Ok(())
    }
}

/// Implementation of [`crate::eprint!`].
#[doc(hidden)]
pub fn print_stderr(args: fmt::Arguments<'_>) {
    let mut batch = Batch { stream: stderr(), buf: [0; 1024], len: 0 };
    let _ = fmt::Write::write_fmt(&mut batch, args);
    batch.flush();
}
