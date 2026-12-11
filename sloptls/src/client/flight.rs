//! The server's encrypted flight: EncryptedExtensions, CertificateRequest,
//! Certificate, CertificateVerify, Finished, and the client's answer (RFC 8446 4.3, 4.4).

use super::*;

impl Client {
    // ---------------------------------------------------------------- server flight

    pub(super) fn on_encrypted_extensions(&mut self, msg: &[u8], body: &[u8]) -> Result<(), TlsError> {
        let list = message::encrypted_extensions(body)?;
        let block = extension::parse(list, Message::EncryptedExtensions, &self.offer.extensions)?;
        for &(ty, data) in &block.entries {
            match ty {
                // RFC 6066 3: the server's server_name is empty.
                extension::SERVER_NAME if data.is_empty() => {}
                extension::SERVER_NAME => return Err(Reason::Decode("server_name").into()),
                extension::ALPN => {
                    // RFC 7301 3.1: exactly one ProtocolName, one the client offered.
                    let d = |_| Reason::Decode("application_layer_protocol_negotiation");
                    let mut r = Reader::new(data);
                    let mut list = Reader::new(r.vec16().map_err(d)?);
                    r.finish().map_err(d)?;
                    let name = list.vec8().map_err(d)?;
                    list.finish().map_err(d)?;
                    if name.is_empty() {
                        return Err(Reason::Decode("application_layer_protocol_negotiation").into());
                    }
                    if !self.offer.alpn.iter().any(|a| a.as_slice() == name) {
                        return Err(Reason::Illegal("ALPN protocol not offered").into());
                    }
                    self.alpn = Some(name.to_vec());
                }
                // 4.2.7: the server's preference list; well-formed, otherwise unused.
                extension::SUPPORTED_GROUPS => {
                    message::u16_list(data, "supported_groups")?;
                }
                extension::RECORD_SIZE_LIMIT => {
                    // RFC 8449 4 (only when offered: the RFC 8448 replays).
                    if data.len() != 2 {
                        return Err(Reason::Decode("record_size_limit").into());
                    }
                    let limit = usize::from(data[0]) << 8 | usize::from(data[1]);
                    if limit < 64 {
                        return Err(Reason::Illegal("record_size_limit").into());
                    }
                    self.max_fragment = (limit - 1).min(MAX_PLAINTEXT);
                }
                other => return Err(Reason::UnsupportedExtension(other).into()),
            }
        }
        // D-117 T-3 (owners' answer 138.a of 2026-12-11): the offered protocol must be
        // confirmed. (Only the RFC 8448 replays of the test build offer none.)
        if !self.offer.alpn.is_empty() && self.alpn.is_none() {
            return Err(Reason::NoApplicationProtocol.into());
        }
        self.transcript.update(msg);
        self.state = State::CertificateOrRequest;
        Ok(())
    }

    pub(super) fn on_certificate_request(&mut self, msg: &[u8], body: &[u8]) -> Result<(), TlsError> {
        let (context, list) = message::certificate_request(body)?;
        // 4.3.2: empty in the main handshake.
        if !context.is_empty() {
            return Err(Reason::Illegal("certificate_request_context").into());
        }
        let block = extension::parse(list, Message::CertificateRequest, &self.offer.extensions)?;
        let algorithms = block.get(extension::SIGNATURE_ALGORITHMS).ok_or(Reason::MissingExtension("signature_algorithms"))?;
        message::u16_list(algorithms, "signature_algorithms")?;
        self.certificate_requested = true;
        self.transcript.update(msg);
        self.state = State::Certificate;
        Ok(())
    }

    pub(super) fn on_certificate(&mut self, msg: &[u8], body: &[u8]) -> Result<(), TlsError> {
        let (context, entries) = message::certificate(body, MAX_CHAIN)?;
        if !context.is_empty() {
            return Err(Reason::Illegal("certificate_request_context").into());
        }
        // 4.4.2.4: an empty certificate list is decode_error.
        if entries.is_empty() {
            return Err(Reason::Decode("empty Certificate").into());
        }
        for entry in &entries {
            // 4.4.2: only extensions the ClientHello asked for (none are offered).
            extension::parse(entry.extensions, Message::Certificate, &self.offer.extensions)?;
        }
        let certs: Vec<&[u8]> = entries.iter().map(|e| e.cert).collect();
        let key = match &self.auth {
            Auth::Anchors(anchors) => PeerKey::Key(verify_server(&certs, anchors, &self.server_name, self.now).map_err(TlsError::Certificate)?),
            #[cfg(sloptls_test_hooks)]
            Auth::Test(t) => {
                (t.chain)(&certs).map_err(TlsError::Certificate)?;
                PeerKey::Leaf(certs[0].to_vec())
            }
        };
        self.peer_key = Some(key);
        self.transcript.update(msg);
        self.state = State::CertificateVerify;
        Ok(())
    }

    pub(super) fn on_certificate_verify(&mut self, msg: &[u8], body: &[u8]) -> Result<(), TlsError> {
        let (scheme_id, signature) = message::certificate_verify(body)?;
        // 4.4.3: a scheme offered in signature_algorithms.
        if !self.offer.signature_algorithms.contains(&scheme_id) {
            return Err(Reason::Illegal("signature scheme not offered").into());
        }
        let hash = self.transcript.current();
        let mut signed = Vec::with_capacity(64 + message::SERVER_VERIFY_CONTEXT.len() + 1 + 32);
        signed.resize(64, 0x20);
        signed.extend_from_slice(message::SERVER_VERIFY_CONTEXT);
        signed.push(0);
        signed.extend_from_slice(&hash);
        let at_leaf = |kind| TlsError::Certificate(Error::new(kind, Position::Received(0)));
        let scheme = SignatureScheme::from_u16(scheme_id);
        match self.peer_key.as_ref() {
            Some(PeerKey::Key(key)) => {
                let scheme = scheme.ok_or(Reason::Illegal("signature scheme"))?;
                key.verify(scheme, &signed, signature).map_err(at_leaf)?;
            }
            #[cfg(sloptls_test_hooks)]
            Some(PeerKey::Leaf(leaf)) => match &self.auth {
                Auth::Test(t) => (t.signature)(leaf, scheme_id, &signed, signature).map_err(at_leaf)?,
                Auth::Anchors(_) => return Err(Reason::Crypto.into()),
            },
            None => return Err(Reason::Crypto.into()),
        }
        self.scheme = scheme;
        self.transcript.update(msg);
        self.state = State::Finished;
        Ok(())
    }

    pub(super) fn on_finished(&mut self, msg: &[u8], body: &[u8], end_of_record: bool) -> Result<(), TlsError> {
        if body.len() != keyschedule::HASH_LEN {
            return Err(Reason::Decode("Finished").into());
        }
        let hash = self.transcript.current();
        let server_hs = self.server_hs.as_ref().ok_or(TlsError::Fatal(Reason::Crypto))?;
        let expected = keyschedule::verify_data(server_hs, &hash).map_err(crypto_failure)?;
        self.note("server finished", &expected);
        // 4.4.4: compared in constant time.
        if !crypto::ct_equal(&expected, body) {
            return Err(Reason::BadFinished.into());
        }
        if !end_of_record {
            return Err(Reason::Unexpected("Finished not at the end of a record").into());
        }
        self.transcript.update(msg);
        let hash = self.transcript.current();
        self.note("transcript ClientHello..server Finished", &hash);
        let handshake = self.handshake_secret.take().ok_or(TlsError::Fatal(Reason::Crypto))?;
        let master = keyschedule::master_secret(&handshake).map_err(crypto_failure)?;
        drop(handshake);
        let client_ap = keyschedule::derive_secret(&master.0, b"c ap traffic", &hash).map_err(crypto_failure)?;
        let server_ap = keyschedule::derive_secret(&master.0, b"s ap traffic", &hash).map_err(crypto_failure)?;
        self.note("master secret", &master.0);
        self.note("client application traffic secret", &client_ap.0);
        self.note("server application traffic secret", &server_ap.0);
        drop(master);
        let aead = self.suite.ok_or(TlsError::Fatal(Reason::Crypto))?.aead();
        self.read = Some(Protection::new(aead, &server_ap).map_err(crypto_failure)?);
        self.read_is_application = true;
        // The client's flight under the client handshake key: an empty Certificate if
        // one was requested (4.4.2: no certificate is available), then Finished.
        if self.certificate_requested {
            let cert = message::handshake(kind::CERTIFICATE, &[0, 0, 0, 0]);
            self.transcript.update(&cert);
            self.send_protected_handshake(&cert)?;
        }
        let hash = self.transcript.current();
        let client_hs = self.client_hs.take().ok_or(TlsError::Fatal(Reason::Crypto))?;
        let verify = keyschedule::verify_data(&client_hs, &hash).map_err(crypto_failure)?;
        self.note("client finished", &verify);
        let mut fin = message::handshake(kind::FINISHED, &verify);
        self.transcript.update(&fin);
        let sent = self.send_protected_handshake(&fin);
        crypto::wipe(&mut fin);
        sent?;
        self.write = Some(Protection::new(aead, &client_ap).map_err(crypto_failure)?);
        self.server_hs = None;
        self.client_ap = Some(client_ap);
        self.server_ap = Some(server_ap);
        self.state = State::Connected;
        Ok(())
    }

}
