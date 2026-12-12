//! The TLS side of a [`Transfer`] (Stage 8 #13 part 5, D-119): the words for TLS
//! failures, the one decision about how a TLS connection may end ([`judge_tls_end`]),
//! receiving over TLS, and the closing wait after a complete response. A child module
//! of `http`, so it works on the transfer's own fields; its public items are
//! re-exported from `crate::http`.

use alloc::string::String;

use sloptls::{AlertDescription, ErrorKind, Position, Reason, TlsError};

use super::{Error, Phase, Progress, Transfer};
use crate::net::Resolver;
use crate::transport::{Input, Socket, Stream, StreamError, TlsStream};

/// After a response over TLS that is complete by its own framing: the longest wait
/// for the server's close_notify or the end of the connection (also bounded by the
/// idle limit), D-119.
pub const TLS_CLOSE_WAIT_MS: u64 = 2_000;

/// The text for a TLS failure, in words a user can act on (D-119).
pub fn tls_text(error: &TlsError, handshake: bool) -> String {
    use ErrorKind as K;
    match error {
        TlsError::Certificate(e) => match e.kind {
            K::UnknownIssuer => String::from(
                "unknown CA: the server's certificate is not issued by a trusted certificate authority (check the CA file)",
            ),
            K::HostNameMismatch => String::from("the server's certificate does not match the host name"),
            K::NoSubjectAltName => String::from("the server's certificate names no host (no subjectAltName)"),
            // D-120: a certificate of the user's CA file, not one the server sent.
            K::Expired if e.position == Position::Anchor => {
                String::from("a CA certificate of the CA file has expired (a new CA file is needed)")
            }
            K::NotYetValid if e.position == Position::Anchor => {
                String::from("a CA certificate of the CA file is not yet valid (check the system clock)")
            }
            K::Expired => String::from("the server's certificate has expired"),
            K::NotYetValid => {
                String::from("the server's certificate is not yet valid (check the system clock)")
            }
            kind => alloc::format!("the server's certificate was refused: {}", kind.message()),
        },
        TlsError::Fatal(Reason::OldVersion) | TlsError::PeerAlert(70) => {
            String::from("the server does not support TLS 1.3 (only TLS 1.3 is accepted)")
        }
        TlsError::PeerAlert(code) => alloc::format!(
            "the server ended the TLS connection with the alert {} ({})",
            AlertDescription::name_of(*code),
            code
        ),
        TlsError::Truncated if handshake => String::from("the server closed the connection during the TLS handshake"),
        TlsError::Truncated => String::from(
            "the connection ended without a TLS close_notify before the response was complete (possible truncation)",
        ),
        TlsError::Random => String::from("the system random source failed"),
        other => match other.alert() {
            Some(alert) => alloc::format!("TLS error: {} (alert {} sent)", other.message(), AlertDescription::name_of(alert.code())),
            None => alloc::format!("TLS error: {}", other.message()),
        },
    }
}

/// How a TLS connection ended, for [`judge_tls_end`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TlsEnd {
    /// The server sent close_notify.
    CloseNotify,
    /// The transport ended (TCP close) without close_notify.
    Truncated,
    /// `recv` or `send` failed with this errno (for example a reset).
    Reset(i32),
    /// The TLS client failed (any other [`TlsError`]).
    Failed(TlsError),
}

/// The one decision about the end of a TLS connection (D-119; the owners' answer of
/// 2026-12-07 to question 1). `complete`: the response is complete by its own
/// framing: `Content-Length` bytes or the last chunk and the end of the trailer
/// section were delivered as authenticated plaintext. A close-delimited body is
/// never complete before close_notify.
///
/// - close_notify: a proper end (the response parser then judges the framing).
/// - A transport end without close_notify or a reset: accepted only after a complete
///   response; otherwise the response may be truncated and the attempt fails (a cut
///   that keeps its authenticated bytes for `Range`).
/// - Silence is not an end judged here: before a complete response the idle limit
///   applies; after it, the closing wait just runs out (`finish_closing(None)`).
/// - Any other TLS failure fails the attempt, also after a complete response
///   (the agent's reading of the answer, D-119: it covers a missing close_notify,
///   not an authentication failure).
pub fn judge_tls_end(complete: bool, end: TlsEnd) -> Result<(), Error> {
    match end {
        TlsEnd::CloseNotify => Ok(()),
        TlsEnd::Truncated | TlsEnd::Reset(_) if complete => Ok(()),
        TlsEnd::Truncated => Err(Error::Tls { error: TlsError::Truncated, handshake: false }),
        TlsEnd::Reset(errno) => Err(Error::Io(errno)),
        TlsEnd::Failed(error) => Err(Error::Tls { error, handshake: false }),
    }
}

impl Transfer {
    /// Receives over TLS: one `recv` (if `fill`), then every byte of plaintext the
    /// TLS client holds, until it has none, the response is complete or a redirect
    /// or restart replaced the connection. The end of the connection is judged by
    /// [`judge_tls_end`].
    pub(super) fn receive_tls(&mut self, now: u64, buffer: &mut [u8], resolver: &mut Resolver, fill: bool) -> Result<Progress, Error> {
        if buffer.len() < 2 {
            return Err(Error::Invalid("receive buffer too small"));
        }
        let (scratch, out) = buffer.split_at_mut(buffer.len() / 2);
        let mut progress = Progress::default();
        // A socket error of this step is reported only after what the client already
        // holds was read: data and a TLS failure received before it come first.
        let mut socket = None;
        if let Some(Stream::Tls(tls)) = self.stream.as_mut() {
            let before = tls.activity();
            if fill {
                let sent = tls.flush();
                let filled = tls.fill(scratch);
                socket = sent.and(filled).err();
            }
            if tls.activity() != before {
                self.phase_deadline = now.saturating_add(u64::from(self.limits.idle_ms));
            }
        }
        while self.phase == Phase::Receiving {
            let Some(Stream::Tls(tls)) = self.stream.as_mut() else { break };
            let input = tls.read(out);
            match input {
                Ok(Input::Data(n)) => {
                    let step = self.feed_and_flush(n, out, resolver, now)?;
                    progress.wrote |= step.wrote;
                    progress.redirected |= step.redirected;
                    progress.complete |= step.complete;
                }
                Ok(Input::Wait) => break,
                Ok(Input::End) => {
                    // close_notify: the server says the response ends here.
                    judge_tls_end(self.parser.is_done(), TlsEnd::CloseNotify)?;
                    self.parser.finish().map_err(Error::Protocol)?;
                    let mut done = self.complete(true)?;
                    done.wrote |= progress.wrote;
                    return Ok(done);
                }
                Err(error) => {
                    // The response is not complete here (a complete one moved the
                    // transfer to Closing), so this is an error; were it complete,
                    // the judgement would accept it as such.
                    judge_tls_end(self.parser.is_done(), end_of(error))?;
                    let mut done = self.complete(false)?;
                    done.wrote |= progress.wrote;
                    return Ok(done);
                }
            }
        }
        if let (Some(error), Phase::Receiving) = (socket, self.phase) {
            // A reset before the response is complete is a cut (`Error::Io`).
            judge_tls_end(self.parser.is_done(), end_of(error))?;
        }
        Ok(progress)
    }

    /// The end of a response that is complete by its framing (`Content-Length` or
    /// the last chunk), or a 416 that completes the file. Plain HTTP is done; TLS
    /// first sends close_notify, takes what the TLS client already holds (the
    /// server's close_notify may have arrived with the last data), and otherwise
    /// waits for the end of the connection.
    pub(super) fn message_done(&mut self, now: u64) -> Result<Progress, Error> {
        if !matches!(self.stream, Some(Stream::Tls(_))) {
            return self.complete(false);
        }
        self.flush()?;
        self.phase = Phase::Closing;
        self.phase_deadline = now.saturating_add(TLS_CLOSE_WAIT_MS.min(u64::from(self.limits.idle_ms)));
        let Some(Stream::Tls(tls)) = self.stream.as_mut() else {
            return Ok(Progress::default());
        };
        tls.close();
        // A send error shows again (or the end) in the closing step.
        let _ = tls.flush();
        // Plaintext after the response is dropped; this bounds only the steps.
        let mut out = [0u8; 1024];
        match drain(tls, &mut out) {
            Drained::More => Ok(Progress::default()),
            Drained::Quiet => self.finish_closing(None),
            Drained::End(end) => self.finish_closing(Some(end)),
        }
    }

    /// One step while closing: send the rest of close_notify, read and drop what
    /// follows, and judge the end once it comes.
    pub(super) fn closing_step(&mut self, now: u64, buffer: &mut [u8]) -> Result<Progress, Error> {
        if now >= self.deadline() {
            return self.finish_closing(None);
        }
        if buffer.len() < 2 {
            return Err(Error::Invalid("receive buffer too small"));
        }
        let (scratch, out) = buffer.split_at_mut(buffer.len() / 2);
        let drained = match self.stream.as_mut() {
            Some(Stream::Tls(tls)) => {
                // Sending the rest of close_notify is best effort; a socket error is
                // the end only if what was already received shows nothing more
                // specific (a fatal alert or a record that fails authentication).
                let sent = tls.flush();
                let filled = tls.fill(scratch);
                match (drain(tls, out), sent.and(filled)) {
                    (Drained::End(end), _) => Drained::End(end),
                    (_, Err(error)) => Drained::End(end_of(error)),
                    (drained, Ok(_)) => drained,
                }
            }
            _ => Drained::Quiet,
        };
        match drained {
            Drained::More => Ok(Progress::default()),
            Drained::Quiet => self.finish_closing(None),
            Drained::End(end) => self.finish_closing(Some(end)),
        }
    }

    /// The end of the closing wait. `None`: nothing more came (the wait ran out, or
    /// nothing can arrive): silence after a complete response needs no judgement,
    /// nothing ended the connection badly. Otherwise [`judge_tls_end`] with the
    /// response complete.
    pub(super) fn finish_closing(&mut self, end: Option<TlsEnd>) -> Result<Progress, Error> {
        if let Some(end) = end {
            judge_tls_end(true, end)?;
        }
        self.complete(false)
    }
}

/// What reading on after a complete response found.
enum Drained {
    /// Nothing yet; more may arrive on the socket.
    More,
    /// Nothing, and nothing more can arrive.
    Quiet,
    /// The connection ended so.
    End(TlsEnd),
}

/// Reads and drops whatever the TLS client holds after the complete response (it
/// never receives from the socket): bounded by what the client buffered.
fn drain<S: Socket>(tls: &mut TlsStream<S>, out: &mut [u8]) -> Drained {
    loop {
        match tls.read(out) {
            // Plaintext after the complete response is not part of it.
            Ok(Input::Data(_)) => {}
            Ok(Input::Wait) if tls.wants_input() || tls.wants_output() => return Drained::More,
            Ok(Input::Wait) => return Drained::Quiet,
            Ok(Input::End) => return Drained::End(TlsEnd::CloseNotify),
            Err(error) => return Drained::End(end_of(error)),
        }
    }
}

/// Sends what is queued, then the rest of `request` from `sent` (advanced by what the
/// TLS client took), then what that queued. `Ok(true)` once the whole request was
/// sent.
pub(super) fn send_request<S: Socket>(tls: &mut TlsStream<S>, request: &[u8], sent: &mut usize) -> Result<bool, StreamError> {
    let flushed = tls.flush()?;
    if flushed && *sent < request.len() {
        *sent += tls.write(&request[*sent..])?;
    }
    Ok(*sent >= request.len() && tls.flush()?)
}

/// The error of a failure while the request is sent (owners' answer 145.b of
/// 2026-12-11, D-119). A server may send a fatal alert and reset the connection at
/// once; the reset then fails the client's `send` while the alert waits unread in the
/// kernel. So after a socket error, what arrived is read once before reporting: one
/// `recv` into the first half of `buffer` (the receive path's share; at most 16 KiB
/// with `download::run`), passed to the TLS client, which authenticates it as usual.
/// If the client then holds a TLS failure (the server's alert, or a record that fails
/// authentication), that is the error; otherwise, also when the stream simply ended,
/// the socket error. The handshake is complete here, so no certificate failure can
/// arise or be replaced, and nothing of this attempt is in the sink yet: either error
/// fails the mirror alike.
pub(super) fn send_failure<S: Socket>(tls: &mut TlsStream<S>, error: StreamError, buffer: &mut [u8]) -> Error {
    let StreamError::Io(errno) = error else {
        return stream_error(error);
    };
    let half = buffer.len() / 2;
    // A second socket error says nothing new; the first one is reported then.
    let _ = tls.fill(&mut buffer[..half]);
    match tls.client().error() {
        None | Some(TlsError::Truncated) => Error::Io(errno),
        Some(error) => Error::Tls { error, handshake: false },
    }
}

/// A stream failure outside the handshake.
pub(super) fn stream_error(error: StreamError) -> Error {
    match error {
        StreamError::Io(errno) => Error::Io(errno),
        StreamError::Tls(error) => Error::Tls { error, handshake: false },
    }
}

/// A stream failure during the handshake.
pub(super) fn handshake_error(error: StreamError) -> Error {
    match error {
        StreamError::Io(errno) => Error::Io(errno),
        StreamError::Tls(error) => Error::Tls { error, handshake: true },
    }
}

/// How a stream failure ends the connection, for [`judge_tls_end`].
fn end_of(error: StreamError) -> TlsEnd {
    match error {
        StreamError::Io(errno) => TlsEnd::Reset(errno),
        StreamError::Tls(TlsError::Truncated) => TlsEnd::Truncated,
        StreamError::Tls(error) => TlsEnd::Failed(error),
    }
}
