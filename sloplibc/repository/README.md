# sloplibc

The C library of [Slopinux](https://github.com/Slopinux/slopinux), written from scratch in C and
x86_64 assembly: startup code, system calls, memory, strings, stdio, threads, time, maths, users
and name lookup. It is not a complete C17 or POSIX library: [docs/sloplibc/STATUS.md](docs/sloplibc/STATUS.md)
lists each function and what is missing. `sloplibc/rust/` is the interface for programs in Rust.
Every Slopinux program is linked with it statically.

## Using it

Most programs take the library from the Slopinux SDK. A release is `sloplibc-VERSION.tar.gz`, the
source of the library in a directory `sloplibc/`. To use exactly that one, pin it by its SHA-256,
unpack it beside `sdk/`, and include `sdk/sdk.mk`, `sloplibc/vars.mk` and `sloplibc/library.mk` in
the Makefile, in this order. `$(SLOPLIBC_START)`, `$(SLOPLIBC_LIB)` and `$(SLOPLIBC_RLIB)` are then
built from it, the C files find its headers, and nothing of the SDK's own `sloplibc` is used. In
the repository of a Slopinux component a file `sloplibc.lock` does all that.

The SPAM package `sloplibc` is for programs that are built on Slopinux. It has the headers in
`include/`, and `lib/start.o` and `lib/libsloplibc.a`. It cannot be installed beside a `slopcc`
that still has these files itself (D-261 in Slopinux/slopinux).

## Working on it

`sdk/` contains an older `sloplibc` for the programs in it. The library here needs only GCC,
binutils and, for the Rust interface, rustc with its `core` and `alloc`; the tests are linked with
what is built here.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
