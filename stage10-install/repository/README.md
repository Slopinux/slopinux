# stage10-install

The installer of [Slopinux](https://github.com/Slopinux/slopinux). On the installation medium it
is the only program: it writes the disk image `/disk.img` to `/dev/vda`, reads it back, compares it
and powers off. It refuses a disk that is not blank or has another size than the image, and writes
nothing before somebody has typed `INSTALL vda`. It is written from scratch in C and needs only the
Linux kernel.

The package has the program in `libexec/`, because it is no command: it is `/init` of an image that
`Slopinux/slopinux` builds, and does nothing when it is started in any other way.
[docs/stage10-install/STATUS.md](docs/stage10-install/STATUS.md) has its state and limits, and
[docs/stage10-install/TESTING.md](docs/stage10-install/TESTING.md) says what is tested here and what only with a
whole image there. Never start it on a real computer to try it.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
