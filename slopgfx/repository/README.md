# slopgfx

The graphics of [Slopinux](https://github.com/Slopinux/slopinux) in one program: a desktop with
windows, a terminal and small applications, a graphical login, an image viewer, and commands
that draw on the screen. slopgfx is written from scratch in C, with its own fonts and image
decoders, and needs only the Linux kernel's framebuffer. [docs/slopgfx/README.md](docs/slopgfx/README.md)
describes the commands.

The package has only the program. These parts of the system belong to `Slopinux/slopinux`, which
also builds the images and tests slopgfx on a screen:

- the link `/bin/slopui` to slopgfx, for scripts that control a window
- `/bin/slopsh`, which the terminal runs
- `/bin/login-verify`, which checks the password for the graphical login
  ([the interface](docs/slopgfx/README.md#the-password-check))
- the kernel modules of the graphics driver, the keyboard and the mouse

The boot test in this repository has no graphics driver. It checks only that slopgfx refuses
to start cleanly there.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
