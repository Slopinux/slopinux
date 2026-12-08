//! The byte stream under one HTTP request: plain TCP, or TLS 1.3 over TCP with the
//! sans-I/O client of `sloptls` (Stage 8 #13 part 5, D-119).
//!
//! [`TlsStream`] owns a non-blocking [`Socket`] and a [`sloptls::Client`] and moves
//! bytes between them; the caller ([`crate::http::Transfer`]) decides when, from its
//! `poll` readiness, and what the bytes mean. The rules that keep it from spinning or
//! stalling:
//!
//! - Output first: [`TlsStream::flush`] sends what the client queued (ClientHello,
//!   Finished, the request's records, alerts) until the socket would block;
//!   [`TlsStream::wants_output`] then asks for POLLOUT.
//! - Input: [`TlsStream::fill`] does at most one `recv` per call and passes the bytes
//!   to the client. The client may take fewer bytes than offered when decrypted data
//!   waits to be read (its back-pressure); the rest stays here and is passed again by
//!   [`TlsStream::read`] once that data was read. Nothing is received from the socket
//!   while such bytes wait, so this buffer never holds more than one `recv`.
//! - [`TlsStream::read`] returns decrypted data, [`Input::Wait`] when nothing is
//!   available without the socket, or [`Input::End`] after the server's close_notify.
//!   A transport that ended without close_notify, and every TLS failure, come back as
//!   [`StreamError::Tls`] after the data authenticated before it (the client's three
//!   outcomes, docs/sloptls/README.md §10.3); what that means for the response is the HTTP
//!   layer's single decision (`http::judge_tls_end`).
//! - A readable socket that yields no plaintext (handshake records, tickets, a partial
//!   record) gives [`Input::Wait`]; `poll` wakes the caller again only when more bytes
//!   arrive, so the loop neither spins nor waits for data it already holds.
//!
//! Every byte handed to the caller is authenticated plaintext from the TLS client;
//! nothing the socket delivered is ever passed on directly.
//!
//! Dropping a [`TlsStream`] ends the connection in order (close_notify, or
//! user_canceled during the handshake, sent without blocking if the socket takes it),
//! wipes the client's buffers (its `Drop`) and closes the socket.

use alloc::vec::Vec;

use sloplibc::net as c;
use sloptls::{Client, Config, Status, TlsError};

use crate::fs::Fd;
use crate::net;

/// A non-blocking byte stream (a TCP socket; a fake one in the tests).
pub trait Socket {
    /// Sends a prefix of `bytes`: `Ok(Some(n))` bytes sent, `Ok(None)` if it would
    /// block, or the errno.
    fn send(&mut self, bytes: &[u8]) -> Result<Option<usize>, i32>;
    /// Receives into `buffer`: `Ok(Some(n))` bytes (0 at the end of the stream),
    /// `Ok(None)` if it would block, or the errno.
    fn recv(&mut self, buffer: &mut [u8]) -> Result<Option<usize>, i32>;
}

impl Socket for Fd {
    fn send(&mut self, bytes: &[u8]) -> Result<Option<usize>, i32> {
        if bytes.is_empty() {
            return Ok(Some(0));
        }
        match net::send(self, bytes)? {
            0 => Ok(None),
            n => Ok(Some(n)),
        }
    }

    fn recv(&mut self, buffer: &mut [u8]) -> Result<Option<usize>, i32> {
        net::recv(self, buffer)
    }
}

/// Why a stream operation failed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum StreamError {
    /// `send` or `recv` failed with this errno.
    Io(i32),
    /// The TLS connection failed, or the transport ended without close_notify
    /// ([`TlsError::Truncated`]).
    Tls(TlsError),
}

/// What [`TlsStream::read`] produced.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Input {
    /// This many bytes of authenticated plaintext.
    Data(usize),
    /// Nothing more without new bytes from the socket.
    Wait,
    /// The server closed with close_notify; every byte it sent was delivered.
    End,
}

/// A TLS 1.3 client connection over a [`Socket`].
pub struct TlsStream<S: Socket> {
    socket: S,
    client: Client,
    /// Received bytes the client did not take yet (its back-pressure).
    pending: Vec<u8>,
    /// The socket reported the end of the stream (and the client was told).
    eof: bool,
    /// Bytes sent and received on the socket so far (for the idle limit).
    activity: u64,
}

impl<S: Socket> TlsStream<S> {
    /// Starts a connection over a connected socket: the client draws its random
    /// values from the kernel and queues the ClientHello. Only [`TlsError::Random`]
    /// can fail here (the socket is then closed by dropping it).
    pub fn new(socket: S, config: Config) -> Result<TlsStream<S>, TlsError> {
        let client = Client::new(config)?;
        Ok(TlsStream { socket, client, pending: Vec::new(), eof: false, activity: 0 })
    }

    /// The TLS client, for its state (`status`, `negotiated`, `delivered`, ...).
    pub fn client(&self) -> &Client {
        &self.client
    }

    /// Bytes sent and received on the socket so far.
    pub fn activity(&self) -> u64 {
        self.activity
    }

    /// Whether TLS output waits to be sent (wait for POLLOUT).
    pub fn wants_output(&self) -> bool {
        !self.client.output().is_empty()
    }

    /// Whether reading from the socket can make progress (wait for POLLIN): the end
    /// of the stream was not seen, no received bytes wait for the client, and the
    /// connection has not failed or been closed by the server.
    pub fn wants_input(&self) -> bool {
        !self.eof
            && self.pending.is_empty()
            && !self.client.is_read_closed()
            && self.client.status() != Status::Failed
    }

    /// The `poll` events for the current state; `input`: the caller wants to read.
    pub fn events(&self, input: bool) -> i16 {
        let mut events = 0;
        if self.wants_output() {
            events |= c::POLLOUT;
        }
        if input && self.wants_input() {
            events |= c::POLLIN;
        }
        events
    }

    /// Sends queued TLS output until the socket would block. `Ok(true)` when nothing
    /// is left to send.
    pub fn flush(&mut self) -> Result<bool, StreamError> {
        while !self.client.output().is_empty() {
            match self.socket.send(self.client.output()) {
                Ok(Some(0)) | Ok(None) => return Ok(false),
                Ok(Some(n)) => {
                    let n = n.min(self.client.output().len());
                    self.client.consume_output(n);
                    self.activity = self.activity.saturating_add(n as u64);
                }
                Err(errno) => return Err(StreamError::Io(errno)),
            }
        }
        Ok(true)
    }

    /// Receives from the socket once (unless received bytes still wait for the
    /// client, or the stream ended) and passes the bytes to the client; at the end of
    /// the stream tells the client ([`Client::receive_eof`]). A TLS failure is kept by
    /// the client and reported by [`TlsStream::read`] after the data before it, or by
    /// [`TlsStream::handshake`]. `scratch` is the `recv` buffer.
    pub fn fill(&mut self, scratch: &mut [u8]) -> Result<(), StreamError> {
        if self.eof || !self.pending.is_empty() || scratch.is_empty() || self.client.status() == Status::Failed {
            return Ok(());
        }
        let Some(n) = self.socket.recv(scratch).map_err(StreamError::Io)? else {
            return Ok(());
        };
        if n == 0 {
            self.eof = true;
            // The outcome (close_notify seen, Truncated, or a buffered record's
            // error) stays in the client; `read` reports it after the data.
            let _ = self.client.receive_eof();
            return Ok(());
        }
        let n = n.min(scratch.len());
        self.activity = self.activity.saturating_add(n as u64);
        self.give(&scratch[..n]);
        Ok(())
    }

    /// Passes received bytes to the client and keeps what it did not take.
    fn give(&mut self, bytes: &[u8]) {
        match self.client.receive(bytes) {
            Ok(taken) if taken < bytes.len() => self.pending.extend_from_slice(&bytes[taken..]),
            Ok(_) => {}
            // The client keeps the error; the bytes after it no longer matter.
            Err(_) => self.pending.clear(),
        }
    }

    /// Passes the bytes that wait here to the client again. `false` if it took none.
    fn give_pending(&mut self) -> bool {
        match self.client.receive(&self.pending) {
            Ok(0) => false,
            Ok(taken) => {
                self.pending.drain(..taken);
                true
            }
            Err(_) => {
                self.pending.clear();
                true
            }
        }
    }

    /// One step of the handshake: sends what is queued, receives once, sends the
    /// client's answer. `Ok(true)` once the handshake is complete: the server's
    /// certificate chain was validated for the configured name, its CertificateVerify
    /// and Finished verified (the client's own Finished may still be queued; it goes
    /// out before any application data).
    ///
    /// A TLS failure the client recorded wins over any socket error of this step:
    /// after a refused certificate, for example, sending the alert may meet a reset,
    /// and the certificate failure, not the reset, is what failed (the maintainer's P2
    /// of 2026-12-07). Sending that alert is best effort.
    pub fn handshake(&mut self, scratch: &mut [u8]) -> Result<bool, StreamError> {
        let mut socket = self.flush().err();
        if self.client.status() == Status::Handshaking {
            // Received bytes may hold the server's failure even when sending failed.
            if let Err(e) = self.fill(scratch) {
                socket = socket.or(Some(e));
            }
            // Bytes the client left over can only follow the end of the handshake
            // (decrypted data waits); `read` passes them on.
            if let Err(e) = self.flush() {
                socket = socket.or(Some(e));
            }
        }
        match (self.client.status(), socket) {
            (Status::Failed, _) => {
                let _ = self.flush();
                Err(StreamError::Tls(self.client.error().unwrap_or(TlsError::NotReady)))
            }
            (_, Some(e)) => Err(e),
            (Status::Connected, None) => Ok(true),
            (Status::Handshaking, None) => Ok(false),
        }
    }

    /// Encrypts application data (only once connected) and sends what the socket
    /// takes; returns how much was taken (0 while the TLS output is full).
    pub fn write(&mut self, data: &[u8]) -> Result<usize, StreamError> {
        let n = self.client.write(data).map_err(StreamError::Tls)?;
        self.flush()?;
        Ok(n)
    }

    /// Decrypted application data into `out`, from what was already received (it
    /// never touches the socket: call [`TlsStream::fill`] for that).
    pub fn read(&mut self, out: &mut [u8]) -> Result<Input, StreamError> {
        loop {
            match self.client.read(out) {
                Ok(0) => {}
                Ok(n) => return Ok(Input::Data(n)),
                Err(e) => return Err(StreamError::Tls(e)),
            }
            if self.client.is_read_closed() {
                return Ok(Input::End);
            }
            // Bytes the client refused while data waited: it takes them now, or
            // there is nothing to do until the socket brings more.
            if self.pending.is_empty() || !self.give_pending() {
                return Ok(Input::Wait);
            }
        }
    }

    /// Ends this side: close_notify after the handshake, user_canceled and
    /// close_notify during it (the connection then fails with `Canceled`). Queued
    /// only; [`TlsStream::flush`] sends it.
    pub fn close(&mut self) {
        self.client.close();
    }
}

impl<S: Socket> Drop for TlsStream<S> {
    /// Closes in order on every path: queues close_notify (or user_canceled) unless
    /// the connection already failed or closed, and sends the queued output once
    /// without blocking. Then the fields are dropped: the socket is closed and the
    /// client wipes its buffers.
    fn drop(&mut self) {
        if self.client.status() != Status::Failed && !self.client.is_write_closed() {
            self.client.close();
        }
        let _ = self.flush();
    }
}

/// The connection of one request. The TLS state (about 1.4 KiB before its buffers)
/// is boxed so that a plain connection stays small.
pub enum Stream {
    Plain(Fd),
    Tls(alloc::boxed::Box<TlsStream<Fd>>),
}

impl Stream {
    /// The socket's descriptor.
    pub fn fd(&self) -> i32 {
        match self {
            Stream::Plain(fd) => fd.0,
            Stream::Tls(tls) => tls.socket.0,
        }
    }
}
