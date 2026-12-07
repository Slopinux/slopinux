//! ServerHello and HelloRetryRequest validation (RFC 8446 4.1.3, 4.1.4, 4.2.1, 4.2.8, D.5).

use super::*;

impl Client {
    // ---------------------------------------------------------------- hello

    /// The supported_versions data of an extension list, read before the list is
    /// checked so that a TLS 1.2 ServerHello is recognised first.
    pub(super) fn find_supported_versions(list: Option<&[u8]>) -> Result<Option<&[u8]>, TlsError> {
        let Some(list) = list else { return Ok(None) };
        let mut r = Reader::new(list);
        let mut found = None;
        while !r.is_empty() {
            let ty = r.u16().map_err(|_| Reason::Decode("extension"))?;
            let data = r.vec16().map_err(|_| Reason::Decode("extension"))?;
            if ty == extension::SUPPORTED_VERSIONS && found.is_none() {
                found = Some(data);
            }
        }
        Ok(found)
    }

    /// The checks a ServerHello and a HelloRetryRequest share (4.1.3, 4.1.4, 4.2.1,
    /// D.5); returns the cipher suite.
    pub(super) fn check_hello_common(&self, sh: &message::ServerHello<'_>, versions: &[u8]) -> Result<CipherSuite, TlsError> {
        if versions.len() != 2 {
            return Err(Reason::Decode("supported_versions").into());
        }
        if u16::from(versions[0]) << 8 | u16::from(versions[1]) != message::TLS13 {
            return Err(Reason::Illegal("selected version").into());
        }
        if sh.legacy_version <= 0x0300 {
            return Err(Reason::OldVersion.into());
        }
        if sh.session_id != self.offer.session_id.as_slice() {
            return Err(Reason::Illegal("legacy_session_id_echo").into());
        }
        if !self.offer.suites.contains(&sh.cipher_suite) {
            return Err(Reason::Illegal("cipher suite not offered").into());
        }
        let suite = CipherSuite::from_u16(sh.cipher_suite).ok_or(Reason::Illegal("cipher suite not supported"))?;
        if sh.compression != 0 {
            return Err(Reason::Illegal("legacy_compression_method").into());
        }
        Ok(suite)
    }

    pub(super) fn on_server_hello(&mut self, msg: &[u8], body: &[u8], end_of_record: bool) -> Result<(), TlsError> {
        let sh = message::server_hello(body)?;
        if sh.random == message::HRR_RANDOM {
            return self.on_hello_retry(msg, &sh);
        }
        let Some(versions) = Self::find_supported_versions(sh.extensions)? else {
            // TLS 1.2 or older (4.2.1). A TLS 1.3 server that falls back marks its
            // random (4.1.3); either way the handshake cannot continue (TLS 1.3 only).
            let tail = &sh.random[24..];
            if tail == message::DOWNGRADE_TLS12 || tail == message::DOWNGRADE_TLS11 {
                return Err(Reason::Downgrade.into());
            }
            return Err(Reason::OldVersion.into());
        };
        let suite = self.check_hello_common(&sh, versions)?;
        if let Some((hrr_suite, _)) = self.hello_retry {
            if suite != hrr_suite {
                return Err(Reason::Illegal("cipher suite differs from the HelloRetryRequest").into());
            }
        }
        let block = extension::parse(sh.extensions.unwrap_or(&[]), Message::ServerHello, &self.offer.extensions)?;
        let share = block.get(extension::KEY_SHARE).ok_or(Reason::MissingExtension("key_share"))?;
        let mut r = Reader::new(share);
        let group_id = r.u16().map_err(|_| Reason::Decode("key_share"))?;
        let key = r.vec16().map_err(|_| Reason::Decode("key_share"))?;
        r.finish().map_err(|_| Reason::Decode("key_share"))?;
        // 4.2.8: the server's share must be in a group the client sent a share for
        // (after a HelloRetryRequest, the group it selected).
        if !self.offer.shares.iter().any(|s| s.group.to_u16() == group_id) {
            return Err(Reason::Illegal("key share group").into());
        }
        let group = NamedGroup::from_u16(group_id).ok_or(Reason::Illegal("key share group"))?;
        if let Some((_, Some(selected))) = self.hello_retry {
            if group != selected {
                return Err(Reason::Illegal("key share group differs from the HelloRetryRequest").into());
            }
        }
        if key.len() != group.share_len() {
            return Err(Reason::Illegal("key share length").into());
        }
        // 5.1: ServerHello precedes a key change and must end its record.
        if !end_of_record {
            return Err(Reason::Unexpected("ServerHello not at the end of a record").into());
        }
        let private = self.keys.iter().find(|k| k.0 == group).map(|k| &k.1).ok_or(TlsError::Fatal(Reason::Crypto))?;
        let shared = match group {
            NamedGroup::X25519 => {
                let mut peer = [0u8; 32];
                peer.copy_from_slice(key);
                crypto::x25519(private, &peer)
            }
            NamedGroup::Secp256r1 => {
                let mut peer = [0u8; 65];
                peer.copy_from_slice(key);
                crypto::p256_ecdh(private, &peer)
            }
        };
        let shared = match shared {
            Ok(s) => s,
            // 4.2.8.2, 7.4.2: an invalid point or an all-zero X25519 result.
            Err(KexError::BadPeerKey) => return Err(Reason::Illegal("key share").into()),
            Err(_) => return Err(Reason::Crypto.into()),
        };
        self.keys.clear();
        self.note("shared secret", &shared.0);
        self.transcript.update(msg);
        let hash = self.transcript.current();
        self.note("transcript ClientHello..ServerHello", &hash);
        let handshake = keyschedule::handshake_secret(&shared).map_err(crypto_failure)?;
        let client_hs = keyschedule::derive_secret(&handshake.0, b"c hs traffic", &hash).map_err(crypto_failure)?;
        let server_hs = keyschedule::derive_secret(&handshake.0, b"s hs traffic", &hash).map_err(crypto_failure)?;
        self.note("handshake secret", &handshake.0);
        self.note("client handshake traffic secret", &client_hs.0);
        self.note("server handshake traffic secret", &server_hs.0);
        let aead = suite.aead();
        self.read = Some(Protection::new(aead, &server_hs).map_err(crypto_failure)?);
        self.write = Some(Protection::new(aead, &client_hs).map_err(crypto_failure)?);
        self.handshake_secret = Some(handshake);
        self.client_hs = Some(client_hs);
        self.server_hs = Some(server_hs);
        self.suite = Some(suite);
        self.group = Some(group);
        self.state = State::EncryptedExtensions;
        Ok(())
    }

    pub(super) fn on_hello_retry(&mut self, msg: &[u8], sh: &message::ServerHello<'_>) -> Result<(), TlsError> {
        // 4.1.4: a second HelloRetryRequest is unexpected_message.
        if self.hello_retry.is_some() {
            return Err(Reason::Unexpected("second HelloRetryRequest").into());
        }
        let versions = Self::find_supported_versions(sh.extensions)?.ok_or(Reason::MissingExtension("supported_versions"))?;
        let suite = self.check_hello_common(sh, versions)?;
        let block = extension::parse(sh.extensions.unwrap_or(&[]), Message::HelloRetryRequest, &self.offer.extensions)?;
        let mut selected = None;
        if let Some(data) = block.get(extension::KEY_SHARE) {
            if data.len() != 2 {
                return Err(Reason::Decode("key_share").into());
            }
            let id = u16::from(data[0]) << 8 | u16::from(data[1]);
            // 4.2.8: offered in supported_groups, and not already a share.
            if !self.offer.groups.contains(&id) || self.offer.shares.iter().any(|s| s.group.to_u16() == id) {
                return Err(Reason::Illegal("HelloRetryRequest group").into());
            }
            let group = NamedGroup::from_u16(id).ok_or(Reason::Illegal("HelloRetryRequest group"))?;
            if !self.keys.iter().any(|k| k.0 == group) {
                return Err(Reason::Illegal("HelloRetryRequest group").into());
            }
            selected = Some(group);
        }
        let mut cookie = None;
        if let Some(data) = block.get(extension::COOKIE) {
            let mut r = Reader::new(data);
            let c = r.vec16().map_err(|_| Reason::Decode("cookie"))?;
            r.finish().map_err(|_| Reason::Decode("cookie"))?;
            if c.is_empty() {
                return Err(Reason::Decode("cookie").into());
            }
            cookie = Some(c.to_vec());
        }
        if selected.is_none() && cookie.is_none() {
            return Err(Reason::Illegal("HelloRetryRequest changes nothing").into());
        }
        // 4.4.1: ClientHello1 is replaced by message_hash(Hash(ClientHello1)).
        let first = self.transcript.current();
        self.transcript = Sha256::new();
        self.transcript.update(&[kind::MESSAGE_HASH, 0, 0, 32]);
        self.transcript.update(&first);
        self.transcript.update(msg);
        let hash = self.transcript.current();
        self.note("transcript after HelloRetryRequest", &hash);
        self.hello_retry = Some((suite, selected));
        // 4.1.2: the second ClientHello changes only the key share (one share, for the
        // selected group) and adds the cookie.
        if let Some(group) = selected {
            let private = self.keys.iter().find(|k| k.0 == group).map(|k| &k.1).ok_or(TlsError::Fatal(Reason::Crypto))?;
            let public = match group {
                NamedGroup::X25519 => crypto::x25519_public(private).map(|p| p.to_vec()),
                NamedGroup::Secp256r1 => crypto::p256_public(private).map(|p| p.to_vec()),
            }
            .map_err(crypto_failure)?;
            self.offer.shares = alloc::vec![Share { group, public }];
        }
        if cookie.is_some() {
            self.offer.cookie = cookie;
        }
        self.send_client_hello(true)
    }

}
