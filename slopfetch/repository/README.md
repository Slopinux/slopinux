# slopfetch

The system-information tool of [Slopinux](https://github.com/Slopinux/slopinux): an original
logo and the system's name, kernel, uptime, packages, memory and more. It is written from
scratch in C and needs only the Linux kernel. Options, fields and limits are in
[docs/slopfetch/README.md](docs/slopfetch/README.md).

The commits before the one that added this file were made in `Slopinux/slopinux`. Numbers
such as `#480` in their messages are issues and pull requests there.

## Build and test on x86_64 Linux

```sh
make check
make run-tests
make release
```

This needs GCC, binutils, make, Python 3.11, curl and, for `make run-tests`, QEMU and a Linux
kernel image (`KERNEL=...`). make downloads the Slopinux SDK that `sdk.lock` pins by its
SHA-256: the C library, the build rules, the ELF audit and `spam`. The recipe in `recipe/`
builds the same source with the `slopcc` package on Slopinux.

CI is `component.yml` of `Slopinux/slopinux`, pinned to a commit. It runs the three commands
in the container that built the SDK. Another compiler can give a working program with
different bytes.

To use another SDK, change the SHA-256 and the URL in `sdk.lock` and run `make clean`.

## Release

1. Raise `VERSION` in `slopfetch/main.c` and in `scripts/tests/slopfetch-test.py`. Never use a
   version twice.
2. When that is on `main`, an owner pushes the tag `vMAJOR.MINOR.PATCH` with the same
   version. CI tests it, tries the release with throwaway keys and keeps the unsigned files as
   `release.tar` in the artifact `release`.
3. CI holds no signing key. An owner checks the files, signs them on their own computer and
   publishes them, as
   [LIVE-REPO.md](https://github.com/Slopinux/slopinux/blob/main/docs/spam/LIVE-REPO.md#publishing)
   describes. To build from the recipe, clients need the `slopcc` package on the same channel.
