//! The one place where a repository URL's scheme selects a transport (Stage 8
//! #10 part 2, D-118; Stage 8 #13 part 6, D-120): a local directory (D-114) or
//! the network (`repo_http.rs`: `http://`, and `https://` over TLS verified
//! against the repository's own CA certificates).
use crate::{
    repo_config::{self, Entry},
    repo_http::HttpRepository,
    repo_metadata::{Location, Target},
    repository::{FetchError, LocalDirectory, Transport},
    url::Url,
};
use alloc::{format, rc::Rc, string::String, vec, vec::Vec};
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

    /// Why the last failed fetch failed, naming each server tried (network only).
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
    /// The network: the URL on every server to try, in order. A relative path in
    /// a network repository is tried below its URL and then each mirror; an
    /// absolute URL (any repository) is that one URL only, since mirrors are base
    /// URLs of the repository's own files (D-118). `https://` URLs are fetched
    /// with the CA certificates of the repository the entry belongs to.
    Http(Vec<Url>),
    /// Not fetchable (the message says why).
    Unsupported(String),
}

/// The source of `target`'s archive in repository `entry`. An absolute location
/// must keep the repository's protection (D-120): an `https://` repository's
/// archive at an `http://` URL is refused as a downgrade (as D-119 refuses a
/// redirect from `https://` to `http://`), and an `https://` archive URL needs a
/// repository with CA certificates, so only an `https://` repository can use one.
pub fn archive_source<'a>(entry: &Entry, target: &'a Target) -> ArchiveSource<'a> {
    let https = repo_config::is_https(&entry.url);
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
        Location::Url(url) => match Url::parse(url) {
            Ok(u) if u.is_https() == https => ArchiveSource::Http(vec![u]),
            Ok(_) if https => ArchiveSource::Unsupported(format!(
                "its location {} is an http:// URL, which an https:// repository does not use (refused as a downgrade)",
                url
            )),
            Ok(_) => ArchiveSource::Unsupported(format!(
                "its location {} is an https:// URL, and only an https:// repository (added with --ca FILE) can verify an HTTPS server",
                url
            )),
            Err(e) => ArchiveSource::Unsupported(format!("its location {} is not usable ({})", url, e.text())),
        },
    }
}
