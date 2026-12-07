//! Test-only entry points (D-117), compiled only with `--cfg sloptls_test_hooks`: the
//! Makefile builds that variant as `build/lib/hooks/libsloptls.rlib` for the test
//! programs that need them (`sloptls-trace`: the RFC 8448 traces and the scripted-server
//! tests; `sloptls-fuzz`). The production library has none of this: no way to inject
//! random bytes, to replace the certificate check, to send a recorded ClientHello or to
//! set a sequence number. `scripts/tests/sloptls-hooks-probe.py` proves it: every item
//! compiled only here fails to compile against the production library.
//!
//! [`Client::with_random`] takes the random bytes from a [`Random`] the test gives
//! (fixed bytes make every handshake reproducible); [`Client::with_test_verify`] also
//! replaces the certificate and CertificateVerify checks.
//!
//! A replay sends recorded ClientHello bytes instead of building them (RFC 8448's
//! clients offer more than this client does, and its transcript hashes depend on
//! those exact bytes), takes what was offered from those bytes, uses the recorded
//! private keys, and checks the certificate and CertificateVerify with functions the
//! test supplies (RFC 8448's server key has 1,024 bits, which the production policy
//! refuses; the test verifies it with slopcrypto's test-only RSA entry, D-110).

use alloc::vec::Vec;

use crate::alert::{Reason, TlsError};
use crate::client::{Auth, Client, Config, Offer, Share};
use crate::codec::Reader;
use crate::crypto::{self, Secret};
use crate::error::{Error, ErrorKind};
use crate::extension::{self, TypeSet};
use crate::host::ServerName;
use crate::message;
use crate::suite::NamedGroup;
use crate::time::UnixTime;

/// A random source that could not deliver.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct RandomFailure;

/// A source of random bytes for a test connection.
pub trait Random {
    /// Fills `out` completely, or fails.
    fn fill(&mut self, out: &mut [u8]) -> Result<(), RandomFailure>;
}

/// A replacement CertificateVerify check: (leaf certificate DER, scheme, signed
/// content, signature).
pub type SignatureCheck = fn(&[u8], u16, &[u8], &[u8]) -> Result<(), ErrorKind>;

/// Replacement checks for the server's certificate list and CertificateVerify.
pub struct TestVerify {
    pub chain: fn(&[&[u8]]) -> Result<(), Error>,
    pub signature: SignatureCheck,
}

/// A recorded client side.
pub struct Replay {
    /// ClientHello handshake messages (with headers) to send, in order: the first,
    /// and the second after a HelloRetryRequest.
    pub hellos: Vec<Vec<u8>>,
    /// The client's private key for each group a share is sent for.
    pub keys: Vec<(NamedGroup, [u8; 32])>,
    pub verify: TestVerify,
    pub server_name: ServerName,
    pub now: UnixTime,
}

impl Client {
    /// [`Client::new`] with the random bytes from `random`.
    pub fn with_random(config: Config, random: &mut dyn Random) -> Result<Client, TlsError> {
        Client::create(config, &mut |out: &mut [u8]| random.fill(out).is_ok())
    }

    /// [`Client::with_random`] with the certificate list and CertificateVerify checked
    /// by `verify` instead of the trust anchors (`config.anchors` is unused).
    pub fn with_test_verify(config: Config, random: &mut dyn Random, verify: TestVerify) -> Result<Client, TlsError> {
        let mut client = Client::with_random(config, random)?;
        client.set_auth(Auth::Test(verify));
        Ok(client)
    }

    /// Starts a connection that sends the recorded ClientHello.
    pub fn replay(r: Replay) -> Result<Client, TlsError> {
        let keys = r.keys.iter().map(|(g, k)| (*g, Secret::from_slice(k))).collect();
        let offer = Offer {
            random: [0; 32],
            session_id: Vec::new(),
            suites: Vec::new(),
            groups: Vec::new(),
            shares: Vec::new(),
            signature_algorithms: Vec::new(),
            signature_algorithms_cert: Vec::new(),
            alpn: Vec::new(),
            server_name: None,
            cookie: None,
            extensions: TypeSet::new(),
        };
        let mut client = Client::start(Auth::Test(r.verify), r.server_name, r.now, offer, keys);
        client.replay_hellos = r.hellos;
        client.send_client_hello(false)?;
        Ok(client)
    }

    /// Every derived value the connection noted, by name, in order.
    pub fn log(&self) -> &[(&'static str, Vec<u8>)] {
        &self.log
    }
}

fn bad(_: crate::codec::Short) -> TlsError {
    TlsError::Fatal(Reason::Crypto)
}

/// Takes the offer from a recorded ClientHello (RFC 8446 4.1.2). A share whose public
/// value does not match the recorded private key, or a malformed hello, is a broken
/// test: [`Reason::Crypto`].
pub(crate) fn adopt_hello(client: &mut Client, hello: &[u8]) -> Result<(), TlsError> {
    let mut r = Reader::new(hello);
    if r.u8().map_err(bad)? != message::kind::CLIENT_HELLO {
        return Err(TlsError::Fatal(Reason::Crypto));
    }
    let mut body = Reader::new(r.vec24().map_err(bad)?);
    r.finish().map_err(bad)?;
    body.u16().map_err(bad)?;
    let offer = &mut client.offer;
    offer.random.copy_from_slice(body.bytes(32).map_err(bad)?);
    offer.session_id = body.vec8().map_err(bad)?.to_vec();
    offer.suites = body.vec16().map_err(bad)?.chunks(2).map(|c| u16::from(c[0]) << 8 | u16::from(c[1])).collect();
    body.vec8().map_err(bad)?;
    let mut exts = Reader::new(body.vec16().map_err(bad)?);
    body.finish().map_err(bad)?;
    let mut set = TypeSet::new();
    let list16 = |d: &[u8]| message::u16_list(d, "replay").map_err(|_| TlsError::Fatal(Reason::Crypto));
    while !exts.is_empty() {
        let ty = exts.u16().map_err(bad)?;
        let data = exts.vec16().map_err(bad)?;
        set.insert(ty);
        let mut d = Reader::new(data);
        match ty {
            extension::SERVER_NAME => {
                let mut list = Reader::new(d.vec16().map_err(bad)?);
                list.u8().map_err(bad)?;
                offer.server_name = Some(list.vec16().map_err(bad)?.to_vec());
            }
            extension::SUPPORTED_GROUPS => offer.groups = list16(data)?,
            extension::SIGNATURE_ALGORITHMS => offer.signature_algorithms = list16(data)?,
            extension::SIGNATURE_ALGORITHMS_CERT => offer.signature_algorithms_cert = list16(data)?,
            extension::ALPN => {
                let mut list = Reader::new(d.vec16().map_err(bad)?);
                offer.alpn.clear();
                while !list.is_empty() {
                    offer.alpn.push(list.vec8().map_err(bad)?.to_vec());
                }
            }
            extension::KEY_SHARE => {
                let mut list = Reader::new(d.vec16().map_err(bad)?);
                offer.shares.clear();
                while !list.is_empty() {
                    let group = list.u16().map_err(bad)?;
                    let public = list.vec16().map_err(bad)?;
                    let group = NamedGroup::from_u16(group).ok_or(TlsError::Fatal(Reason::Crypto))?;
                    let private = client.keys.iter().find(|k| k.0 == group).map(|k| &k.1).ok_or(TlsError::Fatal(Reason::Crypto))?;
                    let expected = match group {
                        NamedGroup::X25519 => crypto::x25519_public(private).map(|p| p.to_vec()),
                        NamedGroup::Secp256r1 => crypto::p256_public(private).map(|p| p.to_vec()),
                    }
                    .map_err(|_| TlsError::Fatal(Reason::Crypto))?;
                    if expected != public {
                        return Err(TlsError::Fatal(Reason::Crypto));
                    }
                    offer.shares.push(Share { group, public: public.to_vec() });
                }
            }
            _ => {}
        }
    }
    offer.extensions = set;
    Ok(())
}
