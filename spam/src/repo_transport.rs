//! The one place where a repository URL's scheme selects a transport (Stage 8
//! #10 part 2, D-118): a local directory (D-114) or HTTP (`repo_http.rs`).
//! `https://` is refused before it gets here (repo_config::location) until the
//! HTTPS integration adds it: that integration changes `open` and
//! `archive_source` and nothing else in the repository code.
use crate::{
    repo_config::{self, Entry},
    repo_http::HttpRepository,
    repo_metadata::{Location, Target},
    repository::{FetchError, LocalDirectory, Transport},
    url::{Url, UrlError},
};
use alloc::{format, string::String, vec, vec::Vec};

/// A configured repository's transport.
pub enum RepoTransport {
    Local(LocalDirectory),
    Http(HttpRepository),
}

impl RepoTransport {
    /// The transport of a repository URL (and its mirrors) as stored. Opening
    /// an HTTP repository opens no connection: one is made per file fetched.
    pub fn open(url: &str, mirrors: &[String]) -> Result<RepoTransport, FetchError> {
        if repo_config::is_http(url) {
            HttpRepository::new(url, mirrors).map(RepoTransport::Http)
        } else {
            LocalDirectory::open(url).map(RepoTransport::Local)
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
    /// HTTP: the URL on every server to try, in order. A relative path in an
    /// HTTP repository is tried below its URL and then each mirror; an absolute
    /// `http://` URL (any repository) is that one URL only, since mirrors are base
    /// URLs of the repository's own files (D-118).
    Http(Vec<Url>),
    /// Not fetchable by this version (the message says why).
    Unsupported(String),
}

/// The source of `target`'s archive in repository `entry`.
pub fn archive_source<'a>(entry: &Entry, target: &'a Target) -> ArchiveSource<'a> {
    match target.location() {
        Location::Path(path) if repo_config::is_http(&entry.url) => {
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
            Ok(u) => ArchiveSource::Http(vec![u]),
            Err(UrlError::HttpsUnsupported) => ArchiveSource::Unsupported(format!(
                "its location {} is an https:// URL; HTTPS arrives with Stage 8 work item 13",
                url
            )),
            Err(e) => ArchiveSource::Unsupported(format!("its location {} is not usable ({})", url, e.text())),
        },
    }
}
