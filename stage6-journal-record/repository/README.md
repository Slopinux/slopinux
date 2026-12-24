# stage6-journal-record

A test program of [Slopinux](https://github.com/Slopinux/slopinux), and no part of the system.
`stage6-journal-record SERVICE MESSAGE` sends one record to the log daemon `sloplogd`, as a service
would write it. The tests of the Stage 6 image use it to check that the journal survives a restart.
It is written from scratch in C and needs only the Linux kernel and a running `sloplogd`.

Its package is only for tests: the tests of `Slopinux/slopinux` install it from a temporary
channel, and nobody publishes it in an official one.
[docs/stage6-journal-record/STATUS.md](docs/stage6-journal-record/STATUS.md) has its state, and
[docs/stage6-journal-record/TESTING.md](docs/stage6-journal-record/TESTING.md) says what is tested
here and what only with a whole image there.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
