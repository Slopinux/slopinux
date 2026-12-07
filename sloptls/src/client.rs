//! The TLS 1.3 client connection (RFC 8446): a sans-I/O state machine.
//!
//! The [`Client`] never touches a socket or a clock. The caller feeds it the bytes it
//! received ([`Client::receive`], [`Client::receive_eof`]), sends what
//! [`Client::output`] holds and reports how much went out ([`Client::consume_output`]),
//! reads decrypted application data with [`Client::read`] and hands data to encrypt to
//! [`Client::write`]. The time for certificate validation and the random source are
//! given when the connection is created. This makes every byte of a handshake
//! reproducible in tests and lets a non-blocking caller drive many connections.
//!
//! States (each received handshake message must be the one the state expects; any
//! other is a fatal unexpected_message):
//!
//! ```text
//! new() -- ClientHello --> WaitServerHello
//! WaitServerHello   -- HelloRetryRequest (once) / ClientHello 2 --> WaitServerHello
//! WaitServerHello   -- ServerHello: handshake keys --> WaitEncryptedExtensions
//! WaitEncryptedExt. -- EncryptedExtensions --> WaitCertificateOrRequest
//! WaitCertOrRequest -- CertificateRequest --> WaitCertificate
//! WaitCertOrRequest,
//! WaitCertificate   -- Certificate: chain validated --> WaitCertificateVerify
//! WaitCertVerify    -- CertificateVerify: signature checked --> WaitFinished
//! WaitFinished      -- Finished: verified; [empty Certificate,] Finished sent;
//!                      application keys --> Connected
//! Connected         -- application data, NewSessionTicket (ignored), KeyUpdate
//! any               -- error --> Failed (one fatal alert queued, secrets dropped)
//! ```
//!
//! Limits and the open questions behind them are in `docs/SLOPTLS.md` and D-117.

use alloc::rc::Rc;
use alloc::vec::Vec;

use crate::alert::{AlertDescription, Reason, TlsError};
use crate::anchors::TrustAnchors;
use crate::codec::Reader;
use crate::crypto::{self, KexError, Secret, Sha256};
use crate::error::{Error, Position};
use crate::extension::{self, Message, TypeSet};
use crate::host::ServerName;
use crate::keyschedule;
use crate::limits::{MAX_CHAIN, MAX_HANDSHAKE_MESSAGE, MAX_PENDING_OUTPUT, MAX_POST_HANDSHAKE_RUN};
use crate::message::{self, kind, ClientHelloContent};
use crate::path::verify_server;
use crate::record::{content, Protection, RecordError, HEADER_LEN, MAX_CIPHERTEXT, MAX_PLAINTEXT, MAX_RECORD};
use crate::scheme::{self, ServerKey, SignatureScheme};
use crate::suite::{CipherSuite, NamedGroup, OFFERED_GROUPS, OFFERED_SUITES};
use crate::time::UnixTime;

/// The application protocol offered with ALPN (owners' decision of 2026-12-07).
pub const ALPN_HTTP11: &[u8] = b"http/1.1";

/// A random source that could not deliver; the value is an errno where one exists.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct RandomFailure(pub i32);

/// A source of random bytes. [`SystemRandom`] is the kernel's; tests inject fixed
/// bytes to replay recorded handshakes.
pub trait Random {
    /// Fills `out` completely, or fails.
    fn fill(&mut self, out: &mut [u8]) -> Result<(), RandomFailure>;
}

/// getrandom(2) through slopcrypto (`slop_getrandom`).
pub struct SystemRandom;

impl Random for SystemRandom {
    fn fill(&mut self, out: &mut [u8]) -> Result<(), RandomFailure> {
        crypto::getrandom(out).map_err(RandomFailure)
    }
}

/// What a connection needs from its caller.
pub struct Config {
    /// The host the user asked for: sent as server_name if it is a DNS name, and the
    /// name the certificate must match.
    pub server_name: ServerName,
    /// The trust anchors (part 5 reads them from the `--ca` file).
    pub anchors: Rc<TrustAnchors>,
    /// The current time for certificate validity (the caller's wall clock).
    pub now: UnixTime,
}

/// The state of a connection, for the caller.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Status {
    /// The handshake is running.
    Handshaking,
    /// The handshake is complete; application data flows (see the closed flags).
    Connected,
    /// The connection failed; [`Client::error`] says why.
    Failed,
}

/// The parameters of a completed handshake.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Negotiated {
    pub suite: CipherSuite,
    pub group: NamedGroup,
    pub signature_scheme: Option<SignatureScheme>,
    /// The protocol the server selected with ALPN.
    pub alpn: Option<Vec<u8>>,
    /// Whether the server sent a HelloRetryRequest.
    pub hello_retry: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum State {
    ServerHello,
    EncryptedExtensions,
    CertificateOrRequest,
    Certificate,
    CertificateVerify,
    Finished,
    Connected,
}

/// How the server's certificate and CertificateVerify are checked.
pub(crate) enum Auth {
    Anchors(Rc<TrustAnchors>),
    #[cfg(sloptls_test_hooks)]
    Test(crate::hooks::TestVerify),
}

enum PeerKey {
    Key(ServerKey),
    #[cfg(sloptls_test_hooks)]
    Leaf(Vec<u8>),
}

/// A key share of the current ClientHello.
pub(crate) struct Share {
    pub group: NamedGroup,
    pub public: Vec<u8>,
}

/// What the current ClientHello offered (RFC 8446 4.1.2), for checking the server's
/// answers against it.
pub(crate) struct Offer {
    pub random: [u8; 32],
    pub session_id: Vec<u8>,
    pub suites: Vec<u16>,
    pub groups: Vec<u16>,
    pub shares: Vec<Share>,
    pub signature_algorithms: Vec<u16>,
    pub signature_algorithms_cert: Vec<u16>,
    pub alpn: Vec<Vec<u8>>,
    pub server_name: Option<Vec<u8>>,
    pub cookie: Option<Vec<u8>>,
    pub extensions: TypeSet,
}

/// A TLS 1.3 client connection.
pub struct Client {
    state: State,
    auth: Auth,
    server_name: ServerName,
    now: UnixTime,
    pub(crate) offer: Offer,
    /// One private key per group a share may be needed for, wiped after ServerHello.
    pub(crate) keys: Vec<(NamedGroup, Secret<32>)>,
    /// The HelloRetryRequest's cipher suite and selected group, once one arrived.
    hello_retry: Option<(CipherSuite, Option<NamedGroup>)>,
    #[cfg(sloptls_test_hooks)]
    pub(crate) replay_hellos: Vec<Vec<u8>>,
    transcript: Sha256,
    suite: Option<CipherSuite>,
    group: Option<NamedGroup>,
    handshake_secret: Option<Secret<32>>,
    client_hs: Option<Secret<32>>,
    server_hs: Option<Secret<32>>,
    client_ap: Option<Secret<32>>,
    server_ap: Option<Secret<32>>,
    read: Option<Protection>,
    write: Option<Protection>,
    read_is_application: bool,
    peer_key: Option<PeerKey>,
    certificate_requested: bool,
    scheme: Option<SignatureScheme>,
    alpn: Option<Vec<u8>>,
    max_fragment: usize,
    incoming: Vec<u8>,
    incoming_start: usize,
    record: Vec<u8>,
    handshake_buf: Vec<u8>,
    plaintext: Vec<u8>,
    plaintext_start: usize,
    output: Vec<u8>,
    output_start: usize,
    read_closed: bool,
    write_closed: bool,
    error: Option<TlsError>,
    post_handshake_run: usize,
    key_update_due: bool,
    /// Derived values by name (`Client::log`), for the RFC 8448 trace tests.
    #[cfg(sloptls_test_hooks)]
    pub(crate) log: Vec<(&'static str, Vec<u8>)>,
}

/// The order n of P-256 (FIPS 186-5 / SEC 2), big-endian: a private key must be in
/// [1, n - 1] (D-110).
const P256_ORDER: [u8; 32] = [
    0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17,
    0x9e, 0x84, 0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x51,
];

/// Whether 32 big-endian bytes are in [1, n - 1], without a branch on their value.
fn p256_private_in_range(k: &[u8; 32]) -> bool {
    let mut borrow: u32 = 0;
    let mut any: u8 = 0;
    for i in (0..32).rev() {
        let d = u32::from(k[i]).wrapping_sub(u32::from(P256_ORDER[i])).wrapping_sub(borrow);
        borrow = (d >> 8) & 1;
        any |= k[i];
    }
    // k < n exactly when k - n borrows; k != 0 when some byte is non-zero.
    (borrow & u32::from(any != 0)) == 1
}

impl From<Reason> for TlsError {
    fn from(r: Reason) -> TlsError {
        TlsError::Fatal(r)
    }
}

fn crypto_failure<T>(_: T) -> TlsError {
    TlsError::Fatal(Reason::Crypto)
}

impl Client {
    /// Starts a connection: draws the client random and the key-exchange private keys
    /// from `random` and queues the first ClientHello in [`Client::output`].
    pub fn new(config: Config, random: &mut dyn Random) -> Result<Client, TlsError> {
        let mut client_random = [0u8; 32];
        random.fill(&mut client_random).map_err(|_| TlsError::Random)?;
        let mut x25519 = Secret::<32>::zero();
        random.fill(&mut x25519.0).map_err(|_| TlsError::Random)?;
        // P-256 private key by rejection sampling (FIPS 186-5 A.2.2): a draw outside
        // [1, n - 1] has probability below 2^-32.
        let mut p256 = Secret::<32>::zero();
        let mut tries = 0;
        loop {
            random.fill(&mut p256.0).map_err(|_| TlsError::Random)?;
            if p256_private_in_range(&p256.0) {
                break;
            }
            tries += 1;
            if tries == 8 {
                return Err(TlsError::Random);
            }
        }
        let x25519_public = crypto::x25519_public(&x25519).map_err(|_| TlsError::Fatal(Reason::Crypto))?;
        let server_name = match &config.server_name {
            ServerName::Dns(name) => Some(name.as_bytes().to_vec()),
            // RFC 6066 3: literal IP addresses are not permitted in HostName.
            ServerName::Ipv4(_) | ServerName::Ipv6(_) => None,
        };
        let offer = Offer {
            random: client_random,
            // No middlebox compatibility mode (D-117 open question O-18).
            session_id: Vec::new(),
            suites: OFFERED_SUITES.iter().map(|s| s.to_u16()).collect(),
            groups: OFFERED_GROUPS.iter().map(|g| g.to_u16()).collect(),
            shares: alloc::vec![Share { group: NamedGroup::X25519, public: x25519_public.to_vec() }],
            signature_algorithms: scheme::CERTIFICATE_VERIFY_SCHEMES.iter().map(|s| s.to_u16()).collect(),
            signature_algorithms_cert: scheme::CERTIFICATE_SIGNATURE_SCHEMES.iter().map(|s| s.to_u16()).collect(),
            alpn: alloc::vec![ALPN_HTTP11.to_vec()],
            server_name,
            cookie: None,
            extensions: TypeSet::new(),
        };
        let keys = alloc::vec![(NamedGroup::X25519, x25519), (NamedGroup::Secp256r1, p256)];
        let mut client = Client::start(Auth::Anchors(config.anchors), config.server_name, config.now, offer, keys);
        client.send_client_hello(false)?;
        Ok(client)
    }

    pub(crate) fn start(auth: Auth, server_name: ServerName, now: UnixTime, offer: Offer, keys: Vec<(NamedGroup, Secret<32>)>) -> Client {
        Client {
            state: State::ServerHello,
            auth,
            server_name,
            now,
            offer,
            keys,
            hello_retry: None,
            #[cfg(sloptls_test_hooks)]
            replay_hellos: Vec::new(),
            transcript: Sha256::new(),
            suite: None,
            group: None,
            handshake_secret: None,
            client_hs: None,
            server_hs: None,
            client_ap: None,
            server_ap: None,
            read: None,
            write: None,
            read_is_application: false,
            peer_key: None,
            certificate_requested: false,
            scheme: None,
            alpn: None,
            max_fragment: MAX_PLAINTEXT,
            incoming: Vec::new(),
            incoming_start: 0,
            record: Vec::new(),
            handshake_buf: Vec::new(),
            plaintext: Vec::new(),
            plaintext_start: 0,
            output: Vec::new(),
            output_start: 0,
            read_closed: false,
            write_closed: false,
            error: None,
            post_handshake_run: 0,
            key_update_due: false,
            #[cfg(sloptls_test_hooks)]
            log: Vec::new(),
        }
    }

    #[cfg(sloptls_test_hooks)]
    fn note(&mut self, label: &'static str, value: &[u8]) {
        self.log.push((label, value.to_vec()));
    }

    #[cfg(not(sloptls_test_hooks))]
    fn note(&mut self, _label: &'static str, _value: &[u8]) {}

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
                // RFC 8446 5.3, 5.5; no KeyUpdate is initiated (O-23).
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
    /// close_notify this is [`TlsError::Truncated`] (D-117 open question O-25).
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
    fn abort(&mut self, error: TlsError) -> TlsError {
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

    fn send_alert(&mut self, alert: AlertDescription) -> Result<(), TlsError> {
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

    fn seal(&mut self, content_type: u8, data: &[u8]) -> Result<(), TlsError> {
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
    fn send_plain_handshake(&mut self, msg: &[u8], version: u16) {
        for chunk in msg.chunks(MAX_PLAINTEXT) {
            self.output.push(content::HANDSHAKE);
            self.output.extend_from_slice(&version.to_be_bytes());
            self.output.extend_from_slice(&(chunk.len() as u16).to_be_bytes());
            self.output.extend_from_slice(chunk);
        }
    }

    fn send_protected_handshake(&mut self, msg: &[u8]) -> Result<(), TlsError> {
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
    fn flush_key_update(&mut self) -> Result<(), TlsError> {
        if !self.key_update_due || self.error.is_some() || self.write_closed {
            return Ok(());
        }
        self.key_update_due = false;
        let msg = message::handshake(kind::KEY_UPDATE, &[0]);
        let result = self.send_protected_handshake(&msg).and_then(|()| self.update_write_key());
        result.map_err(|e| self.abort(e))
    }

    fn update_write_key(&mut self) -> Result<(), TlsError> {
        let current = self.client_ap.as_ref().ok_or(TlsError::Fatal(Reason::Crypto))?;
        let next = keyschedule::next_traffic_secret(current).map_err(crypto_failure)?;
        let aead = self.suite.ok_or(TlsError::Fatal(Reason::Crypto))?.aead();
        self.write = Some(Protection::new(aead, &next).map_err(crypto_failure)?);
        self.note("client traffic update", &next.0);
        self.client_ap = Some(next);
        Ok(())
    }

    // ---------------------------------------------------------------- receiving

    /// Processes every complete record in `incoming` while no application data waits
    /// to be read.
    fn process(&mut self) -> Result<(), TlsError> {
        let result = self.process_records();
        if self.incoming_start > 0 {
            self.incoming.drain(..self.incoming_start);
            self.incoming_start = 0;
        }
        result.map_err(|e| self.abort(e))
    }

    fn process_records(&mut self) -> Result<(), TlsError> {
        loop {
            if self.error.is_some() || self.read_closed || self.plaintext_start < self.plaintext.len() {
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
    fn check_record_type(&self, ty: u8) -> Result<bool, TlsError> {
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

    fn handle_record(&mut self, ty: u8, header: &[u8; HEADER_LEN], body: &mut [u8]) -> Result<(), TlsError> {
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
                        self.post_handshake_run = 0;
                        self.plaintext.extend_from_slice(data);
                        Ok(())
                    }
                    content::CHANGE_CIPHER_SPEC => Err(Reason::Unexpected("protected change_cipher_spec").into()),
                    _ => Err(Reason::Unexpected("unknown inner content type").into()),
                }
            }
        }
    }

    fn handle_alert(&mut self, data: &[u8]) -> Result<(), TlsError> {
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
    fn handle_handshake_data(&mut self, data: &[u8]) -> Result<(), TlsError> {
        if data.is_empty() {
            return Err(Reason::Unexpected("empty handshake record").into());
        }
        let mut rest = data;
        if !self.handshake_buf.is_empty() {
            if self.handshake_buf.len() < 4 {
                let take = (4 - self.handshake_buf.len()).min(rest.len());
                self.handshake_buf.extend_from_slice(&rest[..take]);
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
            self.handshake_buf.extend_from_slice(&rest[..take]);
            rest = &rest[take..];
            if self.handshake_buf.len() < 4 + len {
                return Ok(());
            }
            let msg = core::mem::take(&mut self.handshake_buf);
            self.handle_message(&msg, rest.is_empty())?;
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
            self.handshake_buf.extend_from_slice(rest);
            break;
        }
        Ok(())
    }

    /// Dispatches one complete handshake message. `end_of_record`: no further
    /// handshake bytes follow in the same record (required before a key change, 5.1).
    fn handle_message(&mut self, msg: &[u8], end_of_record: bool) -> Result<(), TlsError> {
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

    // ---------------------------------------------------------------- hello

    /// The supported_versions data of an extension list, read before the list is
    /// checked so that a TLS 1.2 ServerHello is recognised first.
    fn find_supported_versions(list: Option<&[u8]>) -> Result<Option<&[u8]>, TlsError> {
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
    fn check_hello_common(&self, sh: &message::ServerHello<'_>, versions: &[u8]) -> Result<CipherSuite, TlsError> {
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

    fn on_server_hello(&mut self, msg: &[u8], body: &[u8], end_of_record: bool) -> Result<(), TlsError> {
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

    fn on_hello_retry(&mut self, msg: &[u8], sh: &message::ServerHello<'_>) -> Result<(), TlsError> {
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

    // ---------------------------------------------------------------- server flight

    fn on_encrypted_extensions(&mut self, msg: &[u8], body: &[u8]) -> Result<(), TlsError> {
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
        // D-117 open question O-20: the offered protocol must be confirmed.
        if !self.offer.alpn.is_empty() && self.alpn.is_none() {
            return Err(Reason::NoApplicationProtocol.into());
        }
        self.transcript.update(msg);
        self.state = State::CertificateOrRequest;
        Ok(())
    }

    fn on_certificate_request(&mut self, msg: &[u8], body: &[u8]) -> Result<(), TlsError> {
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

    fn on_certificate(&mut self, msg: &[u8], body: &[u8]) -> Result<(), TlsError> {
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

    fn on_certificate_verify(&mut self, msg: &[u8], body: &[u8]) -> Result<(), TlsError> {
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

    fn on_finished(&mut self, msg: &[u8], body: &[u8], end_of_record: bool) -> Result<(), TlsError> {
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
        let fin = message::handshake(kind::FINISHED, &verify);
        self.transcript.update(&fin);
        self.send_protected_handshake(&fin)?;
        self.write = Some(Protection::new(aead, &client_ap).map_err(crypto_failure)?);
        self.server_hs = None;
        self.client_ap = Some(client_ap);
        self.server_ap = Some(server_ap);
        self.state = State::Connected;
        Ok(())
    }

    // ---------------------------------------------------------------- post-handshake

    fn count_post_handshake(&mut self) -> Result<(), TlsError> {
        self.post_handshake_run += 1;
        if self.post_handshake_run > MAX_POST_HANDSHAKE_RUN {
            return Err(Reason::TooManyPostHandshakeMessages.into());
        }
        Ok(())
    }

    fn on_new_session_ticket(&mut self, body: &[u8]) -> Result<(), TlsError> {
        let list = message::new_session_ticket(body)?;
        extension::parse(list, Message::NewSessionTicket, &self.offer.extensions)?;
        // No resumption (owners' decision): the ticket is checked and dropped.
        self.count_post_handshake()
    }

    fn on_key_update(&mut self, body: &[u8], end_of_record: bool) -> Result<(), TlsError> {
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
}
