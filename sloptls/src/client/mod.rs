//! The TLS 1.3 client connection (RFC 8446): a sans-I/O state machine.
//!
//! The [`Client`] never touches a socket or a clock. The caller feeds it the bytes it
//! received ([`Client::receive`], [`Client::receive_eof`]), sends what
//! [`Client::output`] holds and reports how much went out ([`Client::consume_output`]),
//! reads decrypted application data with [`Client::read`] and hands data to encrypt to
//! [`Client::write`]. The time for certificate validation is given when the connection
//! is created; the random bytes always come from the kernel (`slop_getrandom`). A
//! non-blocking caller can drive many connections. (Only the test build,
//! `--cfg sloptls_test_hooks`, can inject random bytes, to make handshakes reproducible.)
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
//! before Connected  -- close() --> Failed (user_canceled and close_notify queued)
//! ```
//!
//! Limits and the open questions behind them are in `docs/sloptls/README.md` and D-117.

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
use crate::limits::{MAX_CHAIN, MAX_EMPTY_RECORDS, MAX_HANDSHAKE_MESSAGE, MAX_PENDING_OUTPUT, MAX_POST_HANDSHAKE_RUN, MAX_TICKETS};
use crate::message::{self, kind, ClientHelloContent};
use crate::path::verify_server;
use crate::record::{content, Protection, RecordError, HEADER_LEN, MAX_CIPHERTEXT, MAX_PLAINTEXT, MAX_RECORD};
use crate::scheme::{self, ServerKey, SignatureScheme};
use crate::suite::{CipherSuite, NamedGroup, OFFERED_GROUPS, OFFERED_SUITES};
use crate::time::UnixTime;

mod flight;
mod hello;
mod io;
mod post;
mod records;

/// The application protocol offered with ALPN (owners' decision of 2026-12-07).
pub const ALPN_HTTP11: &[u8] = b"http/1.1";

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

/// The server's answer to the ALPN offer (RFC 7301; D-117 T-3). A server that does
/// not confirm the offered "http/1.1" is refused with no_application_protocol (owners'
/// answer 138.a of 2026-12-11), so a connection made by [`Client::new`] always
/// reports `Confirmed(b"http/1.1")`.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Alpn {
    /// The server selected this offered protocol.
    Confirmed(Vec<u8>),
    /// Nothing was offered, so nothing was confirmed: only the RFC 8448 replays of the
    /// test build, whose recorded ClientHellos offer no ALPN.
    NotConfirmed,
}

/// The parameters of a completed handshake.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Negotiated {
    pub suite: CipherSuite,
    pub group: NamedGroup,
    pub signature_scheme: Option<SignatureScheme>,
    /// The protocol the server confirmed with ALPN (D-117 T-3).
    pub alpn: Alpn,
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
    /// The alert actually queued when the connection failed ([`Client::alert_sent`]).
    alert_sent: Option<AlertDescription>,
    /// The transport ended ([`Client::receive_eof`]).
    eof: bool,
    /// Application data bytes delivered by [`Client::read`].
    delivered: u64,
    /// Post-handshake messages since the last non-empty application data record.
    post_handshake_run: usize,
    /// NewSessionTicket messages and empty application data records so far.
    tickets: usize,
    empty_records: usize,
    /// The server asked for a KeyUpdate; one is sent before the next application data
    /// (RFC 8446 4.6.3: several requests while silent are answered once).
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

/// Grows `v` (if needed) by moving its content to a new allocation and wiping the old
/// one, then appends `data`: decrypted data never stays behind in freed memory.
pub(crate) fn append_wiping(v: &mut Vec<u8>, data: &[u8]) {
    if v.capacity() - v.len() < data.len() {
        let mut bigger = Vec::with_capacity((v.len() + data.len()).max(2 * v.capacity()));
        bigger.extend_from_slice(v);
        wipe_all(v);
        *v = bigger;
    }
    v.extend_from_slice(data);
}

/// Wipes the whole allocation of `v` (its spare capacity too) and empties it.
pub(crate) fn wipe_all(v: &mut Vec<u8>) {
    let capacity = v.capacity();
    v.resize(capacity, 0);
    crypto::wipe(v);
    v.clear();
}

impl Client {
    /// Starts a connection: draws the client random and the key-exchange private keys
    /// from the kernel (getrandom(2) through `slop_getrandom`) and queues the first
    /// ClientHello in [`Client::output`]. [`TlsError::Random`] if the kernel's random
    /// source fails.
    pub fn new(config: Config) -> Result<Client, TlsError> {
        Client::create(config, &mut |out: &mut [u8]| crypto::getrandom(out).is_ok())
    }

    /// [`Client::new`] with the random bytes from `fill` (false: the source failed).
    /// Only the test build passes anything but the kernel's source (`hooks.rs`).
    pub(crate) fn create(config: Config, fill: &mut dyn FnMut(&mut [u8]) -> bool) -> Result<Client, TlsError> {
        let mut draw = |out: &mut [u8]| if fill(out) { Ok(()) } else { Err(TlsError::Random) };
        let mut client_random = [0u8; 32];
        draw(&mut client_random)?;
        let mut x25519 = Secret::<32>::zero();
        draw(&mut x25519.0)?;
        // P-256 private key by rejection sampling (FIPS 186-5 A.2.2): a draw outside
        // [1, n - 1] has probability below 2^-32.
        let mut p256 = Secret::<32>::zero();
        let mut tries = 0;
        loop {
            draw(&mut p256.0)?;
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
            // No middlebox compatibility mode (D-117 open question T-1).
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
            alert_sent: None,
            eof: false,
            delivered: 0,
            post_handshake_run: 0,
            tickets: 0,
            empty_records: 0,
            key_update_due: false,
            #[cfg(sloptls_test_hooks)]
            log: Vec::new(),
        }
    }

    #[cfg(sloptls_test_hooks)]
    pub(crate) fn set_auth(&mut self, auth: Auth) {
        self.auth = auth;
    }

    #[cfg(sloptls_test_hooks)]
    fn note(&mut self, label: &'static str, value: &[u8]) {
        self.log.push((label, value.to_vec()));
    }

    #[cfg(not(sloptls_test_hooks))]
    fn note(&mut self, _label: &'static str, _value: &[u8]) {}
}

/// Unread application data, the handshake reassembly buffer and the record scratch
/// buffer are wiped when the connection is dropped (the secrets wipe themselves,
/// [`Secret`]). Application data stays readable until then, also after a failure.
impl Drop for Client {
    fn drop(&mut self) {
        wipe_all(&mut self.plaintext);
        wipe_all(&mut self.handshake_buf);
        wipe_all(&mut self.record);
    }
}
