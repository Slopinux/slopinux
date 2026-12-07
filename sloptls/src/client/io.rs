//! The caller-facing side of a [`Client`]: state, output, receive/read/write/close/EOF,
//! failure handling and everything the client sends.

use super::*;

impl Client {
    // ---------------------------------------------------------------- public API

    /// The connection's state.
    pub fn status(&self) -> Status {
        if self.error.is_some() {
            Status::Failed
        } else if self.state == State::Connected {
            Status::Connected
        } else {
            Status::Handshaking
        }
    }

    /// Why the connection failed, if it did. Application data authenticated before the
    /// failure stays readable with [`Client::read`].
    pub fn error(&self) -> Option<TlsError> {
        self.error
    }

    /// The alert this side queued when the connection failed: the alert the failure
    /// calls for ([`TlsError::alert`]; user_canceled, followed by close_notify, for
    /// [`TlsError::Canceled`]), or `None` when none was queued: the server sent a fatal
    /// alert, the transport ended, this side had already sent close_notify, or the
    /// sending key could not seal another record.
    pub fn alert_sent(&self) -> Option<AlertDescription> {
        self.alert_sent
    }

    /// Whether the server sent close_notify (no more application data will come).
    pub fn is_read_closed(&self) -> bool {
        self.read_closed
    }

    /// Whether this side sent close_notify (or a fatal alert).
    pub fn is_write_closed(&self) -> bool {
        self.write_closed || self.error.is_some()
    }

    /// Application data bytes [`Client::read`] has delivered so far (with
    /// [`TlsError::Truncated`]: how much arrived before the transport ended).
    pub fn delivered(&self) -> u64 {
        self.delivered
    }

    /// The handshake's parameters, once it is complete.
    pub fn negotiated(&self) -> Option<Negotiated> {
        if self.state != State::Connected || self.error.is_some() {
            return None;
        }
        Some(Negotiated {
            suite: self.suite?,
            group: self.group?,
            signature_scheme: self.scheme,
            alpn: self.alpn.clone().map_or(Alpn::NotConfirmed, Alpn::Confirmed),
            hello_retry: self.hello_retry.is_some(),
        })
    }

    /// Bytes to send to the server, in order. After a failure this still holds the
    /// fatal alert (and anything queued before it), which should be sent before the
    /// transport is closed. Never more than [`crate::limits::MAX_OUTPUT`] bytes.
    pub fn output(&self) -> &[u8] {
        &self.output[self.output_start..]
    }

    /// Reports that the first `n` bytes of [`Client::output`] were sent. The sent
    /// prefix is dropped once it is at least half the buffer, so the buffer stays under
    /// twice the pending bytes ([`crate::limits::MAX_OUTPUT_BUFFER`]) whatever the
    /// pattern of calls, and the copying is at most the bytes sent.
    pub fn consume_output(&mut self, n: usize) {
        self.output_start += n.min(self.output.len() - self.output_start);
        if self.output_start == self.output.len() {
            self.output.clear();
            self.output_start = 0;
        } else if self.output_start >= self.output.len() / 2 {
            self.output.drain(..self.output_start);
            self.output_start = 0;
        }
    }

    /// Feeds bytes received from the server; returns how many were taken. At most one
    /// record's worth of input ([`MAX_RECORD`] bytes) waits undecrypted, and records
    /// are decrypted only while no decrypted application data waits to be read. So
    /// fewer than `data.len()` bytes are taken only when unread data blocks the next
    /// record and that buffer is full: read with [`Client::read`], then pass the rest
    /// again. Bytes after the server's close_notify are taken and ignored (RFC 8446
    /// 6.1). [`TlsError::NotReady`] after [`Client::receive_eof`].
    pub fn receive(&mut self, data: &[u8]) -> Result<usize, TlsError> {
        if let Some(e) = self.error {
            return Err(e);
        }
        if self.eof {
            return Err(TlsError::NotReady);
        }
        let mut used = 0;
        while !self.read_closed {
            let pending = self.incoming.len() - self.incoming_start;
            let take = (MAX_RECORD.saturating_sub(pending)).min(data.len() - used);
            self.incoming.extend_from_slice(&data[used..used + take]);
            used += take;
            self.process()?;
            // Done, or blocked: a complete record waits behind unread application data.
            if used == data.len() || self.incoming.len() >= MAX_RECORD {
                break;
            }
        }
        if self.read_closed {
            used = data.len();
        }
        Ok(used)
    }

    /// Copies decrypted application data into `out`. Data from records authenticated
    /// before a failure or the end of the transport is delivered first; then `Ok(0)`
    /// means none is available now ([`Client::is_read_closed`]: the server closed with
    /// close_notify and none will come), and a failed connection returns its error
    /// ([`TlsError::Truncated`] when the transport ended without close_notify). Nothing
    /// from a record at or after a failure is ever delivered.
    pub fn read(&mut self, out: &mut [u8]) -> Result<usize, TlsError> {
        if self.plaintext_start == self.plaintext.len() && self.error.is_none() {
            // A failure is kept in `error` and reported once the data before it is read.
            let _ = self.process();
        }
        let available = &self.plaintext[self.plaintext_start..];
        if available.is_empty() {
            return match self.error {
                Some(e) => Err(e),
                None => Ok(0),
            };
        }
        let n = available.len().min(out.len());
        out[..n].copy_from_slice(&available[..n]);
        self.plaintext_start += n;
        self.delivered += n as u64;
        if self.plaintext_start == self.plaintext.len() {
            crypto::wipe(&mut self.plaintext);
            self.plaintext.clear();
            self.plaintext_start = 0;
        }
        Ok(n)
    }

    /// Encrypts application data into [`Client::output`] in records of at most 2^14
    /// bytes. Returns how much was taken: less than `data.len()` when the output holds
    /// [`MAX_PENDING_OUTPUT`] bytes or more (send them first). Only after the
    /// handshake, and before either side closed. A KeyUpdate the server asked for is
    /// sent first (RFC 8446 4.6.3).
    pub fn write(&mut self, data: &[u8]) -> Result<usize, TlsError> {
        if let Some(e) = self.error {
            return Err(e);
        }
        if self.state != State::Connected || self.write_closed || self.read_closed || self.eof {
            return Err(TlsError::NotReady);
        }
        self.flush_key_update()?;
        let mut n = 0;
        while n < data.len() && self.output.len() - self.output_start < MAX_PENDING_OUTPUT {
            if !self.write.as_ref().is_some_and(|w| w.may_send_data()) {
                // RFC 8446 5.3, 5.5; no KeyUpdate is initiated (T-6).
                return Err(self.abort(Reason::KeyExhausted.into()));
            }
            let chunk = (data.len() - n).min(self.max_fragment);
            if let Err(e) = self.seal(content::APPLICATION_DATA, &data[n..n + chunk]) {
                return Err(self.abort(e));
            }
            n += chunk;
        }
        Ok(n)
    }

    /// Ends this side of the connection. After the handshake: queues close_notify
    /// (RFC 8446 6.1); nothing more is written, and receiving continues until the
    /// server's close_notify. Before the handshake is complete: abandons it; queues
    /// user_canceled followed by close_notify (6.1), and the connection fails with
    /// [`TlsError::Canceled`]: it never becomes Connected and sends nothing more.
    pub fn close(&mut self) {
        if self.error.is_some() || self.write_closed {
            return;
        }
        if self.state != State::Connected {
            self.abort(TlsError::Canceled);
            return;
        }
        // A failure to seal (an exhausted key) leaves nothing more to send anyway.
        let _ = self.send_alert(AlertDescription::CloseNotify);
        self.write_closed = true;
    }

    /// Reports that the transport delivered its last byte; call it only after every
    /// received byte was taken by [`Client::receive`]. Every complete record still
    /// buffered is processed first, also those behind unread application data (at
    /// most [`MAX_RECORD`] bytes of them). Then: `Ok(())` if the server had sent
    /// close_notify; otherwise the connection fails with [`TlsError::Truncated`]
    /// (D-117 T-8), or with the error a buffered record caused. Either way the
    /// application data received before stays readable with [`Client::read`], and
    /// [`Client::delivered`] tells how much was read.
    pub fn receive_eof(&mut self) -> Result<(), TlsError> {
        if let Some(e) = self.error {
            return Err(e);
        }
        self.eof = true;
        if !self.read_closed {
            // Processing does not wait for unread data after the end of the transport.
            let _ = self.process();
        }
        if let Some(e) = self.error {
            return Err(e);
        }
        if self.read_closed {
            return Ok(());
        }
        Err(self.abort(TlsError::Truncated))
    }

    // ---------------------------------------------------------------- failure

    /// Ends the connection: queues the alert the error calls for (RFC 8446 6.2; for
    /// [`TlsError::Canceled`] user_canceled and close_notify, 6.1) unless this side
    /// already closed, drops every secret and all buffered input, and remembers the
    /// error. Application data already decrypted stays readable.
    pub(super) fn abort(&mut self, error: TlsError) -> TlsError {
        if let Some(e) = self.error {
            return e;
        }
        if let Some(alert) = error.alert() {
            if !self.write_closed && self.send_alert(alert).is_ok() {
                self.alert_sent = Some(alert);
                if error == TlsError::Canceled {
                    let _ = self.send_alert(AlertDescription::CloseNotify);
                }
            }
        }
        self.error = Some(error);
        self.write_closed = true;
        self.read = None;
        self.write = None;
        self.handshake_secret = None;
        self.client_hs = None;
        self.server_hs = None;
        self.client_ap = None;
        self.server_ap = None;
        self.keys.clear();
        self.key_update_due = false;
        self.incoming.clear();
        self.incoming_start = 0;
        wipe_all(&mut self.handshake_buf);
        error
    }

    pub(super) fn send_alert(&mut self, alert: AlertDescription) -> Result<(), TlsError> {
        // The closure alerts (close_notify, user_canceled) are warnings; every error
        // alert is fatal (6, 6.1, 6.2).
        let level = if matches!(alert, AlertDescription::CloseNotify | AlertDescription::UserCanceled) { 1 } else { 2 };
        let body = [level, alert.code()];
        if self.write.is_some() {
            self.seal(content::ALERT, &body)
        } else {
            self.output.extend_from_slice(&[content::ALERT, 0x03, 0x03, 0, 2, level, alert.code()]);
            Ok(())
        }
    }

    // ---------------------------------------------------------------- sending

    pub(super) fn seal(&mut self, content_type: u8, data: &[u8]) -> Result<(), TlsError> {
        let Some(write) = self.write.as_mut() else {
            return Err(TlsError::Fatal(Reason::Crypto));
        };
        match write.seal(content_type, data, &mut self.output) {
            Ok(()) => Ok(()),
            Err(RecordError::Exhausted) => Err(TlsError::Fatal(Reason::KeyExhausted)),
            Err(_) => Err(TlsError::Fatal(Reason::Crypto)),
        }
    }

    /// Sends a handshake message in plaintext records (ClientHello), fragmented at
    /// 2^14 bytes. `version` is the record's legacy_record_version (5.1).
    pub(super) fn send_plain_handshake(&mut self, msg: &[u8], version: u16) {
        for chunk in msg.chunks(MAX_PLAINTEXT) {
            self.output.push(content::HANDSHAKE);
            self.output.extend_from_slice(&version.to_be_bytes());
            self.output.extend_from_slice(&(chunk.len() as u16).to_be_bytes());
            self.output.extend_from_slice(chunk);
        }
    }

    pub(super) fn send_protected_handshake(&mut self, msg: &[u8]) -> Result<(), TlsError> {
        for chunk in msg.chunks(self.max_fragment) {
            self.seal(content::HANDSHAKE, chunk)?;
        }
        Ok(())
    }

    /// Builds (or, in a replay, takes) the ClientHello for the current offer, adds it
    /// to the transcript and queues it. `retry`: after a HelloRetryRequest.
    pub(crate) fn send_client_hello(&mut self, retry: bool) -> Result<(), TlsError> {
        let shares: Vec<(u16, &[u8])> = self.offer.shares.iter().map(|s| (s.group.to_u16(), s.public.as_slice())).collect();
        let alpn: Vec<&[u8]> = self.offer.alpn.iter().map(|a| a.as_slice()).collect();
        let content = ClientHelloContent {
            random: &self.offer.random,
            session_id: &self.offer.session_id,
            suites: &self.offer.suites,
            server_name: self.offer.server_name.as_deref(),
            groups: &self.offer.groups,
            key_shares: &shares,
            signature_algorithms: &self.offer.signature_algorithms,
            signature_algorithms_cert: &self.offer.signature_algorithms_cert,
            alpn: &alpn,
            cookie: self.offer.cookie.as_deref(),
        };
        let types = message::client_hello_extensions(&content);
        #[allow(unused_mut)]
        let mut hello = message::client_hello(&content).map_err(crypto_failure)?;
        let mut set = TypeSet::new();
        for t in types {
            set.insert(t);
        }
        self.offer.extensions = set;
        // A replay sends the recorded ClientHello instead and takes the offer from it.
        #[cfg(sloptls_test_hooks)]
        if !self.replay_hellos.is_empty() {
            hello = self.replay_hellos.remove(0);
            crate::hooks::adopt_hello(self, &hello)?;
        }
        self.transcript.update(&hello);
        // 5.1: an initial ClientHello's record SHOULD have version 0x0301, a second
        // ClientHello's MUST have 0x0303.
        self.send_plain_handshake(&hello, if retry { 0x0303 } else { 0x0301 });
        Ok(())
    }

    /// Sends the KeyUpdate a server's update_requested calls for (4.6.3), before the
    /// next application data, and moves to the next client traffic secret. Called by
    /// `write` only: requests that arrive while this side is silent are answered once.
    pub(super) fn flush_key_update(&mut self) -> Result<(), TlsError> {
        if !self.key_update_due || self.error.is_some() || self.write_closed {
            return Ok(());
        }
        self.key_update_due = false;
        let msg = message::handshake(kind::KEY_UPDATE, &[0]);
        let result = self.send_protected_handshake(&msg).and_then(|()| self.update_write_key());
        result.map_err(|e| self.abort(e))
    }

    pub(super) fn update_write_key(&mut self) -> Result<(), TlsError> {
        let current = self.client_ap.as_ref().ok_or(TlsError::Fatal(Reason::Crypto))?;
        let next = keyschedule::next_traffic_secret(current).map_err(crypto_failure)?;
        let aead = self.suite.ok_or(TlsError::Fatal(Reason::Crypto))?.aead();
        self.write = Some(Protection::new(aead, &next).map_err(crypto_failure)?);
        self.note("client traffic update", &next.0);
        self.client_ap = Some(next);
        Ok(())
    }

}
