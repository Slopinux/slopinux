# slopcrypto

The crypto library of [Slopinux](https://github.com/Slopinux/slopinux), written from scratch in C:
SHA-2, HMAC, HKDF, PBKDF2, Ed25519, X25519, P-256 ECDH, ChaCha20-Poly1305, AES-128-GCM, and the
verification of ECDSA and RSA signatures. `slopcrypto/include/slopcrypto.h` describes every
function, and `slopcrypto/rust/` declares those that programs in Rust use. `spam`, the TLS library
`sloptls` and the login programs link it.

**It has had no independent review. Do not rely on it for security.**
[docs/slopcrypto/STATUS.md](docs/slopcrypto/STATUS.md) says what is tested and what is not
guaranteed.

## Using it

Most programs take the library from the Slopinux SDK. A release is `slopcrypto-VERSION.tar.gz`, the
source of the library in a directory `slopcrypto/`. To use exactly that one, pin it by its SHA-256,
unpack it beside `sdk/`, and include `sdk/sdk.mk`, `slopcrypto/vars.mk` and `slopcrypto/library.mk`
in the Makefile, in this order. `$(SLOPCRYPTO_LIB)` and `$(SLOPCRYPTO_RLIB)` are then built from it,
the C files find its header, and nothing of the SDK's own `slopcrypto` is used. In the repository of
a Slopinux component a file `slopcrypto.lock` does all that. The library calls functions of
`sloplibc`, so a program links `$(SLOPLIBC_LIB)` after it.

The SPAM package `slopcrypto` is for programs that are built on Slopinux. It has
`include/slopcrypto.h` and `lib/libslopcrypto.a`.

## Working on it

`sdk/` contains an older `slopcrypto`. Nothing here uses it, but the SDK's `spam` was linked with
it, so a test release says nothing about a change of slopcrypto.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
