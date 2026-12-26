# slopcc

The C compiler of [Slopinux](https://github.com/Slopinux/slopinux): `slopcc` compiles C17,
`slopas` assembles, `slopld` links, `sloparc` makes archives, and `cc` runs them to turn C files
into a program. They are written from scratch in C, need only the Linux kernel, and compile
themselves. The language, the options and what is missing are in
[docs/slopcc/README.md](docs/slopcc/README.md).

A release has two packages: `slopcc`, the tools with the C library and its headers, and
`slopcc-bootstrap`, the tools alone, with which the recipe of `slopcc` builds them from source.
The library is compiled from the source in the SDK, which make copies to `sloplibc/`. Never
edit that copy.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it. What is different
here:

- `make check` also needs `qemu-x86_64`, QEMU's plugin header and glib's headers.
- A release is in `build/release/slopcc` and `build/release/slopcc-bootstrap`. An owner signs
  the starting package only when its version in `spam/recipes/slopcc-bootstrap/package.toml` is
  new.
- Some suites compile all of Slopinux. They run in a checkout of `Slopinux/slopinux`, with this
  repository's slopcc, at the commit in `slopinux.commit`: `make system-check`, `make
  system-stage2` and `make system-stage2-opt`, one at a time. They also need Rust and what
  `make check` needs there. CI runs them.
