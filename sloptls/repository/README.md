# sloptls

The TLS library of [Slopinux](https://github.com/Slopinux/slopinux): X.509 certificates, chain
validation, host names and a TLS 1.3 client. It is written from scratch in Rust, without
crates, and calls Slopinux's C library `slopcrypto` for every cryptographic operation. `spam`
uses it for `https`. [docs/sloptls/README.md](docs/sloptls/README.md) describes the interface,
the limits and the accepted algorithms.

**It has had no independent review. Do not rely on it for security.**

## Using it

A release is `sloptls-VERSION.tar.gz`, the source of the library in a directory `sloptls/`.
Pin it by its SHA-256, unpack it beside `sdk/`, and include `sloptls/vars.mk` and
`sloptls/library.mk` in the Makefile: `$(SLOPTLS_RLIB)` is then the library, built with your
rustc. The program also links `$(SLOPCRYPTO_LIB)`. `sloptls/testing/` has two files for the
tests of programs, a scripted server's TLS 1.3 and its certificates; the library does not use
them.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
