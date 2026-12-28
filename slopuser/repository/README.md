# slopuser

The accounts of [Slopinux](https://github.com/Slopinux/slopinux), written from scratch in C. The programs
need only the Linux kernel.

| Program | |
|---|---|
| `slopuser` | root adds, deletes and locks users and groups, sets passwords, and checks the account files |
| `getty`, `login` | the login on a console |
| `login-verify` | checks one password for the graphical login of `slopgfx`, which starts it as root |
| `passwd` | users change their own password |

What they share is the library in `slopauth/`. It has no package.

**`passwd` must be set-user-ID root to be of use, and the package cannot make it so.** A package has the
mode 0755 for every program. `passwd` is in its `libexec/`, because it is no command there. Whoever builds
an image, such as `Slopinux/slopinux`, copies it to `/bin/passwd` with the mode 4755. No other program may be
set-user-ID.

**Nobody independent has reviewed this code.** [docs/slopuser/STATUS.md](docs/slopuser/STATUS.md) has the
known problems, and [docs/slopuser/DECISIONS.md](docs/slopuser/DECISIONS.md) the design. Never run the
programs on the computer that you build on: the tests use a directory in `build/` or QEMU.
[docs/slopuser/README.md](docs/slopuser/README.md) describes `login-verify`, on which `slopgfx` relies:
both must be changed together.

`sloplogd.header` pins the protocol of the journal, which belongs to
[sloplogd](https://github.com/Slopinux/sloplogd). [CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test
and release it.
