//! sloplogd: the in-memory journal daemon (D-019). It accepts framed records from
//! slopinit and answers snapshot queries from sloplog. It is an ordinary service, not
//! part of PID 1; a restart loses the volatile ring.
//!
//! All state (the ring and the ingest connection's buffers) is one static table, so
//! the daemon never allocates after it has read its environment: what clients send
//! cannot make it run out of memory. Signals keep their default actions; SIGTERM ends
//! the daemon.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::vec::Vec;
use core::fmt::Write;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd};
use sloplibc::global::Global;
use sloplibc::poll::{poll, PollFd, POLLIN};
use sloplibc::signal::{sigprocmask, SigSet, SIG_SETMASK};
use sloplibc::socket::{self, AF_UNIX, SOCK_CLOEXEC, SOCK_NONBLOCK, SOCK_STREAM};
use sloplibc::{env, eprintln, fs, io, println};

// Shared with sloplog and slopinit, each of which uses a different subset.
#[allow(dead_code)]
#[path = "../protocol.rs"]
mod protocol;
#[path = "../logd/ingest.rs"]
mod ingest;
#[path = "../logd/query.rs"]
mod query;
#[path = "../logd/ring.rs"]
mod ring;

use ingest::Ingest;
use protocol::{socket_path, LineBuf, INGEST_NAME, QUERY_NAME, SOCKET_DIR, SOCKET_DIR_ENV};
use ring::Ring;

sloplibc::entry!(main);

struct Daemon {
    ring: Ring,
    ingest: Ingest,
}

static DAEMON: Global<Daemon> = Global::new(Daemon { ring: Ring::new(), ingest: Ingest::new() });

/// Reports that the socket directory cannot be created, with the path's raw bytes
/// (it need not be UTF-8), in one write.
fn report_dir_error(dir: &[u8], error: Errno) {
    let mut message = Vec::new();
    message.extend_from_slice(b"sloplogd: cannot create ");
    message.extend_from_slice(dir);
    let mut suffix = LineBuf::<32>::new();
    let _ = writeln!(suffix, ": errno {}", error.raw());
    message.extend_from_slice(suffix.get().unwrap_or_default());
    let _ = fd::write_all(fd::STDERR, &message);
}

/// Creates a listening socket at `path` (mode 0600 through the caller's umask and an
/// explicit chmod), replacing a stale socket file. Every failed call records its
/// error in `last_error`: the daemon reports the error of the last failed call, as
/// it always has, which is not necessarily the one that made the listener fail.
fn make_listener(path: &[u8], last_error: &mut Errno) -> Option<Fd> {
    if let Err(error) = fs::unlink(path) {
        *last_error = error;
    }
    let fd = match socket::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0) {
        Ok(fd) => fd,
        Err(error) => {
            *last_error = error;
            return None;
        }
    };
    let result = socket::bind_unix(fd, path)
        .and_then(|()| fs::chmod(path, 0o600))
        .and_then(|()| socket::listen(fd, 8));
    match result {
        Ok(()) => Some(fd),
        Err(error) => {
            *last_error = error;
            let _ = fd::close(fd);
            None
        }
    }
}

fn main() -> i32 {
    let dir = env::get(SOCKET_DIR_ENV).unwrap_or_else(|| SOCKET_DIR.to_vec());

    // Start with no signal blocked, whatever the parent left.
    let _ = sigprocmask(SIG_SETMASK, Some(&SigSet::empty()));
    match fs::mkdir(&dir, 0o755) {
        Ok(()) | Err(Errno::EEXIST) => {}
        Err(error) => {
            report_dir_error(&dir, error);
            return 1;
        }
    }
    let (Some(ingest_path), Some(query_path)) =
        (socket_path(&dir, INGEST_NAME), socket_path(&dir, QUERY_NAME))
    else {
        eprintln!("sloplogd: socket path too long");
        return 1;
    };

    // Errors of failed calls, latest last (see make_listener).
    let mut last_error = Errno(0);
    fs::umask(0o077);
    let ingest_listener = make_listener(&ingest_path, &mut last_error);
    let query_listener = make_listener(&query_path, &mut last_error);
    fs::umask(0o022);
    let (Some(ingest_listener), Some(query_listener)) = (ingest_listener, query_listener) else {
        eprintln!("sloplogd: cannot bind sockets: errno {}", last_error.raw());
        return 1;
    };
    println!("sloplogd: ready");
    let _ = io::stdout().flush();

    let mut daemon = DAEMON.borrow_mut();
    let Daemon { ring, ingest } = &mut *daemon;
    loop {
        // While a writer is connected, its socket takes the listener's slot: further
        // writers wait in the backlog.
        let first = if ingest.fd >= 0 { ingest.fd } else { ingest_listener };
        let mut fds = [PollFd::new(first, POLLIN), PollFd::new(query_listener, POLLIN)];
        match poll(&mut fds, -1) {
            Ok(_) => {}
            Err(Errno::EINTR) => continue,
            Err(error) => {
                eprintln!("sloplogd: poll failed: errno {}", error.raw());
                return 1;
            }
        }
        if fds[1].revents & POLLIN != 0 {
            if let Ok(fd) = socket::accept(query_listener) {
                query::handle(fd, ring);
            }
        }
        if fds[0].fd == ingest.fd && fds[0].revents != 0 {
            ingest.read(ring);
        } else if fds[0].revents & POLLIN != 0 {
            if let Ok(fd) = socket::accept4(ingest_listener, SOCK_CLOEXEC | SOCK_NONBLOCK) {
                ingest.connect(fd);
            }
        }
    }
}
