//! Post-handshake messages: NewSessionTicket and KeyUpdate (RFC 8446 4.6), and the
//! test-only access to the record protections.

use super::*;

impl Client {
    // ---------------------------------------------------------------- post-handshake

    pub(super) fn count_post_handshake(&mut self) -> Result<(), TlsError> {
        self.post_handshake_run += 1;
        if self.post_handshake_run > MAX_POST_HANDSHAKE_RUN {
            return Err(Reason::TooManyPostHandshakeMessages.into());
        }
        Ok(())
    }

    pub(super) fn on_new_session_ticket(&mut self, body: &[u8]) -> Result<(), TlsError> {
        let list = message::new_session_ticket(body)?;
        extension::parse(list, Message::NewSessionTicket, &self.offer.extensions)?;
        // No resumption (owners' decision): the ticket is checked and dropped.
        self.tickets += 1;
        if self.tickets > MAX_TICKETS {
            return Err(Reason::TooManyPostHandshakeMessages.into());
        }
        self.count_post_handshake()
    }

    pub(super) fn on_key_update(&mut self, body: &[u8], end_of_record: bool) -> Result<(), TlsError> {
        if body.len() != 1 {
            return Err(Reason::Decode("KeyUpdate").into());
        }
        let requested = match body[0] {
            0 => false,
            1 => true,
            _ => return Err(Reason::Illegal("KeyUpdate request_update").into()),
        };
        if !end_of_record {
            return Err(Reason::Unexpected("KeyUpdate not at the end of a record").into());
        }
        self.count_post_handshake()?;
        let current = self.server_ap.as_ref().ok_or(TlsError::Fatal(Reason::Crypto))?;
        let next = keyschedule::next_traffic_secret(current).map_err(crypto_failure)?;
        let aead = self.suite.ok_or(TlsError::Fatal(Reason::Crypto))?.aead();
        self.read = Some(Protection::new(aead, &next).map_err(crypto_failure)?);
        self.note("server traffic update", &next.0);
        self.server_ap = Some(next);
        if requested {
            self.key_update_due = true;
        }
        Ok(())
    }

    // ---------------------------------------------------------------- tests

    /// The write protection (tests of the sequence and usage limits; test builds only:
    /// setting a sequence number could reuse a nonce).
    #[cfg(sloptls_test_hooks)]
    pub fn write_protection(&mut self) -> Option<&mut Protection> {
        self.write.as_mut()
    }

    /// The read protection (test builds only).
    #[cfg(sloptls_test_hooks)]
    pub fn read_protection(&mut self) -> Option<&mut Protection> {
        self.read.as_mut()
    }

    /// The allocated sizes of the connection's buffers, by name (memory bound tests;
    /// test builds only).
    #[cfg(sloptls_test_hooks)]
    pub fn buffer_capacities(&self) -> [(&'static str, usize); 5] {
        [
            ("output", self.output.capacity()),
            ("incoming", self.incoming.capacity()),
            ("record", self.record.capacity()),
            ("handshake", self.handshake_buf.capacity()),
            ("plaintext", self.plaintext.capacity()),
        ]
    }
}
