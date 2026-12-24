# stage10-firstboot tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md).

- `make stage10-firstboot-test` (part of `make check`) — the program may never run on the build host,
  so this runs its source with every function that would change the system replaced by one that
  prints its name (`tests/stage10-firstboot/steps.c`). `fork`, `waitpid` and the reading of standard
  input are the real ones. Before it starts, its object file must not use any other function of the
  C library than a short list of harmless ones, nor have a `syscall`, `sysenter` or `int $0x80` of its
  own, so a new system call in the program cannot reach the host unless it is hidden from `objdump` on
  purpose. Small programs that must be refused are compiled for this, and never linked or run.
  The cases: user names that are accepted (also of 32 letters) and 22 inputs that are not, an
  account of an earlier try, an account database that cannot be read, each step failing, a
  command that is killed by a signal, is missing, cannot be started or is lost, a message that
  cannot be written, and a process ID other than 1. In every failure the machine must be powered
  off and `/init` must stay.
  What the user types for `passwd` must not be read by this program.
- In its own repository `make run-tests` boots the program twice in QEMU:
  `boot-test-stage10-firstboot` has only the program, as `/init`, which gives up without `/etc/passwd` and powers off, and
  `boot-test-stage10-firstboot-refused` runs `tests/stage10-firstboot/boot.sl`: root starts the
  program in a running Slopinux and it does nothing.
  Here `make run-test-sdk` runs both.

## Suites that stay in Slopinux/slopinux

They boot whole images with programs of many components, and need SlopBoot and the media tools
([stage10](../stage10/TESTING.md)):

- `run-test-stage10` installs a system and boots the disk three times: the setup after mismatched
  passwords, both logins, the next boot. It is the only test of this program with the real
  `slopuser`, `passwd` and `slopinit`.
- `run-test-locked-media` boots the disk built from its lock to the first question.
- `stage10-test` and `base-commands-test` check that the disk has the program as `/init`.
