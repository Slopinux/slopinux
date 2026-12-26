# slopsh

The shell of [Slopinux](https://github.com/Slopinux/slopinux), for scripts and for interactive
use: pipes, redirections, functions, job control, and a line editor with history, completion
and highlighting. It follows much of the POSIX shell language, but not all of it.
[docs/slopsh/README.md](docs/slopsh/README.md) describes the language and what is different.
slopsh is written from scratch in C and needs only the Linux kernel. The commands that scripts
use, such as `cat`, are programs of their own, most of them in `slopbox`.

The recipe in `recipe/` is itself a slopsh script, as every recipe is. So the first build of the
package on a system needs a slopsh that is already there; every Slopinux image has one. On
another Linux system, `make` builds slopsh with GCC and needs none.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
