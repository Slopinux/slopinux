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

    /// Why the connection failed, if it did.
    pub fn error(&self) -> Option<TlsError> {
        self.error
    }

    /// Whether the server sent close_notify (no more application data will come).
    pub fn is_read_closed(&self) -> bool {
        self.read_closed
    }

    /// Whether this side sent close_notify (or a fatal alert).
    pub fn is_write_closed(&self) -> bool {
        self.write_closed || self.error.is_some()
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
            alpn: self.alpn.clone(),
            hello_retry: self.hello_retry.is_some(),
        })
    }

    /// Bytes to send to the server, in order. After a failure this still holds the
    /// fatal alert (and anything queued before it), which should be sent before the
    /// transport is closed.
    pub fn output(&self) -> &[u8] {
        &self.output[self.output_start..]
    }

    /// Reports that the first `n` bytes of [`Client::output`] were sent.
    pub fn consume_output(&mut self, n: usize) {
        self.output_start += n.min(self.output.len() - self.output_start);
        if self.output_start == self.output.len() {
            self.output.clear();
            self.output_start = 0;
        }
    }

    /// Feeds bytes received from the server. Returns how many were taken: fewer than
    /// `data.len()` only while decrypted application data waits to be read (one record
    /// is buffered at most); read it with [`Client::read`] and pass the rest again.
    /// Bytes after the server's close_notify are taken and ignored (RFC 8446 6.1).
    pub fn receive(&mut self, data: &[u8]) -> Result<usize, TlsError> {
        if let Some(e) = self.error {
            return Err(e);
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
        self.flush_key_update()?;
        Ok(used)
    }

    /// Copies decrypted application data into `out`. `Ok(0)` means none is available
    /// now; [`Client::is_read_closed`] tells whether more can come.
    pub fn read(&mut self, out: &mut [u8]) -> Result<usize, TlsError> {
        if let Some(e) = self.error {
            return Err(e);
        }
        if self.plaintext_start == self.plaintext.len() {
            self.process()?;
        }
        let available = &self.plaintext[self.plaintext_start..];
        let n = available.len().min(out.len());
        out[..n].copy_from_slice(&available[..n]);
        self.plaintext_start += n;
        if self.plaintext_start == self.plaintext.len() {
            crypto::wipe(&mut self.plaintext);
            self.plaintext.clear();
            self.plaintext_start = 0;
        }
        self.flush_key_update()?;
        Ok(n)
    }

    /// Encrypts application data into [`Client::output`] in records of at most 2^14
    /// bytes. Returns how much was taken: less than `data.len()` when the output holds
    /// [`MAX_PENDING_OUTPUT`] bytes or more (send them first). Only after the
    /// handshake, and before either side closed.
    pub fn write(&mut self, data: &[u8]) -> Result<usize, TlsError> {
        if let Some(e) = self.error {
            return Err(e);
        }
        if self.state != State::Connected || self.write_closed || self.read_closed {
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

    /// Queues close_notify (RFC 8446 6.1): nothing more will be written. Receiving
    /// continues until the server's close_notify.
    pub fn close(&mut self) {
        if self.error.is_some() || self.write_closed {
            return;
        }
        // A failure to seal (an exhausted key) leaves nothing more to send anyway.
        let _ = self.send_alert(AlertDescription::CloseNotify);
        self.write_closed = true;
    }

    /// Reports that the transport delivered its last byte. Before the server's
    /// close_notify this is [`TlsError::Truncated`] (D-117 open question T-8).
    pub fn receive_eof(&mut self) -> Result<(), TlsError> {
        if let Some(e) = self.error {
            return Err(e);
        }
        if self.read_closed {
            return Ok(());
        }
        Err(self.abort(TlsError::Truncated))
    }

    // ---------------------------------------------------------------- failure

    /// Ends the connection: queues the fatal alert the error calls for (RFC 8446 6.2),
    /// drops every secret and buffered plaintext, and remembers the error.
    pub(super) fn abort(&mut self, error: TlsError) -> TlsError {
        if let Some(e) = self.error {
            return e;
        }
        if let Some(alert) = error.alert_sent() {
            if !self.write_closed {
                let _ = self.send_alert(alert);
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
        crypto::wipe(&mut self.plaintext);
        self.plaintext.clear();
        self.plaintext_start = 0;
        self.incoming.clear();
        self.incoming_start = 0;
        self.handshake_buf.clear();
        error
    }

    pub(super) fn send_alert(&mut self, alert: AlertDescription) -> Result<(), TlsError> {
        // close_notify is a warning-level closure alert; every error alert is fatal (6).
        let level = if alert == AlertDescription::CloseNotify { 1 } else { 2 };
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

    /// Sends the KeyUpdate a server's update_requested calls for (4.6.3), before any
    /// further application data, and moves to the next client traffic secret.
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
