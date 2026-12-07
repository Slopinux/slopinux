//! Stage 8 #10 part 2 (D-118): the HTTP metadata transport against a scripted
//! hostile server. For each scenario a child process (fork) serves a repository
//! on 127.0.0.1 and answers each file with a scripted behaviour: the file, a
//! chunked or close-delimited copy, 404/410/500, a truncated body, a shorter
//! close-delimited body, a flipped byte, extra bytes, a redirect, a redirect loop,
//! a redirect to https://, a malformed answer, no answer, or a huge length. The
//! parent runs a bootstrap or an update of a repository through the real HTTP
//! transport (`repo_http::HttpRepository`, the download library, sockets), and the
//! same operation through an in-memory transport that returns, for each file,
//! exactly the bytes the scripted behaviour delivers (or "missing", or "failed").
//! The trusted state must be identical and the results equal (a transfer failure
//! may differ only in its detail, never in its role). Never a panic.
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
    repo_http::HttpRepository,
    repo_metadata::Error,
    repo_trust::{self, TrustedState},
    repository::{self, FetchError, Transport},
};

extern "C" {
    // sys/socket.h (sloplibc): the test server's side of a connection.
    fn bind(fd: ffi::c_int, addr: *const ffi::c_void, len: c::socklen_t) -> ffi::c_int;
    fn listen(fd: ffi::c_int, backlog: ffi::c_int) -> ffi::c_int;
    fn accept(fd: ffi::c_int, addr: *mut ffi::c_void, len: *mut c::socklen_t) -> ffi::c_int;
    fn getsockname(fd: ffi::c_int, addr: *mut ffi::c_void, len: *mut c::socklen_t) -> ffi::c_int;
}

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
}

/// What a behaviour delivers to a correct client.
#[derive(Clone, Debug)]
enum Delivered {
    Bytes(Vec<u8>),
    Missing,
    Failed,
    TooLarge,
}

fn delivered(file: Option<&Vec<u8>>, b: Behaviour) -> Delivered {
    match (file, b) {
        (_, Behaviour::Status(404 | 410)) => Delivered::Missing,
        (_, Behaviour::Status(_) | Behaviour::Loop | Behaviour::Https | Behaviour::Garbage | Behaviour::Hangup) => {
            Delivered::Failed
        }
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
    }
}

/// The local-transport oracle: each file exactly as delivered.
struct Oracle(BTreeMap<String, Delivered>);

impl Transport for Oracle {
    fn fetch(&mut self, path: &str, max: usize) -> Result<Vec<u8>, FetchError> {
        match self.0.get(path) {
            None | Some(Delivered::Missing) => Err(FetchError::NotFound),
            Some(Delivered::Failed) => Err(FetchError::Io(5)),
            Some(Delivered::TooLarge) => Err(FetchError::TooLarge),
            Some(Delivered::Bytes(b)) if b.len() > max => Err(FetchError::TooLarge),
            Some(Delivered::Bytes(b)) => Ok(b.clone()),
        }
    }
}

/// The bytes the server sends for `path` (below `/r/`; `/x/` is a redirect target
/// that always serves the file).
fn response(files: &BTreeMap<String, Vec<u8>>, script: &BTreeMap<String, Behaviour>, path: &str, port: u16) -> Vec<u8> {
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
    match behaviour {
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

/// The scripted server, in a forked child: answers until it is killed.
fn serve(listener: i32, files: &BTreeMap<String, Vec<u8>>, script: &BTreeMap<String, Behaviour>, port: u16) -> ! {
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
        let reply = response(files, script, path, port);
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
    match rng.below(14) {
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

pub(super) fn transport(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let keys = Keys::new();
    let (repos, trusted, anchor) = repositories(&keys);
    for i in 0..count {
        let files = &rng.pick(&repos).files;
        let mut paths: Vec<String> = files.keys().cloned().collect();
        paths.push(repository::root_path(2));
        paths.push(repository::root_path(3));
        let mut script = BTreeMap::new();
        let mut oracle = BTreeMap::new();
        for p in &paths {
            let file = files.get(p);
            let b = behaviour(rng, file.map_or(0, Vec::len));
            script.insert(p.clone(), b);
            oracle.insert(p.clone(), delivered(file, b));
        }
        let bootstrap = rng.chance(30);
        let (fd, port) = listener()?;
        // SAFETY: single-threaded test process; the child only serves and exits.
        let pid = unsafe { ffi::fork() };
        if pid < 0 {
            return Err(format!("fork: errno {}", ffi::errno()));
        }
        if pid == 0 {
            serve(fd, files, &script, port);
        }
        // SAFETY: the parent does not accept on the child's socket.
        unsafe { ffi::close(fd) };
        let url = format!("http://127.0.0.1:{}/r", port);
        let mut http = HttpRepository::new(&url, &[], None).map_err(|e| format!("transport: {:?}", e))?;
        let mut model = Oracle(oracle);
        let (got, expected) = if bootstrap {
            let h = repo_trust::bootstrap(NAME, &anchor, &mut http, NOW);
            let o = repo_trust::bootstrap(NAME, &anchor, &mut model, NOW);
            let pair = |r: Result<TrustedState, Error>| match r {
                Ok(s) => (Some(s), Ok(())),
                Err(e) => (None, Err(e)),
            };
            (pair(h), pair(o))
        } else {
            let h = repo_trust::update(&trusted, &mut http, NOW);
            let o = repo_trust::update(&trusted, &mut model, NOW);
            ((Some(h.state), h.result), (Some(o.state), o.result))
        };
        // SAFETY: our own child; SIGKILL, then reap it.
        unsafe {
            ffi::kill(pid, 9);
            let mut status = 0;
            while ffi::waitpid(pid, &mut status, 0) < 0 && ffi::errno() == ffi::EINTR {}
        }
        if got.0 != expected.0 || !same(&got.1, &expected.1) {
            return Err(format!(
                "http transport scenario {} ({}): script {:?}: HTTP gave {:?}, the local oracle {:?} (states equal: {})",
                i,
                if bootstrap { "bootstrap" } else { "update" },
                script,
                got.1,
                expected.1,
                got.0 == expected.0
            ));
        }
        if got.1.is_ok() {
            *accepted += 1;
        }
    }
    Ok(())
}
