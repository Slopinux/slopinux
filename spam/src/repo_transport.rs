//! The one place where a repository URL's scheme selects a transport (Stage 8
//! #10 part 2, D-118; Stage 8 #13 part 6, D-120): a local directory (D-114) or
//! the network (`repo_http.rs`: `http://`, and `https://` over TLS verified
//! against the repository's own stored CA certificates).
use crate::{
    repo_config::{self, Entry},
    repo_http::HttpRepository,
    repo_metadata::{Location, Target},
    repository::{FetchError, LocalDirectory, Transport},
    url::Url,
};
use alloc::{format, rc::Rc, string::String, vec::Vec};
use sloptls::TrustAnchors;

/// A configured repository's transport.
pub enum RepoTransport {
    Local(LocalDirectory),
    Http(HttpRepository),
}

impl RepoTransport {
    /// The transport of a repository URL (and its mirrors) as stored, with the
    /// repository's CA certificates (`repos::Repos::anchors`): exactly for an
    /// `https://` URL, which is refused without them (D-120). Opening a network
    /// repository opens no connection: one is made per file fetched.
    pub fn open(url: &str, mirrors: &[String], anchors: Option<Rc<TrustAnchors>>) -> Result<RepoTransport, FetchError> {
        if repo_config::is_remote(url) {
            HttpRepository::new(url, mirrors, anchors).map(RepoTransport::Http)
        } else if anchors.is_some() {
            Err(FetchError::Refused)
        } else {
            LocalDirectory::open(url).map(RepoTransport::Local)
        }
    }

    /// Every server whose certificate was refused while another one delivered
    /// a file (network only, D-120).
    pub fn warnings(&self) -> &[String] {
        match self {
            RepoTransport::Local(_) => &[],
            RepoTransport::Http(h) => h.warnings(),
        }
    }

    /// Why the last failed fetch failed, naming each server tried (HTTP only).
    pub fn failure(&self) -> Option<&str> {
        match self {
            RepoTransport::Local(_) => None,
            RepoTransport::Http(h) => h.failure(),
        }
    }
}

impl Transport for RepoTransport {
    fn fetch(&mut self, path: &str, max: usize) -> Result<Vec<u8>, FetchError> {
        match self {
            RepoTransport::Local(t) => t.fetch(path, max),
            RepoTransport::Http(t) => t.fetch(path, max),
        }
    }

    fn fetch_listed(&mut self, path: &str, length: u64, sha256: &[u8; 32]) -> Result<Vec<u8>, FetchError> {
        match self {
            RepoTransport::Local(t) => t.fetch_listed(path, length, sha256),
            RepoTransport::Http(t) => t.fetch_listed(path, length, sha256),
        }
    }
}

/// Where a targets entry's archive is read from.
pub enum ArchiveSource<'a> {
    /// A relative path in a local-directory repository.
    Local(&'a str),
    /// The network: the URL on every server to try, in order: a relative path in
    /// an `http://` or `https://` repository below its URL and then each mirror
    /// (all of the URL's scheme; `https://` ones verified against the
    /// repository's CA certificates). An archive named by a
    /// full URL is `Unsupported` in every repository (D-118).
    Http(Vec<Url>),
    /// Not fetchable by this version (the message says why).
    Unsupported(String),
}

/// The source of `target`'s archive in repository `entry`.
pub fn archive_source<'a>(entry: &Entry, target: &'a Target) -> ArchiveSource<'a> {
    match target.location() {
        Location::Path(path) if repo_config::is_remote(&entry.url) => {
            let urls = core::iter::once(&entry.url)
                .chain(&entry.mirrors)
                .map(|base| Url::parse(base).and_then(|b| b.child(path)))
                .collect::<Result<Vec<_>, _>>();
            match urls {
                Ok(urls) => ArchiveSource::Http(urls),
                Err(e) => ArchiveSource::Unsupported(format!(
                    "its location {} cannot be fetched over HTTP ({})",
                    path,
                    e.text()
                )),
            }
        }
        Location::Path(path) => ArchiveSource::Local(path),
        // Archives come only from the repository's own servers (owners' answer of
        // 2026-12-07): a full URL is refused for both kinds, and a local directory
        // causes no network request. An HTTP repository's update accepts such an
        // entry (owners' answer 171.b, 2026-12-11; repo_cli.rs); only installing
        // that package is refused, here, before any request is made.
        Location::Url(url) => ArchiveSource::Unsupported(format!(
            "its location {} is a full URL; archives come only from the repository itself",
            url
        )),
    }
}
