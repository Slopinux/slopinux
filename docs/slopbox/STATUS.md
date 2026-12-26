# slopbox status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### slopbox

- **State:** INTEGRATION-TESTED
- **Implemented:** multi-call `slopbox` dispatcher; `ls mkdir rmdir rm cp mv ln readlink stat touch chmod chown echo cat head tail wc printf uname env date id whoami find grep sort ps kill df mount umount dmesg insmod sleep strings xxd hexdump base64 tee cut seq uniq` (`insmod` and `sleep` added in Stage 9, D-071/D-072; data/pipeline applets D-198); per-command applet help flags (D-190); command symlinks in the image; libc `getcwd`/`rename`/`link`/`chown`/`getuid`/`getgid`/`uname`/`utimensat`/`strrchr`/`strerror`/`statfs`/`fstatfs`/`klogctl`; passwd/group-backed `id`/`whoami` (Stage 6 #5b)
- **Missing:** recursive `cp`, symbolic `chmod`, regex `grep`, `kill` process groups, `mount` fstab/listing, richer `ps` options, extra formats and options listed in D-198
- **Builds:** ok 2026-12-05 (ELF audit)
- **Tests:** host `slopbox-test` 405 checks in the regular and UBSan builds (2026-12-19; 258 on 2026-12-17, 227 on 2026-12-16, 208 on 2026-12-05) plus `slopbox-guard-test` (18 path cases) plus `slopbox-ps-race-test` (deterministic ps exit race, 7 checks) plus `slopbox-find-race-test` (swapped-directory symlink race, issue #134), including the PR #16 regressions, the issue #26 regression (empty and all-hidden `ls` directories succeed silently; `ls -a` shows the hidden entry; a missing path still reports its real error), the issue #160 PTY regression (`cat` passes each line before end of input; binary stdin, `cat -` and write error), the issue #313 regressions (`df -h` without a path uses the human-readable header; `echo -h` / `echo --help` print their text through `slopbox` and a symlink; other applets keep `-h`/`--help` usage, `df --help` stays), the D-198 format/option/binary/error and write-failure checks for `strings`, `xxd`, `hexdump`, `base64`, `tee`, `cut`, `seq` and `uniq`, the issue #134 `find` symlink-operand checks and success/error paths for every new command; QEMU slopinit selftest runs `find`, `grep`, `sort -n`, `ps`, `kill -0`, `df`, a real tmpfs `mount`/`umount` pair and `dmesg`, `run-test-slopbox-find-race` runs the issue #134 helper as PID 1; `tests/slopbox/boot.sl` in the SDK's test image, `make check`, `make run-tests` and the trial release in slopbox's future repository, and the host suite with the recipe's program PASS 2026-12-23; plus the earlier command smoke checks; the login suite resolves `uid=1000(alice)` and `whoami` -> `alice`
- **Known problems:** `grep` is fixed-string; a pattern with BRE metacharacters needs `-F`; `sort -n` compares a decimal numeric prefix (no exponent); `ps` prints the kernel `comm`; `df` uses the path as the filesystem name; `dmesg` needs CAP_SYSLOG; `mount`/`umount` host tests cover usage only (QEMU mounts tmpfs); the new applets' narrow subsets and limits are in D-198

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-249).
   The files are ready; the first release there is 0.1.1, because 0.1.0 was made here.
2. Stage 7 for the remaining subsets (see *Missing* above).
