# stage10-firstboot

The first program that a freshly installed [Slopinux](https://github.com/Slopinux/slopinux) runs.
It asks on the console for the name of a user, makes the account with `/bin/slopuser`, lets
`/bin/passwd` set that user's and root's password, and then puts `slopinit` in its own place as
`/init`. If anything fails, it powers off and starts again at the next boot. It is written from
scratch in C and needs only the Linux kernel.

The package has the program in `libexec/`, because it is no command: it is `/init` of an image that
`Slopinux/slopinux` builds, and does nothing when it is started in any other way.
[docs/stage10-firstboot/STATUS.md](docs/stage10-firstboot/STATUS.md) has its state and limits, and
[docs/stage10-firstboot/TESTING.md](docs/stage10-firstboot/TESTING.md) says what is tested here and what only with a
whole image there. Never start it on a real computer to try it.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
