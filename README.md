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

**Stages 1 and 2 complete** (Stage 2 pending the owner's merge of its last pull request).
sloplibc, the from-scratch C library, has startup code, syscall wrappers, memory, strings,
stdio with exact floating-point printf, environment, time zones and maths with error below
1 ulp in `float`, `double` and `long double`. `make` builds slophello on it; `make initramfs` packs it as
`/init`, and `make run-test` boots it in QEMU, checks the serial banner and a clean
power-off. There is no init, shell or coreutils yet. See [`docs/STATUS.md`](docs/STATUS.md)
for the real, per-component state.

## Building and running

Requires an x86_64 Linux host with GCC, GNU binutils, make, Python 3, cpio and QEMU; exact
versions are in [`docs/DEPENDENCIES.md`](docs/DEPENDENCIES.md).

```
make check-env   # verify the build host; name every missing required tool
make             # build and audit every runtime binary
make check       # host tests (incl. debug allocator, UBSan traps), static analysis, initramfs
                 # contents, audit self-tests, reproducibility
make initramfs   # build/slopinux-initramfs.cpio with slophello as /init
make run-test    # boot it in QEMU, verify banner and power-off, write a report
make run-test-libc  # boot the sloplibc test suite as /init in QEMU
make run-tests   # every QEMU suite
make run         # interactive QEMU serial console
make clean
```

The kernel image defaults to the build host's `/boot/vmlinuz-linux-zen` (D-010); override
it with `make run-tests KERNEL=/path/to/vmlinuz`. Each QEMU report records the kernel
version that booted.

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
