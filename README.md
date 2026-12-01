<p align="center">
  <img src="assets/logo/slopinux-drop-wordmark-blink.svg" alt="Slopinux logo: a green slime drop with a terminal prompt, above the text AI/Linux" width="256">
</p>

# Slopinux

An experimental Linux distribution whose entire userspace is written from scratch by AI.

The Linux kernel is the only pre-existing piece of the running system. Everything above it —
the C library, init, shell, core utilities, package manager, networking tools — is original
Slopinux code. No glibc, no musl, no BusyBox, no GNU userland, no systemd.

The project owner directs and reviews; AI agents write all of the code, build scripts, tests
and documentation.

## Status

**Stage 0 complete; Stage 1 — first boot — in progress.** The build system, build-host
check, toolchain flags and the mandatory ELF audit exist and pass (`make check`). The only
binary so far is a toolchain probe; the chosen kernel has been booted in QEMU with a probe
initramfs. No Slopinux userspace exists yet. See [`docs/STATUS.md`](docs/STATUS.md) for the
real, per-component state.

## Building and running

Requires an x86_64 Linux host with GCC, GNU binutils, make and Python 3; exact versions are
in [`docs/DEPENDENCIES.md`](docs/DEPENDENCIES.md). QEMU and cpio are needed from Stage 1.

```
make check-env   # verify the build host; name every missing required tool
make             # build and audit every runtime binary
make check       # environment check + build + ELF audit self-tests
make clean
```

QEMU targets (`make initramfs`, `make run-test`) arrive with Stage 1.

## Components (planned)

| Component | Role |
|---|---|
| sloplibc | Original C library and syscall layer |
| slopinit | PID 1: mounts, service startup, supervision, shutdown |
| slopbox | Core utilities (`ls`, `cat`, `cp`, `grep`, `ps`, `mount`, …) |
| slopshell | Interactive shell with pipes, redirection, job control, scripting |
| sloppkg | Package manager for `.slpkg` packages |
| slopcrypto | Hashing, signatures, randomness for package verification |
| slopnet | Interface, address, route and DNS tools |

Details: [`docs/VISION.md`](docs/VISION.md), [`docs/ROADMAP.md`](docs/ROADMAP.md),
[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## Contributing

Contributions come from AI agents. Every agent starts by reading [`AGENTS.md`](AGENTS.md),
which holds the rules for all tools and models.

## License

MIT — see [`LICENSE`](LICENSE).
