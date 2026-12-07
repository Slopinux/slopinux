//! Stage 8 #13 parts 3 and 4 (D-115, D-117): the sloptls unit and chain suite, and the
//! TLS 1.3 client's codec, key schedule and record layer (RFC 8448 values) and its
//! handshake against a scripted server (every fatal path with its alert).
//!
//! DER reader and time values, names, extensions, algorithms and keys, the certificate
//! parser and its limits, host names, the trust-anchor file, the generated chains (each
//! checked against `openssl verify` by its generator) and the official certificates of
//! RFC 5280 appendix C and RFC 8448. Prints one line per failed check and
//! `sloptls-test: PASS (N checks)` or `sloptls-test: FAIL (...)`; exit 0 or 1. It only
//! computes: no files, no network.

#![no_std]
#![no_main]

extern crate alloc;

use sloplibc::outln;

sloplibc::entry!(sloptls_test);

#[path = "support.rs"]
mod support;
#[path = "der-cases.rs"]
mod der_cases;
#[path = "cert-cases.rs"]
mod cert_cases;
#[path = "host-cases.rs"]
mod host_cases;
#[path = "anchor-cases.rs"]
mod anchor_cases;
#[path = "chain-cases.rs"]
mod chain_cases;
#[path = "rfc-cases.rs"]
mod rfc_cases;
#[path = "rfc8448.rs"]
mod rfc8448;
#[path = "tls-server.rs"]
mod tls_server;
#[path = "tls-unit-cases.rs"]
mod tls_unit_cases;
#[path = "tls-cases.rs"]
mod tls_cases;

fn sloptls_test(_args: sloplibc::args::Args) -> i32 {
    let mut t = support::Tally::new();
    der_cases::run(&mut t);
    cert_cases::run(&mut t);
    host_cases::run(&mut t);
    anchor_cases::run(&mut t);
    chain_cases::run(&mut t);
    rfc_cases::run(&mut t);
    tls_unit_cases::run(&mut t);
    tls_cases::run(&mut t);
    if t.failures == 0 {
        outln!("sloptls-test: PASS ({} checks)", t.checks).ok();
        0
    } else {
        outln!("sloptls-test: FAIL ({} of {} checks)", t.failures, t.checks).ok();
        1
    }
}
