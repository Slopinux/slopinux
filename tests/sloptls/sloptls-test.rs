//! Stage 8 #13 part 3 (D-115): the sloptls unit and chain suite.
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

fn sloptls_test(_args: sloplibc::args::Args) -> i32 {
    let mut t = support::Tally::new();
    der_cases::run(&mut t);
    cert_cases::run(&mut t);
    host_cases::run(&mut t);
    anchor_cases::run(&mut t);
    chain_cases::run(&mut t);
    rfc_cases::run(&mut t);
    if t.failures == 0 {
        outln!("sloptls-test: PASS ({} checks)", t.checks).ok();
        0
    } else {
        outln!("sloptls-test: FAIL ({} of {} checks)", t.failures, t.checks).ok();
        1
    }
}
