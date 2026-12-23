# spam

SPAM, the package manager of [Slopinux](https://github.com/Slopinux/slopinux): it installs,
updates, removes and rolls back signed packages, for one user or for the whole system, builds
packages from recipes in a sandbox and publishes package repositories. `spam --help` lists the
commands, and [docs/spam/README.md](docs/spam/README.md) describes them and the formats.

spam is written from scratch in Rust without `std` and without crates. It links the C library
and the cryptography of the Slopinux SDK, and the TLS library `sloptls`, whose source
`sloptls.lock` pins. The cryptography has had no independent review.

The package has only the program and no recipe, because Slopinux has no Rust compiler yet.
[LIVE-REPO.md](https://github.com/Slopinux/slopinux/blob/main/docs/spam/LIVE-REPO.md) in the
main repository describes the package repository of Slopinux.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
