//! Unix sockets and poll (D-019). Socket paths are relative to the current directory:
//! a fresh directory under build/ on the host, the writable root in QEMU.

use sloplibc::fd;
use sloplibc::fs;
use sloplibc::poll::{self, PollFd, POLLHUP, POLLIN, POLLNVAL, POLLOUT};
use sloplibc::socket::{
    self, AF_UNIX, MSG_NOSIGNAL, SHUT_WR, SOCK_CLOEXEC, SOCK_DGRAM, SOCK_NONBLOCK, SOCK_STREAM,
    UNIX_PATH_MAX,
};
use sloplibc::Errno;

use crate::harness::{expect, fail_fmt, is_err};

const SOCK_PATH: &[u8] = b"slop-sock-test";
const SOCK_MISSING: &[u8] = b"slop-sock-missing";

fn test_socketpair() {
    let mut buf = [0u8; 8];

    let pair = socket::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    expect(pair.is_ok(), "socketpair creates a pair");
    let Ok([a, b]) = pair else {
        return;
    };
    expect(
        fd::fcntl(a, fd::F_GETFD, 0) == Ok(fd::FD_CLOEXEC) && fd::fcntl(b, fd::F_GETFD, 0) == Ok(fd::FD_CLOEXEC),
        "SOCK_CLOEXEC applies to both ends",
    );

    expect(socket::send(a, b"abc", MSG_NOSIGNAL) == Ok(3), "send writes to the pair");
    let mut fds = [PollFd::new(b, POLLIN)];
    expect(poll::poll(&mut fds, 1000) == Ok(1), "poll sees data on the pair");
    expect(fds[0].revents & POLLIN != 0, "poll reports POLLIN on the pair");
    expect(socket::recv(b, &mut buf, 0) == Ok(3), "recv reads from the pair");
    expect(&buf[..3] == b"abc", "recv returns the sent bytes");

    let mut fds = [PollFd::new(b, POLLIN)];
    expect(poll::poll(&mut fds, 0) == Ok(0), "poll with no data and zero timeout times out");
    expect(fds[0].revents == 0, "a timed-out poll reports no events");

    // Several descriptors at once: only the ready ones are counted.
    let mut fds = [PollFd::new(a, POLLOUT), PollFd::new(b, POLLIN), PollFd::new(-1, POLLIN)];
    expect(poll::poll(&mut fds, 0) == Ok(1), "poll counts only the ready descriptors");
    expect(
        fds[0].revents & POLLOUT != 0 && fds[1].revents == 0 && fds[2].revents == 0,
        "poll reports per descriptor and ignores a negative fd",
    );

    expect(socket::shutdown(a, SHUT_WR).is_ok(), "shutdown closes the write side");
    expect(socket::recv(b, &mut buf, 0) == Ok(0), "recv reports EOF after shutdown");
    expect(
        is_err(socket::send(a, b"x", MSG_NOSIGNAL), Errno::EPIPE),
        "send after shutdown fails with EPIPE (MSG_NOSIGNAL: no SIGPIPE)",
    );

    expect(fd::close(a).is_ok(), "close the first pair fd");
    let mut fds = [PollFd::new(b, POLLIN)];
    expect(
        poll::poll(&mut fds, 0) == Ok(1) && fds[0].revents & POLLHUP != 0,
        "poll reports POLLHUP when the peer is gone",
    );
    expect(fd::close(b).is_ok(), "close the second pair fd");
    let mut fds = [PollFd::new(b, POLLIN)];
    expect(
        poll::poll(&mut fds, 0) == Ok(1) && fds[0].revents & POLLNVAL != 0,
        "poll reports POLLNVAL for a closed descriptor",
    );

    // Datagram pairs keep message boundaries.
    if let Ok([x, y]) = socket::socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0) {
        let sent = socket::send(x, b"one", 0) == Ok(3) && socket::send(x, b"three", 0) == Ok(5);
        expect(sent, "send two datagrams");
        expect(
            socket::recv(y, &mut buf, 0) == Ok(3) && &buf[..3] == b"one",
            "recv returns the first datagram alone",
        );
        expect(
            socket::recv(y, &mut buf, 0) == Ok(5) && &buf[..5] == b"three",
            "recv returns the second datagram",
        );
        let _ = fd::close(x);
        let _ = fd::close(y);
    } else {
        expect(false, "socketpair of datagram sockets");
    }
}

fn test_named_socket() {
    let mut buf = [0u8; 8];

    let _ = fs::unlink(SOCK_PATH);
    let _ = fs::unlink(SOCK_MISSING);

    let server = socket::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    expect(server.is_ok(), "socket creates a Unix stream socket");
    let Ok(server) = server else {
        return;
    };
    if socket::bind_unix(server, SOCK_PATH).is_err() {
        expect(false, "bind creates the socket path");
        let _ = fd::close(server);
        return;
    }
    expect(fs::lstat(SOCK_PATH).is_ok_and(|st| st.is_socket()), "bind creates a socket file");
    if socket::listen(server, 4).is_err() {
        expect(false, "listen starts the backlog");
        let _ = fd::close(server);
        return;
    }

    if let Ok(extra) = socket::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0) {
        expect(
            is_err(socket::bind_unix(extra, SOCK_PATH), Errno::EADDRINUSE),
            "binding the same path twice fails with EADDRINUSE",
        );
        let _ = fd::close(extra);
    } else {
        expect(false, "socket creates a second socket");
    }

    let client = socket::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    expect(client.is_ok(), "socket creates a client");
    if let Ok(client) = client {
        expect(socket::connect_unix(client, SOCK_PATH).is_ok(), "connect reaches the listening socket");
        let accepted = socket::accept4(server, SOCK_CLOEXEC);
        expect(accepted.is_ok(), "accept4 returns the connection");
        if let Ok(accepted) = accepted {
            expect(
                fd::fcntl(accepted, fd::F_GETFD, 0) == Ok(fd::FD_CLOEXEC),
                "accept4 applies SOCK_CLOEXEC",
            );
            expect(socket::send(client, b"hi", MSG_NOSIGNAL) == Ok(2), "client sends");
            expect(
                socket::recv(accepted, &mut buf, 0) == Ok(2) && &buf[..2] == b"hi",
                "server receives the bytes",
            );
            expect(socket::send(accepted, b"back", MSG_NOSIGNAL) == Ok(4), "server answers");
            expect(
                fd::read(client, &mut buf) == Ok(4) && &buf[..4] == b"back",
                "a socket is also readable with read",
            );
            expect(fd::close(accepted).is_ok(), "close the accepted fd");
        }
        expect(fd::close(client).is_ok(), "close the client fd");
    }

    // A second connection through plain accept.
    if let Ok(client) = socket::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0) {
        expect(socket::connect_unix(client, SOCK_PATH).is_ok(), "connect a second client");
        let accepted = socket::accept(server);
        expect(
            accepted.is_ok_and(|fd| fd::fcntl(fd, fd::F_GETFD, 0) == Ok(0)),
            "accept returns a connection without FD_CLOEXEC",
        );
        if let Ok(accepted) = accepted {
            let _ = fd::close(accepted);
        }
        let _ = fd::close(client);
    }

    // With nothing pending, a non-blocking accept reports EAGAIN.
    let flags = fd::fcntl(server, fd::F_GETFL, 0).unwrap_or(0);
    if fd::fcntl(server, fd::F_SETFL, flags | fd::O_NONBLOCK).is_ok() {
        expect(
            is_err(socket::accept4(server, SOCK_CLOEXEC | SOCK_NONBLOCK), Errno::EAGAIN),
            "a non-blocking accept with no connection fails with EAGAIN",
        );
    }

    let _ = fd::close(server);
    expect(fs::unlink(SOCK_PATH).is_ok(), "unlink removes the socket path");

    let client = socket::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    expect(client.is_ok(), "socket creates a client for the missing path");
    if let Ok(client) = client {
        expect(
            is_err(socket::connect_unix(client, SOCK_MISSING), Errno::ENOENT),
            "connect to a missing Unix path fails with ENOENT",
        );
        // What sloplibc checks before the kernel sees the address.
        let long = [b'p'; UNIX_PATH_MAX];
        expect(
            is_err(socket::connect_unix(client, &long), Errno::ENAMETOOLONG),
            "a path of UNIX_PATH_MAX bytes fails with ENAMETOOLONG",
        );
        expect(
            is_err(socket::connect_unix(client, &long[..UNIX_PATH_MAX - 1]), Errno::ENOENT),
            "a path of UNIX_PATH_MAX - 1 bytes reaches the kernel",
        );
        expect(
            is_err(socket::connect_unix(client, b""), Errno::EINVAL),
            "an empty path fails with EINVAL",
        );
        expect(
            is_err(socket::bind_unix(client, b"slop\0sock"), Errno::EINVAL),
            "a path with a NUL byte fails with EINVAL",
        );
        let _ = fd::close(client);
    }

    let unknown = socket::socket(-1, SOCK_STREAM, 0);
    if let Ok(fd) = unknown {
        let _ = fd::close(fd);
    }
    if !is_err(unknown, Errno::EAFNOSUPPORT) {
        fail_fmt(format_args!("socket of an unknown family fails with EAFNOSUPPORT (got {:?})", unknown));
    }
    expect(is_err(socket::listen(-1, 1), Errno::EBADF), "listen on fd -1 fails with EBADF");
    if let Ok([reader, writer]) = fd::pipe2(fd::O_CLOEXEC) {
        expect(
            is_err(socket::send(writer, b"x", MSG_NOSIGNAL), Errno::ENOTSOCK),
            "send on a pipe fails with ENOTSOCK",
        );
        let _ = fd::close(reader);
        let _ = fd::close(writer);
    }
}

pub fn run() {
    test_socketpair();
    test_named_socket();
}
