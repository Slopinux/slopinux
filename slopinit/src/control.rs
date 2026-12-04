//! PID 1 control socket (D-019): one request line per connection, one response, then
//! the connection is closed (the protocol is described in `protocol.rs`). The socket
//! is root-only; slopctl is the intended client.
//!
//! Requests are untrusted input. A request is collected in a fixed buffer and handled
//! as a C string: it ends at its first NUL byte.

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd, F_GETFL, F_SETFL, O_NONBLOCK};
use sloplibc::fs;
use sloplibc::socket::{self, AF_UNIX, SOCK_CLOEXEC, SOCK_NONBLOCK, SOCK_STREAM};

use crate::logfwd::slog;
use crate::protocol::{CONTROL_LINE_MAX, CONTROL_SOCKET};
use crate::service::{ServiceTable, PATH_MAX};
use crate::supervise;
use crate::text::{put, tokens, until_nul, Text};
use crate::util;

/// Connections served at the same time; more are closed at once.
pub const CONTROL_CLIENTS: usize = 8;

/// Largest response, terminator included.
const RESPONSE_MAX: usize = 16384;

const AVAILABLE_DIR: &[u8] = b"/etc/slop/services/available";
const ENABLED_DIR: &[u8] = b"/etc/slop/services/enabled";

/// What a client asked PID 1 to do with the machine.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Shutdown {
    PowerOff,
    Reboot,
}

struct Client {
    /// The connection, or -1 for a free slot.
    fd: Fd,
    /// Bytes of the request received so far.
    len: usize,
    input: [u8; CONTROL_LINE_MAX],
}

impl Client {
    const FREE: Client = Client { fd: -1, len: 0, input: [0; CONTROL_LINE_MAX] };

    /// Closes the connection and frees the slot.
    fn drop_connection(&mut self) {
        if self.fd >= 0 {
            let _ = fd::close(self.fd);
        }
        self.fd = -1;
        self.len = 0;
    }
}

/// The response being built. A piece is added whole or not at all: one that does not
/// fit in what is left of the buffer is left out.
type Response = Text<RESPONSE_MAX>;

macro_rules! out {
    ($response:expr, $($piece:expr),+ $(,)?) => {{
        let mark = $response.len();
        put!($response, $($piece),+);
        if $response.truncated() {
            $response.truncate(mark);
        }
    }};
}

pub struct Control {
    /// The listening socket, or -1.
    listener: Fd,
    clients: [Client; CONTROL_CLIENTS],
    /// Set by a POWEROFF or REBOOT request; the main loop takes it.
    pub shutdown_request: Option<Shutdown>,
}

impl Control {
    pub const fn new() -> Control {
        Control { listener: -1, clients: [Client::FREE; CONTROL_CLIENTS], shutdown_request: None }
    }

    /// Creates the socket. Returns its descriptor, or `None` on failure (already
    /// logged).
    pub fn init(&mut self) -> Option<Fd> {
        for client in self.clients.iter_mut() {
            client.fd = -1;
            client.len = 0;
        }
        if let Err(error) = util::mkdir_p(b"/run/slop") {
            slog!("slopinit: cannot create /run/slop: errno ", error.raw(), "\n");
            return None;
        }
        let _ = fs::unlink(CONTROL_SOCKET);
        let listener = match socket::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0) {
            Ok(listener) => listener,
            Err(error) => {
                slog!("slopinit: cannot create the control socket: errno ", error.raw(), "\n");
                return None;
            }
        };
        let ready = socket::bind_unix(listener, CONTROL_SOCKET)
            .and_then(|()| fs::chmod(CONTROL_SOCKET, 0o600))
            .and_then(|()| socket::listen(listener, 8));
        if let Err(error) = ready {
            slog!("slopinit: cannot set up the control socket: errno ", error.raw(), "\n");
            let _ = fd::close(listener);
            return None;
        }
        self.listener = listener;
        Some(listener)
    }

    /// The descriptors of the open client connections.
    pub fn client_fds(&self) -> impl Iterator<Item = Fd> + '_ {
        self.clients.iter().map(|client| client.fd).filter(|&fd| fd >= 0)
    }

    /// Accepts new connections and serves every client that has sent a whole line.
    pub fn handle(&mut self, table: &mut ServiceTable) {
        while self.listener >= 0 {
            let fd = match socket::accept4(self.listener, SOCK_CLOEXEC | SOCK_NONBLOCK) {
                Ok(fd) => fd,
                Err(Errno::EINTR) => continue,
                Err(_) => break,
            };
            match self.clients.iter_mut().find(|client| client.fd < 0) {
                Some(client) => {
                    client.fd = fd;
                    client.len = 0;
                }
                None => {
                    let _ = fd::close(fd);
                }
            }
        }

        for slot in 0..CONTROL_CLIENTS {
            self.receive(slot, table);
        }
    }

    /// Reads what the client in `slot` has sent and answers once a line is complete.
    fn receive(&mut self, slot: usize, table: &mut ServiceTable) {
        loop {
            let Some(client) = self.clients.get_mut(slot) else { return };
            if client.fd < 0 {
                return;
            }
            let mut buffer = [0u8; 128];
            match fd::read(client.fd, &mut buffer) {
                Ok(0) => {
                    client.drop_connection();
                    return;
                }
                Ok(got) => {
                    for &byte in buffer.get(..got).unwrap_or(&[]) {
                        // One byte stays free, as for a C string's terminator: a
                        // line that does not fit ends the connection unanswered.
                        if client.len.saturating_add(1) >= CONTROL_LINE_MAX {
                            client.drop_connection();
                            return;
                        }
                        let Some(target) = client.input.get_mut(client.len) else {
                            client.drop_connection();
                            return;
                        };
                        *target = byte;
                        client.len = client.len.saturating_add(1);
                        if byte == b'\n' {
                            self.answer(slot, table);
                            return;
                        }
                    }
                }
                Err(Errno::EINTR) => {}
                Err(Errno::EAGAIN) => return,
                Err(_) => {
                    client.drop_connection();
                    return;
                }
            }
        }
    }

    /// Handles the complete request line of the client in `slot`, sends the response
    /// and closes the connection.
    fn answer(&mut self, slot: usize, table: &mut ServiceTable) {
        let mut response = Response::new();
        let fd = {
            let Some(client) = self.clients.get(slot) else { return };
            // The request without its newline, up to its first NUL.
            let line = until_nul(client.input.get(..client.len.saturating_sub(1)).unwrap_or(&[]));
            slog!("slopinit: control command '", line, "'\n");
            self.shutdown_request = handle_command(table, line, &mut response).or(self.shutdown_request);
            client.fd
        };
        if response.is_empty() {
            out!(response, "ERR internal\n");
        }
        if let Ok(flags) = fd::fcntl(fd, F_GETFL, 0) {
            let _ = fd::fcntl(fd, F_SETFL, flags & !O_NONBLOCK);
        }
        let _ = fd::write_all(fd, response.as_bytes());
        if let Some(client) = self.clients.get_mut(slot) {
            client.drop_connection();
        }
    }

    /// Closes the listener and every client, and removes the socket.
    pub fn close(&mut self) {
        if self.listener >= 0 {
            let _ = fd::close(self.listener);
            self.listener = -1;
        }
        for client in self.clients.iter_mut() {
            if client.fd >= 0 {
                let _ = fd::close(client.fd);
                client.fd = -1;
            }
        }
        let _ = fs::unlink(CONTROL_SOCKET);
    }
}

/// Carries out one request and writes the response. Returns the shutdown the request
/// asked for, if any.
fn handle_command(table: &mut ServiceTable, line: &[u8], response: &mut Response) -> Option<Shutdown> {
    let mut words = tokens(line, b" \t\r");
    let Some(command) = words.next() else {
        out!(*response, "ERR empty command\n");
        return None;
    };
    let name = words.next();

    match command {
        b"LIST" => {
            out!(*response, "OK\n");
            for svc in table.units() {
                let enabled = if svc.enabled { "enabled" } else { "disabled" };
                out!(*response, svc.name, "\t", svc.state.name(), "\t", enabled, "\t", svc.pid, "\t", svc.description, "\n");
            }
            out!(*response, "END\n");
            return None;
        }
        b"POWEROFF" => {
            out!(*response, "OK\n");
            return Some(Shutdown::PowerOff);
        }
        b"REBOOT" => {
            out!(*response, "OK\n");
            return Some(Shutdown::Reboot);
        }
        _ => {}
    }
    let Some(name) = name.filter(|name| util::valid_name(name)) else {
        out!(*response, "ERR a valid service name is required\n");
        return None;
    };
    let Some(index) = table.find(name) else {
        out!(*response, "ERR unknown service\n");
        return None;
    };
    slog!("slopinit: control ", command, " ", name, "\n");
    match command {
        b"STATUS" => {
            if let Some(svc) = table.units().get(index) {
                let enabled = if svc.enabled { "yes" } else { "no" };
                out!(
                    *response,
                    "OK\nname=", svc.name,
                    "\nstate=", svc.state.name(),
                    "\nenabled=", enabled,
                    "\npid=", svc.pid,
                    "\nexit=", svc.exit_status,
                    "\ndescription=", svc.description,
                    "\nEND\n",
                );
            }
        }
        b"START" => match supervise::start_unit(table, index, true) {
            Ok(()) => out!(*response, "OK\n"),
            Err(_) => out!(*response, "ERR cannot start ", name, "\n"),
        },
        b"STOP" => match supervise::stop_unit(table, index) {
            Ok(()) => out!(*response, "OK\n"),
            Err(_) => out!(*response, "ERR cannot stop ", name, "\n"),
        },
        b"RESTART" => {
            let restarted =
                supervise::stop_unit(table, index).and_then(|()| supervise::start_unit(table, index, true));
            match restarted {
                Ok(()) => out!(*response, "OK\n"),
                Err(_) => out!(*response, "ERR cannot restart ", name, "\n"),
            }
        }
        b"ENABLE" => enable_unit(table, index, name, response),
        b"DISABLE" => disable_unit(table, index, name, response),
        _ => out!(*response, "ERR unknown command\n"),
    }
    None
}

/// `NAME.conf` in `directory`; `None` if the path does not fit.
fn unit_path(directory: &[u8], name: &[u8]) -> Option<Text<PATH_MAX>> {
    let mut path = Text::new();
    put!(path, directory, "/", name, ".conf");
    (!path.truncated()).then_some(path)
}

/// Links the unit from the enabled directory (or checks an existing link) and marks
/// it enabled.
fn enable_unit(table: &mut ServiceTable, index: usize, name: &[u8], response: &mut Response) {
    let mut expected = Text::<PATH_MAX>::new();
    put!(expected, "../available/", name, ".conf");
    let (Some(available), Some(enabled), false) =
        (unit_path(AVAILABLE_DIR, name), unit_path(ENABLED_DIR, name), expected.truncated())
    else {
        out!(*response, "ERR path too long\n");
        return;
    };
    if let Err(error) = fs::stat(available.as_bytes()) {
        out!(*response, "ERR available unit is missing: errno ", error.raw(), "\n");
        return;
    }
    match fs::lstat(enabled.as_bytes()) {
        Ok(st) => {
            if !st.is_symlink() {
                out!(*response, "ERR enabled entry is not a symlink\n");
                return;
            }
            let mut target = [0u8; PATH_MAX - 1];
            let target = match fs::readlink(enabled.as_bytes(), &mut target) {
                // A link that fills the buffer may have been cut short.
                Ok(len) if len < target.len() => target.get(..len).unwrap_or(&[]),
                _ => {
                    out!(*response, "ERR cannot read enabled symlink\n");
                    return;
                }
            };
            if target != expected.as_bytes() {
                out!(*response, "ERR enabled symlink has a wrong target\n");
                return;
            }
        }
        Err(Errno::ENOENT) => {
            if let Err(error) = fs::symlink(expected.as_bytes(), enabled.as_bytes()) {
                out!(*response, "ERR cannot create enabled symlink: errno ", error.raw(), "\n");
                return;
            }
        }
        Err(error) => {
            out!(*response, "ERR cannot inspect enabled path: errno ", error.raw(), "\n");
            return;
        }
    }
    if let Some(svc) = table.services.get_mut(index) {
        svc.enabled = true;
    }
    out!(*response, "OK\n");
}

/// Removes the unit's enabled link (a missing one is fine) and marks it disabled.
fn disable_unit(table: &mut ServiceTable, index: usize, name: &[u8], response: &mut Response) {
    let Some(enabled) = unit_path(ENABLED_DIR, name) else {
        out!(*response, "ERR path too long\n");
        return;
    };
    match fs::unlink(enabled.as_bytes()) {
        Ok(()) | Err(Errno::ENOENT) => {}
        Err(error) => {
            out!(*response, "ERR cannot remove enabled symlink: errno ", error.raw(), "\n");
            return;
        }
    }
    if let Some(svc) = table.services.get_mut(index) {
        svc.enabled = false;
    }
    out!(*response, "OK\n");
}
