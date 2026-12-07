//! Stage 8 #13 part 4 (D-117): the sloptls TLS 1.3 client for the OpenSSL loopback test
//! (`scripts/tests/sloptls-loopback-test.py`), which shows interoperability with an
//! independent implementation (`openssl s_server -tls1_3`).
//!
//! Usage: sloptls-loopback HOST ANCHOR-FILE UNIX-TIME
//!
//! TLS records from the server arrive on fd 0 and records for the server go to fd 1;
//! the harness relays both to s_server over a local TCP socket. The program never opens
//! a socket itself, reads only ANCHOR-FILE, and writes only to its standard streams.
//! Events go to fd 2, one line each:
//!
//!   CONNECTED suite=NAME group=NAME scheme=0xNNNN alpn=PROTO|none hrr=0|1
//!   SERVER-CLOSED                       the server's close_notify arrived
//!   SUM BYTES HASH                      after "x-sum": data lines received so far
//!   ERROR KIND alert-sent=NAME|none peer-alert=NAME|none: MESSAGE
//!   DONE                                clean end (exit 0; ERROR exits 1)
//!
//! After the handshake the client follows the server's application data line by line:
//! "x-echo TEXT" is answered with "echo TEXT"; "x-large N" with N bytes in one write
//! call (records of 2^14 bytes); "x-tiny N" with N one-byte writes; "x-sum" with
//! "sum BYTES HASH" over the lines starting with "d" received so far (FNV-1a 64);
//! "x-close" makes the client send close_notify and read until the server's. Lines
//! starting with "d" are only counted. Data is checked by the harness on s_server's
//! side.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::format;
use alloc::rc::Rc;
use alloc::string::String;
use alloc::vec::Vec;

use sloplibc::ffi;
use sloplibc::io::write_all;
use sloplibc::errln;
use sloptls::{AlertDescription, Alpn, Client, Config, ServerName, Status, TlsError, TrustAnchors, UnixTime};

sloplibc::entry!(sloptls_loopback);

fn read_file(path: &[u8]) -> Option<Vec<u8>> {
    let mut c = path.to_vec();
    c.push(0);
    // SAFETY: `c` is a NUL-terminated path that lives for the call; O_RDONLY is 0.
    let fd = unsafe { ffi::openat(ffi::AT_FDCWD, c.as_ptr().cast(), ffi::O_CLOEXEC) };
    if fd < 0 {
        return None;
    }
    let mut out = Vec::new();
    let mut buf = [0u8; 4096];
    loop {
        // SAFETY: `buf` is valid for writing for its length.
        let n = unsafe { ffi::read(fd, buf.as_mut_ptr().cast(), buf.len()) };
        if n < 0 {
            // SAFETY: closing the descriptor opened above.
            unsafe { ffi::close(fd) };
            return None;
        }
        if n == 0 {
            break;
        }
        out.extend_from_slice(&buf[..n as usize]);
        if out.len() > 8 << 20 {
            break;
        }
    }
    // SAFETY: closing the descriptor opened above.
    unsafe { ffi::close(fd) };
    Some(out)
}

fn report(line: &str) {
    errln!("{}", line).ok();
}

fn alert_name(a: Option<AlertDescription>) -> &'static str {
    a.map_or("none", |a| AlertDescription::name_of(a.code()))
}

/// Reports a failure: the error, the alert this side actually sent, the server's
/// alert, and how many application data bytes were delivered before it.
fn fail(e: TlsError, client: Option<&Client>) -> i32 {
    let peer = if let TlsError::PeerAlert(c) = e { AlertDescription::name_of(c) } else { "none" };
    let sent = client.and_then(|c| c.alert_sent());
    let delivered = client.map_or(0, |c| c.delivered());
    report(&format!("ERROR {:?} alert-sent={} peer-alert={} delivered={}: {}", e, alert_name(sent), peer, delivered, e.message()));
    1
}

struct Session {
    client: Client,
    line: Vec<u8>,
    sum_bytes: u64,
    sum_hash: u64,
    closing: bool,
    reported: bool,
}

impl Session {
    /// Writes everything queued to fd 1.
    fn flush(&mut self) -> Result<(), i32> {
        let out = self.client.output().to_vec();
        if !out.is_empty() {
            write_all(1, &out).map_err(|_| 1)?;
            self.client.consume_output(out.len());
        }
        Ok(())
    }

    fn send(&mut self, data: &[u8]) -> Result<(), TlsError> {
        let mut at = 0;
        while at < data.len() {
            let n = self.client.write(&data[at..])?;
            at += n;
            self.flush().map_err(|_| TlsError::NotReady)?;
        }
        Ok(())
    }

    fn on_line(&mut self, line: &[u8]) -> Result<(), TlsError> {
        let text = core::str::from_utf8(line).unwrap_or("");
        if let Some(rest) = text.strip_prefix("x-echo ") {
            self.send(format!("echo {}\n", rest).as_bytes())
        } else if let Some(n) = text.strip_prefix("x-large ").and_then(|n| n.parse::<usize>().ok()) {
            let data: Vec<u8> = (0..n).map(|i| b'a' + (i % 26) as u8).chain(core::iter::once(b'\n')).collect();
            self.send(&data)
        } else if let Some(n) = text.strip_prefix("x-tiny ").and_then(|n| n.parse::<usize>().ok()) {
            for i in 0..n {
                self.send(&[b'0' + (i % 10) as u8])?;
            }
            self.send(b"\n")
        } else if text == "x-sum" {
            report(&format!("SUM {} {:016x}", self.sum_bytes, self.sum_hash));
            self.send(format!("sum {} {:016x}\n", self.sum_bytes, self.sum_hash).as_bytes())
        } else if text == "x-close" {
            self.client.close();
            self.closing = true;
            Ok(())
        } else {
            if line.first() == Some(&b'd') {
                for &b in line.iter().chain(core::iter::once(&b'\n')) {
                    self.sum_hash ^= u64::from(b);
                    self.sum_hash = self.sum_hash.wrapping_mul(0x0000_0100_0000_01b3);
                }
                self.sum_bytes += line.len() as u64 + 1;
            }
            Ok(())
        }
    }

    /// Reads all decrypted data and handles complete lines.
    fn drain(&mut self) -> Result<(), TlsError> {
        let mut buf = [0u8; 4096];
        loop {
            let n = self.client.read(&mut buf)?;
            if n == 0 {
                return Ok(());
            }
            for &b in &buf[..n] {
                if b == b'\n' {
                    let line = core::mem::take(&mut self.line);
                    self.on_line(&line)?;
                } else if self.line.len() < 1 << 21 {
                    self.line.push(b);
                }
            }
        }
    }
}

fn run(args: &[&[u8]]) -> i32 {
    let (Some(host), Some(path), Some(now)) = (args.first(), args.get(1), args.get(2)) else {
        report("usage: sloptls-loopback HOST ANCHOR-FILE UNIX-TIME");
        return 2;
    };
    let Some(pem) = read_file(path) else {
        report("ERROR cannot read the anchor file");
        return 2;
    };
    let anchors = match TrustAnchors::from_pem(&pem) {
        Ok(loaded) => {
            // Certificates the file holds but that cannot be anchors are reported, never
            // dropped silently.
            let (anchors, skipped) = loaded.into_parts();
            for s in &skipped {
                report(&format!("WARNING anchor file: certificate at line {} skipped: {}", s.line, s.kind.message()));
            }
            anchors
        }
        Err(e) => {
            report(&format!("ERROR anchors: {} (line {})", e.kind.message(), e.line));
            return 2;
        }
    };
    let Ok(server_name) = ServerName::parse(host) else {
        report("ERROR invalid host name");
        return 2;
    };
    let now = core::str::from_utf8(now).ok().and_then(|n| n.parse::<i64>().ok()).unwrap_or(0);
    let config = Config { server_name, anchors: Rc::new(anchors), now: UnixTime(now) };
    let client = match Client::new(config) {
        Ok(c) => c,
        Err(e) => return fail(e, None),
    };
    let mut s = Session { client, line: Vec::new(), sum_bytes: 0, sum_hash: 0xcbf2_9ce4_8422_2325, closing: false, reported: false };
    let mut buf = alloc::vec![0u8; 1 << 16];
    loop {
        if s.flush().is_err() {
            report("ERROR write to the relay failed");
            return 1;
        }
        // SAFETY: `buf` is valid for writing for its length.
        let n = unsafe { ffi::read(0, buf.as_mut_ptr().cast(), buf.len()) };
        if n < 0 {
            report("ERROR read from the relay failed");
            return 1;
        }
        if n == 0 {
            // The data received before the end stays readable whatever the outcome.
            let r = s.client.receive_eof();
            let drained = s.drain();
            let _ = s.flush();
            return match r.and(drained) {
                Ok(()) => {
                    report("DONE");
                    0
                }
                Err(e) => fail(e, Some(&s.client)),
            };
        }
        let data = &buf[..n as usize];
        let mut at = 0;
        while at < data.len() {
            match s.client.receive(&data[at..]) {
                Ok(k) => at += k,
                Err(e) => {
                    let _ = s.drain();
                    let _ = s.flush();
                    return fail(e, Some(&s.client));
                }
            }
            if !s.reported && s.client.status() == Status::Connected {
                s.reported = true;
                let n = s.client.negotiated();
                let line = n.map(|n| {
                    format!(
                        "CONNECTED suite={} group={} scheme={:#06x} alpn={} hrr={}",
                        n.suite.name(),
                        n.group.name(),
                        n.signature_scheme.map_or(0, |s| s.to_u16()),
                        match &n.alpn {
                            Alpn::Confirmed(a) => String::from(core::str::from_utf8(a).unwrap_or("?")),
                            Alpn::NotConfirmed => String::from("not-confirmed"),
                        },
                        u8::from(n.hello_retry)
                    )
                });
                report(&line.unwrap_or_default());
            }
            if let Err(e) = s.drain() {
                let _ = s.flush();
                return fail(e, Some(&s.client));
            }
        }
        if s.client.is_read_closed() {
            report("SERVER-CLOSED");
            s.client.close();
            let _ = s.flush();
            report("DONE");
            return 0;
        }
        let _ = s.closing;
    }
}

fn sloptls_loopback(args: sloplibc::args::Args) -> i32 {
    let mut args = args;
    let _ = args.next();
    let list: Vec<&[u8]> = args.collect();
    run(&list)
}
