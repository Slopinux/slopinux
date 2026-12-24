# Working on @COMPONENT@

Commits before the one that added this file were made in `Slopinux/slopinux`. Numbers such as
`#480` in their messages are issues and pull requests there.

## Build and test on x86_64 Linux

```sh
make check
make run-tests
make release
```

This needs GCC, binutils, make, Python 3.11, curl and, for `make run-tests`, QEMU and a Linux
kernel image (`KERNEL=...`). With Rust sources it also needs `rustc` and `clippy-driver`, at
least `RUST_VERSION` in `sdk/toolchain.mk`, and `openssl`. make downloads the Slopinux SDK that
`sdk.lock` pins by its SHA-256: the C library, the build rules, the ELF audit and `spam`. If
there is a `recipe/build.sh.in`, it builds the same source with the `slopcc` package on
Slopinux.

CI is `component.yml` of `Slopinux/slopinux`, pinned to a commit. It runs the three commands
in the container that built the SDK. Another compiler can give a working program with
different bytes.

To use another SDK, change the SHA-256 and the URL in `sdk.lock` and run `make clean`. Another
`NAME.lock` pins the source of the library `NAME` in the same way, and make unpacks it to
`NAME/`: change the lock and delete that directory. make refuses a directory that
was edited.

## Release

1. Raise the version. `settings.mk` says where it is. Never use a version twice.
2. When that is on `main`, an owner pushes the tag `vMAJOR.MINOR.PATCH` with the same
   version. CI tests it, tries the release with throwaway keys and keeps the unsigned files as
   `release.tar` in the artifact `release`.
3. CI holds no signing key. An owner checks the files, signs them on their own computer and
   publishes them, as
   [LIVE-REPO.md](https://github.com/Slopinux/slopinux/blob/main/docs/spam/LIVE-REPO.md#publishing)
   describes. To build from the recipe, clients need the `slopcc` package on the same channel.

The release of a library is one source archive, which programs pin by its SHA-256. An owner
checks it and adds it to the tag's release page on GitHub. A SPAM package of each library is
planned (D-258 in Slopinux/slopinux), but the release tools cannot write one yet.
