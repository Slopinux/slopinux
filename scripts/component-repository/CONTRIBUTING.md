# Working on @COMPONENT@

Commits before the one that added this file were made in `Slopinux/slopinux`. Numbers such as
`#480` in their messages are issues and pull requests there.

## Build and test on x86_64 Linux

```sh
make check
make run-tests
make release
```

This needs GCC, binutils, make, Python 3.11, curl and, for `make run-tests`, QEMU. With Rust sources
it also needs `rustc` and `clippy-driver`, at least `RUST_VERSION` in `sdk/toolchain.mk`, and
`openssl`. make downloads the Slopinux SDK that `sdk.lock` pins by its SHA-256: the C library, the
build rules, the ELF audit and `spam`. For `make run-tests` it also downloads the kernel that the SDK
pins; `KERNEL=FILE` takes another one. If there is a `recipe/build.sh.in`, it builds the same source on
Slopinux with the packages that it asks for.

CI is `component.yml` of `Slopinux/slopinux`, pinned to a commit. It runs the three commands
in the container that built the SDK. Another compiler can give a working program with
different bytes.

To use another SDK, change the SHA-256 and the URL in `sdk.lock` and run `make clean`. The file is
one line with these two and spaces or tabs between them; make refuses anything else. Another
`NAME.lock` pins the source of the library `NAME` in the same way, and make unpacks it to
`NAME/`: change the lock and delete that directory. make refuses a directory that
was edited. A `NAME.header` pins one file, the header `NAME/include/NAME.h` that the program `NAME`
has for others, at the tag of its release (D-272 in Slopinux/slopinux). To try a changed header,
write it there and its SHA-256 into `NAME.header`. A new pin also needs its name in `PINS` in the
Makefile, and make refuses to build without a pin that is listed there.

To try this component with a changed library before that is released, run `make release` in the
library's repository, put its archive into `build/` here and write the lock: the archive's SHA-256
and an https address that ends with its name. That works for `sloplibc` too, which otherwise comes
with the SDK: with a `sloplibc.lock` everything built here uses that one, but not the programs in
the SDK, such as those of its test image (D-260 in Slopinux/slopinux). The same holds for `slopcrypto`
(D-263 there). Delete `build/`, and
`sloplibc/` if there is one, before you put the archive there; make refuses to mix the two.
Afterwards delete `sloplibc.lock`, `sloplibc/` and `build/`.

## Release

1. Raise the version. `settings.mk` says where it is. Never use a version twice.
2. When that is on `main`, an owner pushes the tag `vMAJOR.MINOR.PATCH` with the same
   version. CI tests it, tries the release with throwaway keys and keeps the unsigned files as
   `release.tar` in the artifact `release`.
3. CI holds no signing key. An owner checks the files, signs them on their own computer and
   publishes them, as
   [LIVE-REPO.md](https://github.com/Slopinux/slopinux/blob/main/docs/spam/LIVE-REPO.md#publishing)
   describes. If the release has a recipe, look at `build` in `recipe/package.toml.in` first: what it
   asks for, in that version, must be in the channel already. Otherwise nobody can build it.

If the release has a file `TEST-ONLY`, its program is only for tests: nobody signs or publishes it
for an official channel.

The release of a library has a source archive, which programs pin by its SHA-256. An owner
checks it and adds it to the tag's release page on GitHub. If `settings.mk` sets
`RELEASE_PACKAGE`, the release also has a SPAM package, which an owner signs and publishes like
that of a program.
