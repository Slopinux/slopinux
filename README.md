<p align="center">
  <img src="assets/logo/slopinux-drop-wordmark-blink.svg" alt="Slopinux logo: a green slime drop with a terminal prompt, above the text AI/Linux" width="256">
</p>

# Slopinux

> **Experimental branch, not approved.** This is the unmerged Rust rewrite of PR #46,
> kept for reference. D-047 and the Rust rules in this branch's AGENTS.md were never
> accepted by the owner; `main` is the project. Do not base work on this branch.

An experimental Linux distribution whose entire userspace is written from scratch by AI.

The Linux kernel is the only pre-existing piece of the running system. Everything above it —
the runtime library, init, shell, core utilities, package manager, networking tools — is
original Slopinux code, written in Rust (`no_std`, no crates). No glibc, no musl, no
BusyBox, no GNU userland, no systemd.

The project owner directs and reviews; AI agents write all of the code, build scripts, tests
and documentation.

## Status

**Stages 1–5 are implemented and tested.** sloplibc has startup code, syscall
wrappers, memory, strings, stdio with exact floating-point printf, environment, time zones,
the exact maths basics and transcendental maths below 1 ulp in `float`, `double` and
`long double`. `make` builds sloplibc, slophello, slopinit, `slopctl`, the journal
(`sloplogd`, `sloplog`), `slopbox` and `slopsh`. `make run` boots slopinit as PID 1 in
QEMU and opens the Slopsh prompt on the serial console. slopinit mounts `/proc`,
`/sys`, `/dev`, `/run` and `/tmp`, starts units from `/etc/slop/services`, and offers
`slopctl list/status/start/stop/restart/enable/disable/poweroff/reboot` and
`sloplog [-u NAME] [-n N] [-f]`. `slopbox` provides the core utilities
(`ls cat echo printf cp mv rm mkdir rmdir pwd touch chmod chown ln readlink stat head tail wc
uname date env id whoami find grep sort ps kill df mount umount dmesg`) in one audited
multi-call binary. [Slopsh](docs/SLOPSH.md) runs scripts, text pipelines and ordered
redirections, with job control and an editor with history and completion. See
[`docs/STATUS.md`](docs/STATUS.md) for the real, per-component state.

## Building and running

Requires an x86_64 Linux host with rustc and Clippy, GNU binutils, make, Python 3, cpio
(for `analyze-test`), QEMU, and GCC for the audit self-test only; exact versions are in
[`docs/DEPENDENCIES.md`](docs/DEPENDENCIES.md). On any other machine with Docker,
`scripts/dev-container/run.sh make …` runs the same commands in a container that is that
build host, and `scripts/dev-container/check.sh` runs the whole test set (D-047).

```
make check-env   # verify the build host; name every missing required tool
make             # build and audit every runtime binary
make check       # host tests (incl. debug allocator, panic probes, slopinit units,
                 # sloplogd, slopbox, slopsh), Clippy, initramfs contents,
                 # audit, reproducibility
make slopinit-initramfs  # build/slopinit-initramfs.cpio with slopinit as /init
make run         # boot to the Slopsh prompt in QEMU; quit with `slopctl poweroff` or Ctrl-A X
make run-slopsh  # alias for make run
make slopbox-test        # host tests for the slopbox commands
make slopbox-guard-test  # unit test for the rm path guard
make slopsh-test         # shell syntax, Slopbox integration, and PTY tests
make slopsh-bench        # shell startup, script and RSS measurements
make run-test-slopsh     # run the Stage 5 acceptance session against make run
make run-test-slopinit   # boot slopinit, test services, journal, utilities and shell
make run-tests   # every QEMU suite (slophello, libc, slopinit
                 # poweroff/reboot/signals/no journal, the Slopsh console session)
make run-test    # Stage 1 slophello regression boot
make run-slophello       # interactive Stage 1 image
make clean
```

The kernel image defaults to the build host's `/boot/vmlinuz-linux-zen` (D-010); override
it with `make run-tests KERNEL=/path/to/vmlinuz`. Each QEMU report records the kernel
version that booted.

## Components

| Component | Role |
|---|---|
| sloplibc | Original runtime library and syscall layer (a Rust `no_std` crate) |
| slopinit | PID 1: mounts, service supervision, control socket, shutdown |
| sloplog | Journal daemon and query client (`sloplogd`, `sloplog`) |
| slopbox | Multi-call core utilities (filesystem, text, process, disk and kernel-log commands) |
| slopsh | Native shell: prompt, simple scripts, variables, text pipes and redirections |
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
