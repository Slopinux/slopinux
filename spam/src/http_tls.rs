//! The TLS side of a [`Transfer`] (Stage 8 #13 part 5, D-119): the words for TLS
//! failures, the one decision about how a TLS connection may end ([`judge_tls_end`]),
//! receiving over TLS, and the closing wait after a complete response. A child module
//! of `http`, so it works on the transfer's own fields; its public items are
//! re-exported from `crate::http`.

use alloc::string::String;

use sloptls::{AlertDescription, ErrorKind, Reason, TlsError};

use super::{Error, Phase, Progress, Transfer};
use crate::net::Resolver;
use crate::transport::{Input, Stream, StreamError};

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
    /// Nothing more within [`TLS_CLOSE_WAIT_MS`] after a complete response.
    Quiet,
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
/// - A transport end without close_notify, a reset, or silence: accepted only after
///   a complete response; otherwise the response may be truncated and the attempt
///   fails (a cut that keeps its authenticated bytes for `Range`).
/// - Any other TLS failure fails the attempt, also after a complete response
///   (the agent's reading of the answer, D-119: it covers a missing close_notify,
///   not an authentication failure).
pub fn judge_tls_end(complete: bool, end: TlsEnd) -> Result<(), Error> {
    match end {
        TlsEnd::CloseNotify => Ok(()),
        TlsEnd::Truncated | TlsEnd::Reset(_) | TlsEnd::Quiet if complete => Ok(()),
        TlsEnd::Truncated => Err(Error::Tls { error: TlsError::Truncated, handshake: false }),
        TlsEnd::Reset(errno) => Err(Error::Io(errno)),
        TlsEnd::Quiet => Err(Error::IdleTimeout),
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
        if let Some(Stream::Tls(tls)) = self.stream.as_mut() {
            let before = tls.activity();
            if fill {
                let filled = tls.flush().and_then(|_| tls.fill(scratch));
                if let Err(StreamError::Io(errno)) = filled {
                    judge_tls_end(false, TlsEnd::Reset(errno))?;
                }
                filled.map_err(stream_error)?;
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
        Ok(progress)
    }

    /// The end of a response that is complete by its framing (`Content-Length` or
    /// the last chunk), or a 416 that completes the file. Plain HTTP is done; TLS
    /// first sends close_notify and waits for the end of the connection.
    pub(super) fn message_done(&mut self, now: u64) -> Result<Progress, Error> {
        if matches!(self.stream, Some(Stream::Tls(_))) {
            self.flush()?;
            if let Some(Stream::Tls(tls)) = self.stream.as_mut() {
                tls.close();
                // A send error shows again (or the end) in the closing step.
                let _ = tls.flush();
            }
            self.phase = Phase::Closing;
            self.phase_deadline = now.saturating_add(TLS_CLOSE_WAIT_MS.min(u64::from(self.limits.idle_ms)));
            return Ok(Progress::default());
        }
        self.complete(false)
    }

    /// One step while closing: send the rest of close_notify, read and drop what
    /// follows, and judge the end once it comes.
    pub(super) fn closing_step(&mut self, now: u64, buffer: &mut [u8]) -> Result<Progress, Error> {
        if now >= self.deadline() {
            return self.finish_closing(TlsEnd::Quiet);
        }
        if buffer.len() < 2 {
            return Err(Error::Invalid("receive buffer too small"));
        }
        let (scratch, out) = buffer.split_at_mut(buffer.len() / 2);
        let end = match self.stream.as_mut() {
            Some(Stream::Tls(tls)) => match tls.flush().and_then(|_| tls.fill(scratch)) {
                Err(error) => Some(end_of(error)),
                Ok(()) => loop {
                    match tls.read(out) {
                        // Plaintext after the complete response is not part of it.
                        Ok(Input::Data(_)) => {}
                        Ok(Input::Wait) if tls.wants_input() || tls.wants_output() => break None,
                        Ok(Input::Wait) => break Some(TlsEnd::Quiet),
                        Ok(Input::End) => break Some(TlsEnd::CloseNotify),
                        Err(error) => break Some(end_of(error)),
                    }
                },
            },
            _ => Some(TlsEnd::Quiet),
        };
        match end {
            Some(end) => self.finish_closing(end),
            None => Ok(Progress::default()),
        }
    }

    pub(super) fn finish_closing(&mut self, end: TlsEnd) -> Result<Progress, Error> {
        judge_tls_end(true, end)?;
        self.complete(false)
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
