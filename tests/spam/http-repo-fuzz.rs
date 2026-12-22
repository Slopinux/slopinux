//! Stage 8 #10 part 2 (D-118): the HTTP metadata transport against scripted
//! hostile servers. For each scenario 1 to 4 child processes (fork) each serve a
//! repository on 127.0.0.1 (each its own release: stale, fresh, rotated) and answer
//! each file with an independent scripted behaviour: the file, a chunked or
//! close-delimited copy, 404/410/500, a truncated body, junk then a closed
//! connection, a shorter close-delimited body, a flipped byte, extra bytes, a
//! redirect, a redirect loop, a redirect to https://, a malformed answer, no
//! answer, a huge length, or (at most once per scenario) silence; a server may also
//! be empty (404 for everything). Honest answers honour `Range`. The parent runs a
//! bootstrap (the pinned root looked for on every server) or an update through
//! `repo_cli::update_over` (passes over the servers) with the real HTTP transport
//! (`repo_http::HttpRepository`, the download library, sockets), and the same
//! operation through an in-memory model that states D-118's rules independently:
//! which server's copy each file comes from (the first that delivers it; a root
//! file's 404 from the first server is final; a pinned root needs its SHA-256; a
//! listed file only the exact signed bytes, never a splice; a pass that includes
//! the main address fails when the main address is down, owners' answer 170.b), how a failure is
//! classed (missing if any server said 404/410, else the last server's class), and
//! which update failures move a new pass to the next server. The trusted state
//! must be identical and the results equal (a transfer failure may differ only in
//! its detail, never in its role). Never a panic.
use super::repo_fixture::{self as fx, Keys, Release, Repo, NAME, NOW};
use super::Rng;
use alloc::{
    collections::BTreeMap,
    format,
    string::String,
    vec,
    vec::Vec,
};
use sloplibc::{ffi, net as c};
use spam::{
    http::Limits,
    package,
    repo_cli,
    repo_http::{self, HttpRepository},
    repo_metadata::Error,
    repo_transport::RepoTransport,
    repo_trust::{self, TrustedState},
    repository::{self, FetchError, Net, Transport},
};

extern "C" {
    // sys/socket.h (sloplibc): the test server's side of a connection.
    fn bind(fd: ffi::c_int, addr: *const ffi::c_void, len: c::socklen_t) -> ffi::c_int;
    fn listen(fd: ffi::c_int, backlog: ffi::c_int) -> ffi::c_int;
    fn accept(fd: ffi::c_int, addr: *mut ffi::c_void, len: *mut c::socklen_t) -> ffi::c_int;
    fn getsockname(fd: ffi::c_int, addr: *mut ffi::c_void, len: *mut c::socklen_t) -> ffi::c_int;
}

/// Short per-attempt limits for the scenarios (a silent server costs the idle
/// limit); restored afterwards.
const LIMITS: Limits = Limits { connect_ms: 2_000, idle_ms: 1_500, total_ms: 6_000 };

#[derive(Clone, Copy, Debug)]
enum Behaviour {
    Ok,
    Chunked,
    Close,
    Status(u16),
    Truncate(usize),
    CloseShort(usize),
    Flip(usize),
    Extra(usize),
    Redirect,
    Loop,
    Https,
    Garbage,
    Hangup,
    Huge,
    /// The file's full Content-Length, K junk bytes, then a closed connection.
    JunkCut(usize),
    /// Accepts and never answers.
    Silent,
}

/// What a behaviour delivers to a correct client.
#[derive(Clone, Debug)]
enum Delivered {
    Bytes(Vec<u8>),
    Missing,
    Failed,
    RedirectOrigin,
    TooLarge,
}

fn delivered(file: Option<&Vec<u8>>, b: Behaviour) -> Delivered {
    match (file, b) {
        (_, Behaviour::Status(404 | 410)) => Delivered::Missing,
        // Every configured server in this fixture uses HTTP. A change of
        // scheme is an unconfigured origin, even on the same host and port.
        (_, Behaviour::Https) => Delivered::RedirectOrigin,
        (
            _,
            Behaviour::Status(_)
            | Behaviour::Loop
            | Behaviour::Garbage
            | Behaviour::Hangup
            | Behaviour::Silent,
        ) => Delivered::Failed,
        (None, _) => Delivered::Missing,
        (Some(f), Behaviour::Ok | Behaviour::Chunked | Behaviour::Close | Behaviour::Redirect) => Delivered::Bytes(f.clone()),
        (Some(f), Behaviour::Truncate(k)) if k < f.len() => Delivered::Failed,
        (Some(f), Behaviour::Truncate(_)) => Delivered::Bytes(f.clone()),
        (Some(f), Behaviour::CloseShort(k)) => Delivered::Bytes(f[..k.min(f.len())].to_vec()),
        (Some(f), Behaviour::Flip(i)) => {
            let mut g = f.clone();
            let at = i % g.len().max(1);
            if let Some(byte) = g.get_mut(at) {
                *byte ^= 0x20;
            }
            Delivered::Bytes(g)
        }
        (Some(f), Behaviour::Extra(k)) => {
            let mut g = f.clone();
            g.extend(core::iter::repeat_n(b'x', k));
            Delivered::Bytes(g)
        }
        (Some(_), Behaviour::Huge) => Delivered::TooLarge,
        (Some(_), Behaviour::JunkCut(_)) => Delivered::Failed,
    }
}

/// One server's answer to a correct client, as a fetch result: `max` bounds a
/// file of unknown size; `listed` is a signed (length, SHA-256), which only the
/// exact bytes meet (anything else is that server's wrong file).
fn answer(d: Option<&Delivered>, max: usize, listed: Option<(u64, [u8; 32])>) -> Result<Vec<u8>, FetchError> {
    match d {
        None | Some(Delivered::Missing) => Err(FetchError::NotFound),
        Some(Delivered::Failed) => Err(FetchError::Io(5)),
        Some(Delivered::RedirectOrigin) => Err(FetchError::Network(Net::RedirectOrigin)),
        Some(Delivered::TooLarge) => Err(FetchError::TooLarge),
        Some(Delivered::Bytes(b)) => match listed {
            Some((length, sha256)) if b.len() as u64 == length && package::sha256(b) == sha256 => Ok(b.clone()),
            Some((length, _)) if b.len() as u64 > length => Err(FetchError::TooLarge),
            Some(_) => Err(FetchError::Mismatch),
            None if b.len() > max => Err(FetchError::TooLarge),
            None => Ok(b.clone()),
        },
    }
}

/// Several servers' failures as one result: missing if any said 404/410, else the
/// last one's class.
fn combined(failures: &[FetchError]) -> FetchError {
    if failures.contains(&FetchError::NotFound) {
        FetchError::NotFound
    } else {
        failures.last().copied().unwrap_or(FetchError::Io(5))
    }
}

/// Owners' answer 170.b (the agent's strictest reading): the main address is
/// down when its failure is no answer about the file (not a 404/410, not a copy
/// that is wrong or too large). A refused origin permits fallback (#216).
fn down(e: &FetchError) -> bool {
    !matches!(e, FetchError::NotFound | FetchError::Mismatch | FetchError::TooLarge | FetchError::Network(Net::RedirectOrigin))
}

/// The in-memory model of a repository on several servers (D-118's rules,
/// written here independently of `repo_http`).
struct Model {
    servers: Vec<BTreeMap<String, Delivered>>,
    first: usize,
    pin: Option<[u8; 32]>,
    delivered: Option<usize>,
}

impl Model {
    fn from(&mut self, range: core::ops::Range<usize>, path: &str, max: usize, listed: Option<(u64, [u8; 32])>) -> Result<Vec<u8>, FetchError> {
        let mut failures = Vec::new();
        for i in range {
            match answer(self.servers[i].get(path), max, listed) {
                Ok(b) => {
                    self.delivered = Some(i);
                    return Ok(b);
                }
                // The main address down: the mirrors are not asked (170.b).
                Err(e) if i == 0 && down(&e) => return Err(e),
                Err(e) => failures.push(e),
            }
        }
        Err(combined(&failures))
    }

    fn get(&mut self, path: &str, max: usize, listed: Option<(u64, [u8; 32])>) -> Result<Vec<u8>, FetchError> {
        self.delivered = None;
        let (first, n) = (self.first, self.servers.len());
        if !path.starts_with("metadata/root/") {
            return self.from(first..n, path, max, listed);
        }
        if let Some(pin) = self.pin {
            // Every server in turn: the pinned copy wins, else the first other copy.
            let mut other = None;
            let mut failures = Vec::new();
            for i in first..n {
                match answer(self.servers[i].get(path), max, None) {
                    Ok(b) if package::sha256(&b) == pin => {
                        self.delivered = Some(i);
                        return Ok(b);
                    }
                    Ok(b) => {
                        other.get_or_insert((i, b));
                    }
                    Err(e) if i == 0 && down(&e) => return Err(e),
                    Err(e) => failures.push(e),
                }
            }
            return match other {
                Some((i, b)) => {
                    self.delivered = Some(i);
                    Ok(b)
                }
                None => Err(combined(&failures)),
            };
        }
        // The next root: the first server's 404/410 is final; any other failure
        // asks the others.
        match answer(self.servers[first].get(path), max, None) {
            Ok(b) => {
                self.delivered = Some(first);
                Ok(b)
            }
            Err(FetchError::NotFound) => Err(FetchError::NotFound),
            Err(head) if first == 0 && down(&head) => Err(head),
            Err(head) => match self.from(first + 1..n, path, max, None) {
                Ok(b) => Ok(b),
                Err(rest) if first + 1 < n => Err(combined(&[head, rest])),
                Err(_) => Err(head),
            },
        }
    }
}

impl Transport for Model {
    fn fetch(&mut self, path: &str, max: usize) -> Result<Vec<u8>, FetchError> {
        self.get(path, max, None)
    }

    fn fetch_listed(&mut self, path: &str, length: u64, sha256: &[u8; 32]) -> Result<Vec<u8>, FetchError> {
        let max = usize::try_from(length).map_err(|_| FetchError::TooLarge)?;
        self.get(path, max, Some((length, *sha256)))
    }
}

/// D-118's table, stated here on its own: the failures of a server's copy that a
/// copy from another server could pass.
fn moves_on(e: &Error) -> bool {
    matches!(
        e,
        Error::Signature(_)
            | Error::Repository(_)
            | Error::Version(_)
            | Error::Rollback(_)
            | Error::Expired(_)
            | Error::Malformed(_)
            | Error::RootRotation
    )
}

/// The model's update: a pass from server `k`; a failure that moves on starts a
/// new pass after the server whose copy failed, from the state the pass left.
fn model_update(trusted: &TrustedState, model: &mut Model) -> (TrustedState, Result<(), Error>) {
    let mut state = trusted.clone();
    let mut k = 0;
    loop {
        model.first = k;
        let u = repo_trust::update(&state, model, NOW);
        state = u.state;
        match u.result {
            Err(e) if moves_on(&e) => {
                let from = model.delivered.unwrap_or(k).max(k);
                if from + 1 < model.servers.len() {
                    k = from + 1;
                    continue;
                }
                return (state, Err(e));
            }
            other => return (state, other),
        }
    }
}

/// The bytes the server sends for `path` (below `/r/`; `/x/` is a redirect target
/// that always serves the file). An honest answer (`Ok`, and the redirect target)
/// honours `Range: bytes=N-` (`range`); every other behaviour answers from zero.
fn response(
    files: &BTreeMap<String, Vec<u8>>,
    script: &BTreeMap<String, Behaviour>,
    path: &str,
    port: u16,
    range: Option<usize>,
) -> Vec<u8> {
    let (name, behaviour) = match (path.strip_prefix("/r/"), path.strip_prefix("/x/")) {
        (Some(n), _) => (n, script.get(n).copied().unwrap_or(Behaviour::Ok)),
        (_, Some(n)) => (n, Behaviour::Ok),
        _ => ("", Behaviour::Status(404)),
    };
    let head = |status: &str, fields: &str| format!("HTTP/1.1 {}\r\n{}\r\n", status, fields).into_bytes();
    match behaviour {
        Behaviour::Status(code) => return head(&format!("{} Scripted", code), "Content-Length: 0\r\n"),
        Behaviour::Loop => return head("301 Moved", &format!("Location: {}\r\nContent-Length: 0\r\n", path)),
        Behaviour::Https => {
            return head("302 Found", &format!("Location: https://127.0.0.1:{}{}\r\nContent-Length: 0\r\n", port, path))
        }
        Behaviour::Garbage => return b"HTTP/1.1 2x0 What\r\n\r\n".to_vec(),
        Behaviour::Hangup => return Vec::new(),
        Behaviour::Redirect => return head("302 Found", &format!("Location: /x/{}\r\nContent-Length: 0\r\n", name)),
        _ => {}
    }
    let Some(file) = files.get(name) else {
        return head("404 Not Found", "Content-Length: 0\r\n");
    };
    let n = file.len();
    let mut out;
    match (behaviour, range) {
        (Behaviour::Ok, Some(start)) if start >= n => {
            return head("416 Range Not Satisfiable", &format!("Content-Range: bytes */{}\r\nContent-Length: 0\r\n", n))
        }
        (Behaviour::Ok, Some(start)) => {
            out = head(
                "206 Partial Content",
                &format!("Content-Range: bytes {}-{}/{}\r\nContent-Length: {}\r\n", start, n - 1, n, n - start),
            );
            out.extend_from_slice(&file[start..]);
            return out;
        }
        _ => {}
    }
    match behaviour {
        Behaviour::JunkCut(k) => {
            out = head("200 OK", &format!("Content-Length: {}\r\n", n));
            out.extend(core::iter::repeat_n(b'J', k.min(n.saturating_sub(1))));
        }
        Behaviour::Chunked => {
            out = head("200 OK", "Transfer-Encoding: chunked\r\n");
            for piece in file.chunks(997) {
                out.extend(format!("{:x}\r\n", piece.len()).into_bytes());
                out.extend_from_slice(piece);
                out.extend_from_slice(b"\r\n");
            }
            out.extend_from_slice(b"0\r\n\r\n");
        }
        Behaviour::Close => {
            out = b"HTTP/1.0 200 OK\r\n\r\n".to_vec();
            out.extend_from_slice(file);
        }
        Behaviour::CloseShort(k) => {
            out = b"HTTP/1.0 200 OK\r\n\r\n".to_vec();
            out.extend_from_slice(&file[..k.min(n)]);
        }
        Behaviour::Truncate(k) => {
            out = head("200 OK", &format!("Content-Length: {}\r\n", n));
            out.extend_from_slice(&file[..k.min(n)]);
        }
        Behaviour::Huge => {
            out = head("200 OK", "Content-Length: 1000000000\r\n");
            out.extend_from_slice(&file[..n.min(100)]);
        }
        _ => {
            let body = match delivered(Some(file), behaviour) {
                Delivered::Bytes(b) => b,
                _ => file.clone(),
            };
            out = head("200 OK", &format!("Content-Length: {}\r\n", body.len()));
            out.extend(body);
        }
    }
    out
}

/// `N` of a `Range: bytes=N-` field in a request head.
fn range_of(head: &[u8]) -> Option<usize> {
    let text = core::str::from_utf8(head).ok()?;
    let line = text.split("\r\n").find(|l| l.len() > 6 && l[..6].eq_ignore_ascii_case("range:"))?;
    line[6..].trim().strip_prefix("bytes=")?.strip_suffix('-')?.parse().ok()
}

/// The scripted server, in a forked child: answers until it is killed. A silent
/// answer keeps the connection open and unanswered.
fn serve(listener: i32, files: &BTreeMap<String, Vec<u8>>, script: &BTreeMap<String, Behaviour>, port: u16) -> ! {
    let mut held: Vec<i32> = Vec::new();
    loop {
        // SAFETY: a listening socket; no peer address wanted.
        let fd = unsafe { accept(listener, core::ptr::null_mut(), core::ptr::null_mut()) };
        if fd < 0 {
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            // SAFETY: end only this child.
            unsafe { ffi::_exit(0) };
        }
        let mut head = Vec::new();
        let mut buffer = [0u8; 2048];
        while !head.windows(4).any(|w| w == b"\r\n\r\n") && head.len() < 8192 {
            // SAFETY: buffer is writable for its length.
            let n = unsafe { c::recv(fd, buffer.as_mut_ptr().cast(), buffer.len(), 0) };
            if n <= 0 {
                break;
            }
            head.extend_from_slice(&buffer[..n as usize]);
        }
        let line = head.split(|&b| b == b'\r').next().unwrap_or(&[]);
        let path = core::str::from_utf8(line).ok().and_then(|l| l.split(' ').nth(1)).unwrap_or("/");
        let silent = path
            .strip_prefix("/r/")
            .is_some_and(|n| matches!(script.get(n), Some(Behaviour::Silent)));
        if silent {
            held.push(fd);
            continue;
        }
        let reply = response(files, script, path, port, range_of(&head));
        let mut rest = &reply[..];
        while !rest.is_empty() {
            // SAFETY: rest is readable for its length.
            let n = unsafe { c::send(fd, rest.as_ptr().cast(), rest.len(), c::MSG_NOSIGNAL) };
            if n <= 0 {
                break;
            }
            rest = &rest[n as usize..];
        }
        // SAFETY: our own accepted descriptor.
        unsafe { ffi::close(fd) };
    }
}

/// A listening socket on 127.0.0.1 and its port.
fn listener() -> Result<(i32, u16), String> {
    // SAFETY: plain integer arguments.
    let fd = unsafe { c::socket(c::AF_INET, c::SOCK_STREAM | c::SOCK_CLOEXEC, 0) };
    if fd < 0 {
        return Err(format!("socket: errno {}", ffi::errno()));
    }
    let mut addr = c::SockaddrIn { sin_family: c::AF_INET as u16, sin_port: 0, sin_addr: [127, 0, 0, 1], sin_zero: [0; 8] };
    let size = core::mem::size_of::<c::SockaddrIn>() as c::socklen_t;
    let mut len = size;
    // SAFETY: addr is a sockaddr_in of `size` bytes; fd is ours.
    let ok = unsafe {
        bind(fd, (&addr as *const c::SockaddrIn).cast(), size) == 0
            && listen(fd, 16) == 0
            && getsockname(fd, (&mut addr as *mut c::SockaddrIn).cast(), &mut len) == 0
    };
    if !ok {
        let e = ffi::errno();
        // SAFETY: our own descriptor.
        unsafe { ffi::close(fd) };
        return Err(format!("bind/listen: errno {}", e));
    }
    Ok((fd, u16::from_be(addr.sin_port)))
}

fn behaviour(rng: &mut Rng, size: usize) -> Behaviour {
    if rng.chance(60) {
        return Behaviour::Ok;
    }
    let k = if size > 1 { 1 + rng.below(size - 1) } else { 0 };
    match rng.below(15) {
        0 => Behaviour::Chunked,
        1 => Behaviour::Close,
        2 => Behaviour::Status(*rng.pick(&[404, 410, 500, 403])),
        3 => Behaviour::Truncate(k),
        4 => Behaviour::CloseShort(k),
        5 => Behaviour::Flip(rng.below(size.max(1))),
        6 => Behaviour::Extra(1 + rng.below(40)),
        7 => Behaviour::Redirect,
        8 => Behaviour::Loop,
        9 => Behaviour::Https,
        10 => Behaviour::Garbage,
        11 => Behaviour::Hangup,
        12 => Behaviour::Huge,
        13 => Behaviour::JunkCut(k),
        _ => Behaviour::Ok,
    }
}

/// The repositories a scenario serves: release 1, release 2, and release 2 with
/// root version 2.
fn repositories(keys: &Keys) -> (Vec<Repo>, TrustedState, [u8; 32]) {
    let (one, _) = fx::standard(keys);
    let anchor = fx::anchor(&one, 1);
    let mut base = one.clone();
    let state = repo_trust::bootstrap(NAME, &anchor, &mut base, NOW).expect("fixture bootstrap");
    let state = fx::updated(&state, &mut base, NOW).expect("fixture update");
    let mut scratch = Repo::default();
    let packages = fx::packages(keys, &mut scratch);
    let mut two = one.clone();
    Release::new(2, packages.clone()).publish(&mut two);
    let mut rooted = two.clone();
    let mut root = fx::standard_root(keys, 2);
    root.header.version = 2;
    fx::put_root(&mut rooted, &root, &fx::ROOT_SIGNERS);
    for (path, bytes) in &scratch.files {
        for r in [&mut two, &mut rooted] {
            r.files.insert(path.clone(), bytes.clone());
        }
    }
    (vec![one, two, rooted], state, anchor)
}

fn same(a: &Result<(), Error>, b: &Result<(), Error>) -> bool {
    match (a, b) {
        (Ok(()), Ok(())) => true,
        (Err(Error::Transport(r1, _)), Err(Error::Transport(r2, _))) => r1 == r2,
        (Err(x), Err(y)) => x == y,
        _ => false,
    }
}

/// `stats`: scenarios accepted, run, and run with more than one server.
pub(super) fn transport(rng: &mut Rng, count: u64, stats: &mut [usize; 3]) -> Result<(), String> {
    let saved = repo_http::limits();
    repo_http::set_limits(LIMITS);
    let result = scenarios(rng, count, stats);
    repo_http::set_limits(saved);
    result
}

/// One forked server per entry of `scripts`; their pids, and the URLs.
fn start_servers(
    repos: &[&BTreeMap<String, Vec<u8>>],
    scripts: &[BTreeMap<String, Behaviour>],
) -> Result<(Vec<i32>, Vec<String>), String> {
    let mut pids = Vec::new();
    let mut urls = Vec::new();
    for (files, script) in repos.iter().zip(scripts) {
        let (fd, port) = listener()?;
        // SAFETY: single-threaded test process; the child only serves and exits.
        let pid = unsafe { ffi::fork() };
        if pid < 0 {
            stop_servers(&pids);
            return Err(format!("fork: errno {}", ffi::errno()));
        }
        if pid == 0 {
            serve(fd, files, script, port);
        }
        // SAFETY: the parent does not accept on the child's socket.
        unsafe { ffi::close(fd) };
        pids.push(pid);
        urls.push(format!("http://127.0.0.1:{}/r", port));
    }
    Ok((pids, urls))
}

fn stop_servers(pids: &[i32]) {
    for &pid in pids {
        // SAFETY: our own child; SIGKILL, then reap it.
        unsafe {
            ffi::kill(pid, 9);
            let mut status = 0;
            while ffi::waitpid(pid, &mut status, 0) < 0 && ffi::errno() == ffi::EINTR {}
        }
    }
}

fn scenarios(rng: &mut Rng, count: u64, stats: &mut [usize; 3]) -> Result<(), String> {
    let keys = Keys::new();
    let (repos, trusted, anchor) = repositories(&keys);
    for i in 0..count {
        let n = if rng.chance(25) { 1 } else { 2 + rng.below(3) };
        let mut served: Vec<&BTreeMap<String, Vec<u8>>> = Vec::new();
        let mut scripts = Vec::new();
        let mut model = Model { servers: Vec::new(), first: 0, pin: None, delivered: None };
        let mut silent_left = rng.chance(5);
        for _ in 0..n {
            let files = &rng.pick(&repos).files;
            let empty = n > 1 && rng.chance(10);
            let mut paths: Vec<String> = files.keys().cloned().collect();
            paths.push(repository::root_path(2));
            paths.push(repository::root_path(3));
            let mut script = BTreeMap::new();
            let mut delivered_files = BTreeMap::new();
            for p in &paths {
                let file = files.get(p);
                let b = if empty {
                    Behaviour::Status(404)
                } else if silent_left && rng.chance(10) {
                    silent_left = false;
                    Behaviour::Silent
                } else {
                    behaviour(rng, file.map_or(0, Vec::len))
                };
                script.insert(p.clone(), b);
                delivered_files.insert(p.clone(), delivered(file, b));
            }
            served.push(files);
            scripts.push(script);
            model.servers.push(delivered_files);
        }
        let bootstrap = rng.chance(30);
        let (pids, urls) = start_servers(&served, &scripts)?;
        let mut http = match HttpRepository::new(&urls[0], &urls[1..], None) {
            Ok(h) => RepoTransport::Http(h),
            Err(e) => {
                stop_servers(&pids);
                return Err(format!("transport: {:?}", e));
            }
        };
        let (got, expected) = if bootstrap {
            if let RepoTransport::Http(h) = &mut http {
                h.pin_root(Some(anchor));
            }
            model.pin = Some(anchor);
            let h = repo_trust::bootstrap(NAME, &anchor, &mut http, NOW);
            let o = repo_trust::bootstrap(NAME, &anchor, &mut model, NOW);
            let pair = |r: Result<TrustedState, Error>| match r {
                Ok(s) => (Some(s), Ok(())),
                Err(e) => (None, Err(e)),
            };
            (pair(h), pair(o))
        } else {
            let (state, result, _) = repo_cli::update_over(&trusted, &mut http, NOW);
            let (o_state, o_result) = model_update(&trusted, &mut model);
            ((Some(state), result), (Some(o_state), o_result))
        };
        stop_servers(&pids);
        if got.0 != expected.0 || !same(&got.1, &expected.1) {
            return Err(format!(
                "http transport scenario {} ({}, {} servers): scripts {:?}: HTTP gave {:?}, the model {:?} (states equal: {})",
                i,
                if bootstrap { "bootstrap" } else { "update" },
                n,
                scripts,
                got.1,
                expected.1,
                got.0 == expected.0
            ));
        }
        stats[1] += 1;
        if n > 1 {
            stats[2] += 1;
        }
        if got.1.is_ok() {
            stats[0] += 1;
        }
    }
    Ok(())
}
