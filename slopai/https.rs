//! One authenticated HTTP/1.1 exchange. Never redirect a bearer token or retry a POST.
use crate::Result;
use alloc::{rc::Rc, string::String, vec::Vec};
use core::fmt::Write;
use sloplibc::net::{poll, Pollfd, POLLOUT};
use sloptls::{Config, ServerName, TrustAnchors, UnixTime};
use spam::{
    fs::{self, Fd},
    http_response::{ResponseParser, Step},
    net::{self, Connecting, Resolver},
    transport::{Input, TlsStream},
};

const HOST: &str = "opencode.ai";

fn now() -> Result<u64> {
    net::now_ms().map_err(|_| "clock unavailable")
}

fn wait(fd: i32, events: i16, deadline: u64) -> Result<()> {
    let ms = deadline.saturating_sub(now()?);
    if ms == 0 || events == 0 {
        return Err("connection stalled");
    }
    let mut p = Pollfd {
        fd,
        events,
        revents: 0,
    };
    // SAFETY: p is one writable pollfd; the deadline is at most 150 s ahead.
    match unsafe { poll(&mut p, 1, ms as i32) } {
        1 => Ok(()),
        0 => Err("request timed out"),
        _ => Err("poll failed"),
    }
}

fn connect(host: &str, port: u16) -> Result<Fd> {
    let mut resolver = Resolver::new(None, None, 0);
    for addr in resolver.resolve(host, 5000).map_err(|e| e.text())? {
        match net::connect_start(&addr, port) {
            Ok(Connecting::Connected(fd)) => return Ok(fd),
            Ok(Connecting::InProgress(fd)) => {
                if wait(fd.0, POLLOUT, now()? + 5000).is_ok() && net::connect_result(&fd) == 0 {
                    return Ok(fd);
                }
            }
            Err(_) => continue,
        }
    }
    Err("cannot connect to server")
}

pub fn exchange(ca: &str, request: &[u8]) -> Result<Vec<u8>> {
    let pem = fs::read_external(ca, 256 * 1024, true).map_err(|_| "cannot read trusted CA file")?;
    let (anchors, _) = TrustAnchors::from_pem(&pem)
        .map_err(|_| "invalid CA file")?
        .into_parts();
    let fd = connect(HOST, 443)?;
    send(fd, anchors, request)
}

fn send(fd: Fd, anchors: TrustAnchors, mut request: &[u8]) -> Result<Vec<u8>> {
    let config = Config {
        anchors: Rc::new(anchors),
        server_name: ServerName::parse(HOST.as_bytes()).map_err(|_| "bad TLS name")?,
        now: UnixTime(net::unix_time().map_err(|_| "wall clock unavailable")?),
    };
    let raw = fd.0;
    let mut tls = TlsStream::new(fd, config).map_err(|_| "TLS setup failed")?;
    let mut buf = [0; 16384];
    let deadline = now()? + 150_000;
    while !tls.handshake(&mut buf).map_err(|e| {
        let _ = sloplibc::errln!("slopai: {:?}", e);
        "TLS handshake failed; check CA and clock"
    })? {
        wait(raw, tls.events(true), deadline)?;
    }
    while !request.is_empty() || tls.wants_output() {
        if !request.is_empty() {
            let n = tls.write(request).map_err(|_| "TLS write failed")?;
            request = &request[n..];
        }
        if !tls.flush().map_err(|_| "TLS flush failed")? {
            wait(raw, POLLOUT, deadline)?;
        }
    }
    let mut parser = ResponseParser::new();
    let mut body = Vec::new();
    loop {
        match tls
            .read(&mut buf)
            .map_err(|_| "invalid or truncated TLS reply")?
        {
            Input::Wait => {
                wait(raw, tls.events(true), deadline)?;
                tls.flush().map_err(|_| "TLS flush failed")?;
                tls.fill(&mut buf).map_err(|_| "TLS read failed")?;
            }
            Input::End => {
                parser.finish().map_err(|_| "truncated HTTP response")?;
                return Ok(body);
            }
            Input::Data(n) => {
                let mut data = &buf[..n];
                loop {
                    let (used, step) = parser.advance(data).map_err(|e| e.text())?;
                    data = &data[used..];
                    match step {
                        Step::NeedMore => break,
                        Step::Done => return Ok(body),
                        Step::Head => match parser.head().ok_or("missing HTTP status")?.status {
                            200 => (),
                            401 => return Err("401: invalid OpenCode API key"),
                            403 => {
                                return Err("403: check Go subscription and workspace permissions")
                            }
                            429 => return Err("429: usage limit reached"),
                            _ => {
                                return Err("request refused; check model and service availability")
                            }
                        },
                        Step::Data(bytes) => {
                            if body.len() + bytes.len() > 512 * 1024 {
                                return Err("reply exceeds 512 KiB");
                            }
                            body.extend_from_slice(bytes);
                        }
                    }
                }
            }
        }
    }
}

pub fn request(key: &str, session: &str, body: &str) -> Vec<u8> {
    // Reserve the entire request before copying the secret, so it can be wiped in place.
    let mut text = String::with_capacity(512 + key.len() + session.len() + body.len());
    if body.is_empty() {
        text.push_str("GET /inference/go/v1/models HTTP/1.1\r\n");
    } else {
        let _ = write!(text, "POST /inference/go/openai/v1/chat/completions HTTP/1.1\r\nAuthorization: Bearer {key}\r\nx-opencode-session: {session}\r\nContent-Type: application/json\r\nContent-Length: {}\r\n", body.len());
    }
    text.push_str("Host: opencode.ai\r\nUser-Agent: slopai/0.1.0\r\nAccept: application/json\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n");
    text.push_str(body);
    text.into_bytes()
}
