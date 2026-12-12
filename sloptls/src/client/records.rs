//! Record intake: framing, record types per state, decryption, alerts and the
//! reassembly and dispatch of handshake messages (RFC 8446 5, 5.1, 6).

use super::*;

impl Client {
    // ---------------------------------------------------------------- receiving

    /// Processes every complete record in `incoming` while no application data waits
    /// to be read (after the end of the transport: every complete record).
    pub(super) fn process(&mut self) -> Result<(), TlsError> {
        let result = self.process_records();
        if self.incoming_start > 0 {
            self.incoming.drain(..self.incoming_start);
            self.incoming_start = 0;
        }
        result.map_err(|e| self.abort(e))
    }

    pub(super) fn process_records(&mut self) -> Result<(), TlsError> {
        loop {
            if self.error.is_some() || self.read_closed || (self.plaintext_start < self.plaintext.len() && !self.eof) {
                return Ok(());
            }
            let avail = &self.incoming[self.incoming_start..];
            if avail.len() < HEADER_LEN {
                return Ok(());
            }
            let ty = avail[0];
            let len = usize::from(avail[3]) << 8 | usize::from(avail[4]);
            let protected = self.check_record_type(ty)?;
            // 5.1, 5.2: record_overflow as soon as the header shows the excess.
            if len > if protected { MAX_CIPHERTEXT } else { MAX_PLAINTEXT } {
                return Err(Reason::RecordOverflow.into());
            }
            if avail.len() < HEADER_LEN + len {
                return Ok(());
            }
            let mut header = [0u8; HEADER_LEN];
            header.copy_from_slice(&avail[..HEADER_LEN]);
            let mut body = core::mem::take(&mut self.record);
            body.clear();
            body.extend_from_slice(&avail[HEADER_LEN..HEADER_LEN + len]);
            self.incoming_start += HEADER_LEN + len;
            let result = self.handle_record(ty, &header, &mut body);
            crypto::wipe(&mut body);
            self.record = body;
            result?;
        }
    }

    /// Whether a record of outer type `ty` is acceptable now, and whether it is
    /// protected (5, 5.1, 5.2).
    pub(super) fn check_record_type(&self, ty: u8) -> Result<bool, TlsError> {
        let keys = self.read.is_some();
        match ty {
            content::CHANGE_CIPHER_SPEC => Ok(false),
            content::ALERT | content::HANDSHAKE if keys => Err(Reason::Unexpected("unprotected record after the handshake keys").into()),
            content::ALERT | content::HANDSHAKE => Ok(false),
            content::APPLICATION_DATA if keys => Ok(true),
            content::APPLICATION_DATA => Err(Reason::Unexpected("application data before the handshake keys").into()),
            _ => Err(Reason::Unexpected("unknown record type").into()),
        }
    }

    pub(super) fn handle_record(&mut self, ty: u8, header: &[u8; HEADER_LEN], body: &mut [u8]) -> Result<(), TlsError> {
        match ty {
            content::CHANGE_CIPHER_SPEC => {
                // 5: a single byte 0x01, unprotected, after the ClientHello and before
                // the server's Finished, is dropped; anything else is unexpected. Not
                // inside a fragmented handshake message (5.1).
                if body[..] != [1u8] || self.read_is_application || !self.handshake_buf.is_empty() {
                    return Err(Reason::Unexpected("change_cipher_spec").into());
                }
                Ok(())
            }
            content::ALERT => self.handle_alert(body),
            content::HANDSHAKE => self.handle_handshake_data(body),
            _ => {
                let read = self.read.as_mut().ok_or(TlsError::Fatal(Reason::Crypto))?;
                let (inner, n) = match read.open(header, body) {
                    Ok(v) => v,
                    Err(RecordError::BadRecordMac | RecordError::TooShort) => return Err(Reason::BadRecordMac.into()),
                    Err(RecordError::Overflow) => return Err(Reason::RecordOverflow.into()),
                    Err(RecordError::NoContentType) => return Err(Reason::Unexpected("record without a content type").into()),
                    Err(RecordError::Exhausted) => return Err(Reason::KeyExhausted.into()),
                    Err(RecordError::Crypto) => return Err(Reason::Crypto.into()),
                };
                let data = &body[..n];
                match inner {
                    content::HANDSHAKE => self.handle_handshake_data(data),
                    content::ALERT => self.handle_alert(data),
                    content::APPLICATION_DATA => {
                        if !self.read_is_application {
                            return Err(Reason::Unexpected("application data under handshake keys").into());
                        }
                        if !self.handshake_buf.is_empty() {
                            return Err(Reason::Unexpected("application data inside a handshake message").into());
                        }
                        if data.is_empty() {
                            // 5.1 allows empty records; they do not end a run of
                            // post-handshake messages (T-7).
                            self.empty_records += 1;
                            if self.empty_records > MAX_EMPTY_RECORDS {
                                return Err(Reason::TooManyEmptyRecords.into());
                            }
                            return Ok(());
                        }
                        self.post_handshake_run = 0;
                        append_wiping(&mut self.plaintext, data);
                        Ok(())
                    }
                    content::CHANGE_CIPHER_SPEC => Err(Reason::Unexpected("protected change_cipher_spec").into()),
                    _ => Err(Reason::Unexpected("unknown inner content type").into()),
                }
            }
        }
    }

    pub(super) fn handle_alert(&mut self, data: &[u8]) -> Result<(), TlsError> {
        if !self.handshake_buf.is_empty() {
            return Err(Reason::Unexpected("alert inside a handshake message").into());
        }
        // 5.1: an alert record holds exactly one alert.
        if data.len() != 2 {
            return Err(Reason::Decode("alert").into());
        }
        let description = data[1];
        if description != 0 {
            // 6: every alert but close_notify is an error, whatever its level, and
            // ends the connection without a reply.
            self.write_closed = true;
            return Err(TlsError::PeerAlert(description));
        }
        if self.state != State::Connected {
            return Err(Reason::ClosedDuringHandshake.into());
        }
        self.read_closed = true;
        Ok(())
    }

    /// Reassembles handshake messages from one record's content: a message may span
    /// records and a record may hold several (5.1). Messages are handled in place
    /// where possible; only an incomplete tail is buffered, up to the size limit.
    pub(super) fn handle_handshake_data(&mut self, data: &[u8]) -> Result<(), TlsError> {
        if data.is_empty() {
            return Err(Reason::Unexpected("empty handshake record").into());
        }
        let mut rest = data;
        if !self.handshake_buf.is_empty() {
            if self.handshake_buf.len() < 4 {
                let take = (4 - self.handshake_buf.len()).min(rest.len());
                append_wiping(&mut self.handshake_buf, &rest[..take]);
                rest = &rest[take..];
                if self.handshake_buf.len() < 4 {
                    return Ok(());
                }
            }
            let b = &self.handshake_buf;
            let len = usize::from(b[1]) << 16 | usize::from(b[2]) << 8 | usize::from(b[3]);
            if len > MAX_HANDSHAKE_MESSAGE {
                return Err(Reason::MessageTooLarge.into());
            }
            let take = (4 + len - self.handshake_buf.len()).min(rest.len());
            append_wiping(&mut self.handshake_buf, &rest[..take]);
            rest = &rest[take..];
            if self.handshake_buf.len() < 4 + len {
                return Ok(());
            }
            // The reassembled message is decrypted handshake data: wiped once handled.
            let mut msg = core::mem::take(&mut self.handshake_buf);
            let result = self.handle_message(&msg, rest.is_empty());
            wipe_all(&mut msg);
            result?;
        }
        while !rest.is_empty() {
            if rest.len() >= 4 {
                let len = usize::from(rest[1]) << 16 | usize::from(rest[2]) << 8 | usize::from(rest[3]);
                if len > MAX_HANDSHAKE_MESSAGE {
                    return Err(Reason::MessageTooLarge.into());
                }
                if rest.len() >= 4 + len {
                    let (msg, tail) = rest.split_at(4 + len);
                    self.handle_message(msg, tail.is_empty())?;
                    rest = tail;
                    continue;
                }
            }
            append_wiping(&mut self.handshake_buf, rest);
            break;
        }
        Ok(())
    }

    /// Dispatches one complete handshake message. `end_of_record`: no further
    /// handshake bytes follow in the same record (required before a key change, 5.1).
    pub(super) fn handle_message(&mut self, msg: &[u8], end_of_record: bool) -> Result<(), TlsError> {
        let body = &msg[4..];
        match (self.state, msg[0]) {
            (State::ServerHello, kind::SERVER_HELLO) => self.on_server_hello(msg, body, end_of_record),
            (State::EncryptedExtensions, kind::ENCRYPTED_EXTENSIONS) => self.on_encrypted_extensions(msg, body),
            (State::CertificateOrRequest, kind::CERTIFICATE_REQUEST) => self.on_certificate_request(msg, body),
            (State::CertificateOrRequest | State::Certificate, kind::CERTIFICATE) => self.on_certificate(msg, body),
            (State::CertificateVerify, kind::CERTIFICATE_VERIFY) => self.on_certificate_verify(msg, body),
            (State::Finished, kind::FINISHED) => self.on_finished(msg, body, end_of_record),
            (State::Connected, kind::NEW_SESSION_TICKET) => self.on_new_session_ticket(body),
            (State::Connected, kind::KEY_UPDATE) => self.on_key_update(body, end_of_record),
            _ => Err(Reason::Unexpected("handshake message").into()),
        }
    }

}
