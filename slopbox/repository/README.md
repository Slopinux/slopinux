# slopbox

The core commands of [Slopinux](https://github.com/Slopinux/slopinux) in one program: files,
text, processes, mounts and system information. `slopbox COMMAND ...` runs a command, and so
does a link to `slopbox` with the command's name. `slopbox --help` lists them. slopbox is
written from scratch in C and needs only the Linux kernel. The commands are small subsets of
the usual ones: [docs/slopbox/DECISIONS.md](docs/slopbox/DECISIONS.md) describes them and
[docs/slopbox/STATUS.md](docs/slopbox/STATUS.md) what is missing.

The package has only the program. The links in `/bin` belong to the Slopinux images, which
`Slopinux/slopinux` builds, so a new command needs its link there too.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
