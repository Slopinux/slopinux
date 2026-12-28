# test-crash-writer

A test program of [Slopinux](https://github.com/Slopinux/slopinux), and no part of the system.
`test-crash-writer write /DIR TAG` writes numbered records until it is killed, and says after
every 16 that they are on the disk. `test-crash-writer verify /DIR TAG` checks afterwards that none of
them is lost. The tests of the Stage 6 image cut the power in between. It is written from scratch
in C and needs only the Linux kernel.

Its package is only for tests: the tests of `Slopinux/slopinux` install it from a temporary
channel, and nobody publishes it in an official one.
[docs/test-crash-writer/STATUS.md](docs/test-crash-writer/STATUS.md) has its state, and
[docs/test-crash-writer/TESTING.md](docs/test-crash-writer/TESTING.md) says what is tested here
and what only with a whole image there.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
