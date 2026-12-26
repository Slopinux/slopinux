# sloplibc tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make malloc-test-run` (`scripts/tests/malloc-test.sh`, D-121) tests the allocator's
  cost and correctness by counting work, never by timing it. `malloc.c` (the allocator;
  until 2026-12-07 `stdlib.c`) is compiled a fifth way, with `-DSLOP_MALLOC_TEST=1`, for
  each of the four library variants and linked ahead of that library into
  `malloc-test`, `malloc-test-debug`, `malloc-test-ubsan`, `malloc-test-ubsan-debug`
  (sources `tests/sloplibc/malloc-test.c` and `malloc-test-probe.c`) and the Rust
  `malloc-scale-rust`. That build counts every block header, list entry and
  class-bitmap word the allocator examines (`slop_malloc_test_visits`), the most any
  single outermost call examined (`slop_malloc_test_call_max`; a `realloc` that calls
  `malloc` and `free` inside counts once), and every freed byte the debug build
  re-checks; it can refuse `brk(2)` above a set heap size and has a checker that walks
  the whole heap and every free list (boundary tags, no adjacent free blocks in the
  default build, each free block on exactly one list of its class, links both ways, the
  class bitmap). The script first checks with `nm` that none of the four libraries
  contains these symbols. Then:
  - a per-call maximum: in the default build no single call may examine more than 64
    (D-121's bound is 24 for `malloc`, 59 for `realloc`). Every workload checks it after
    every one of its calls and stops at the first call over it; the Rust test and the
    default and UBSan differential traces report their maximum and the script checks
    it;
  - seven workloads (`fifo`, `lifo`, `random`: small blocks freed in order, reverse and
    shuffled; `vector`: SPAM's metadata pattern, a realloc-doubled vector with strings,
    records and temporary lines; `steady`: 1,024 live blocks of mixed sizes replaced at
    random; `frag`: every second block freed, then larger requests; `large`: 1–4 MiB
    blocks among small ones) at 4,000 and 64,000, with total visits growing at most 1.5
    times as fast as calls; four adversarial workloads at 1,000, 4,000 and 16,000
    (`scan`: the PR #128 review's sequence that made one call scan a whole class;
    `straddle` and `creep`: bounded live sets aimed at the rule that passes over deeper
    own-class blocks; `ladder`: one block grown by 16 bytes per `realloc` between
    short-lived blocks). The heap must stay within 5/4 (`steady`), 3/2 (the other six)
    or 2 times (adversarial) of D-013's on the same trace (reference sizes in the
    script), and for `straddle` and `creep` within D-121's bounded-live-set limit;
  - `malloc-scale-rust` builds 1,024, 2,048, 16,384 and 131,072 package-metadata-like
    entries through Rust's global allocator: at most 128 visits per entry, growing at
    most 1.5 times as fast as the entries, and the per-call maximum;
  - probes in the default and UBSan builds, each with its own 20 s limit and no core
    file: an invalid free, a double free and `calloc` shapes (`calloc(n, m)`, the
    overflow boundary on both sides, a recycled block with non-zero link bytes) must
    stay silent; `realloc` of a pointer that is not a block must fail with EINVAL;
    `realloc` of a freed block, overwrites of a size, a previous size or a list link,
    forged sizes that keep the magic (taken by an exact fit or a near-exact fit without
    a split: `nosplit-exact`, `nosplit-near`; merged by `realloc`; reaching the end of
    the arena; on the last block before the heap grows) must end in
    `sloplibc: heap corruption detected` with status 134, sizes just past the arena with
    "block header overwritten" and boundary-tag disagreements with "boundary tags do not
    match". Characterisation probes record outcomes without a fixed expectation:
    overflows of 1, 8, 16, 17 and 32 bytes of zeros or 'A's into a live or a free block
    and writes after free over the links must end in 0 or 134; the consistent forger
    (`forge-large`) and the forger who knows heap addresses (`uaf-forge`) may obtain an
    overlapping block, but only inside the arena (never exit 7), D-121's residual;
  - `malloc-test tail unlimited|pinned` in all four builds (the PR #128 review's free
    last block): the heap ends in a free block of 1,264 bytes, eight free blocks of
    1,024 bytes of the same class come before it on that class's list and no larger
    free block exists; a request for 1,104 bytes must get the last block without
    growing the heap, with the break unrestricted and with it pinned at the heap end,
    and in the default and UBSan builds that call must stay within the per-call maximum;
  - every workload once in the UBSan build and, except `scan`, in both debug builds
    (contents and consistency; the debug builds never merge free blocks and re-check
    every freed byte per call, so they have no per-call limit);
  - differential traces of `malloc`/`calloc(n, m)`/`posix_memalign`/`realloc`/`free`
    (sizes 1 byte to 4 MiB, alignments 8 to 4096 mixed with sizes, up to 256 live
    blocks, with and without an 8 MiB heap limit) against a model of every live block:
    alignment, inside the arena, no overlap, contents kept across `realloc` and
    untouched by a failed one, `calloc` zeroed, `malloc(0)`, `realloc(NULL, n)`,
    `realloc(p, 0)`, `posix_memalign` failure leaving `errno` and the output unchanged
    and returning ENOMEM, ENOMEM only when no free block that must fit exists (any
    block of a class above the request's, or of its own class when all of that class
    fits: D-121 lets a fitting own-class block beyond the 8 probes be passed over) and
    the heap cannot grow by the request plus one header and one page, and the heap
    checker every 512 calls. About 1.08 million calls in the default build, 360,000 in
    its UBSan build and 72,000 in each debug build.
- `make malloc-debug-run` also writes to the first and to the last byte of a freed
  payload (`uaf-first`, `uaf-last`); each must be detected at the next call.
- `tests/sloplibc/libc-test-slopio.c` tests `slop_write_all` (`slopio.h`, D-266). A reader
  child signals the writer while its pipe is full: a single `write()` is short or ends with
  `EINTR`, shown first, and the function still delivers every byte once. A reader that goes
  away part way gives `EPIPE`, not a stale `errno`. No descriptor makes `write()` return 0 for
  a buffer that is not empty, so the source is compiled once more with a `write()` that
  follows a script: no progress is `EIO`, also after a partial write, and `ENOSPC` and
  `EAGAIN` after a partial write are reported.
- Stage 6 adds `tests/sloplibc/libc-test-userdb.c` (the `/etc/passwd`, `/etc/group` and
  `/etc/shadow` parsers on files under `build/`, never the host's `/etc`) and
  `libc-test-identity.c` (the identity, supplementary-group and terminal helpers).
  A lookup that finds nothing must leave `errno` unchanged (0 and a preset `EBADF`)
  in all five lookups, and a missing file must be `ENOENT` (D-075).
  D-161 checks that a second reader leaves all three creator records, the group
  member list and the diagnostic intact. The unprivileged trust-switch case
  checks enforcement in a worker. Under the 32 MiB host limit, 40 sequential
  workers per database each load a 1 MiB malformed passwd, group and shadow file
  to exercise cleanup of all three thread-local buffers on failure (#237).
  #2a and #2b are implemented in 2026-12-04 and run in all four host builds and the
  default/UBSan builds in QEMU. The userdb fuzz suite (#2c) and the shared-config parser
  fuzz suite (#6) are implemented in 2026-12-04; the journal-record fuzz suite (#7/#8) is
  `make journal-fuzz` (D-058). The
  PBKDF2/SHA-256/HMAC code from Stage 6 #5a is checked against NIST CAVP SHA-256 vectors
  (the FIPS 180-4 algorithm), RFC 4231 and RFC 7914 §11 PBKDF2-HMAC-SHA256 vectors (D-060); #5a is
  implemented in 2026-12-04. Stage 6 #4 adds `user`/`group` host parser tests and, in
  `run-test-slopinit`, a fixed test account and supplementary group in the initramfs
  plus a 0600 root-only file: a oneshot reports its uid/gid/groups and
  `HOME`/`USER`/`LOGNAME`/`SHELL`, proves it cannot read the file or `setuid(0)`, units
  naming a missing user or group are failed while PID 1 stays up, and a user in 256
  supplementary groups makes the checked group-list lookup fail with `E2BIG`, failing
  only that unit before `exec` (D-050). Stage 6 #5b adds the console-login image and suite, the
  hash/lock host tests and the scratch-root `passwd` suite (D-048). Stage 6 #9 adds
  `run-test-stage6-system`, a two-boot suite on the real ext4 root (two users, a
  per-user service, passwd-backed `id`/`whoami`, a persistent journal record, and a
  login prompt with no shell before credentials); it joins `make run-tests` with the #1
  disk probe.
- Generated expected-value tables (`tests/sloplibc/*-cases.h`) hold data produced once
  from the host's glibc and cross-checked where a second oracle exists. Only the data is
  committed; each file's header says how it was made. The Stage 2 #8 maths table
  (`tests/sloplibc/math-trans-cases.h`) is the exception: its generator
  (`tests/sloplibc/gen/gen-math-transcendental.py`, standard-library Python only, fixed
  seed, deterministic) is kept and re-run by hand, because it is our own
  arbitrary-precision oracle (D-018). A result passes when it equals one of the two
  representable neighbours of the exact value (error below 1 ulp).
- `make math-consts-check` (part of `make check`) — re-runs
  `sloplibc/gen/gen-math-consts.py` and requires the committed
  `sloplibc/src/math-consts.c` to be identical (D-018).
- `make run-test-libc` — boots `libc-test` as `/init` and runs the libc unit/error tests
  inside QEMU with `QEMU_SMP=2`, so the thread, fork and clone stress tests run on
  two CPUs.
- `make run-test-libc-ubsan` — the same inside QEMU for the UBSan trap build, also
  with `QEMU_SMP=2`.
- `make rust-test-run` (part of `make check`) — Stage 8 #1 (D-065): runs the Rust test
  program `rust-test` (sloplibc's Rust interface over the C sloplibc) on the host: its
  sixteen checks (Unix vector pipe and stream lookup, public pthread cleanup, concurrent environment, key destructor, initial-thread TLS, Rust worker, C/Rust ABI,
  guarded mapping, vector growth, formatting, boxes,
  64- and 4096-byte aligned allocation
  and growth, a failed `try_reserve`, `errno` from a failed write, 128-bit arithmetic),
  arguments as raw bytes, a panic, an arithmetic overflow and a failed allocation each
  ending with SIGABRT and one report line at the exact source position, exit 1 when
  standard output is closed, a usage error, and no host path (repository or Rust
  sysroot) inside the binary. Report in `build/reports/rust-test-*.txt`.
  The ABI check links `tests/sloplibc/rust-abi.c` only into this test program.
  `tests/rust/abi.rs` compares sizes, alignments, field offsets and memory
  constants with the C compiler's values. Keep both lists in the same order;
  both `Pollfd` declarations are tested. This catches layout drift, not signedness
  or changes to function signatures.
  For D-154/D-155, `rust-test` accesses a C `_Thread_local` byte through both a
  pointer and a C read and exchanges `errno` in both directions. `libc-test`
  mixes a three-byte initializer aligned to 8192 with a zeroed array and rejects
  invalid startup metadata. A synthetic load-only header tests the no-TLS path.
  A child installs fresh TLS, checks the error slot starts at zero, provokes
  `EBADF` and checks the previous slot and `strerror` buffer in the same address
  space. The child then exits. This tests separate contexts, not concurrency.
  D-156 adds a real worker: `libc-test` synchronizes two live threads, checks
  distinct TIDs, stack bounds, initialized TLS, independent errors and callback
  results. It repeats start/join 64 times (160 under the host's 32 MiB address
  limit), tests exhaustion in a child, and only in QEMU faults a child process
  on the worker stack guard. `rust-test` runs a Rust callback that provokes
  `EBADF` and returns a token without changing the creator's errno.
  D-157: the creator and worker each start a `Vec`, rendezvous and grow it to
  4096 elements with different contents. `libc-test` checks 6144 increments
  under contention, three concurrent allocator users, aligned blocks, realloc
  contents and a cross-thread free. In QEMU it also forks during the allocation
  workload and allocates in the child.
  D-158: `libc-test` checks exhaustion, per-thread isolation, deletion and reuse
  across threads, clearing before destruction, visibility of a key without
  a destructor during other callbacks and the four-pass limit on
  re-registration. `rust-test` transfers a `Box` to a key and checks that its
  destructor runs once before join returns; the parent sees no binding.
  D-163/164: `rust-test` calls `pthread_create` and `pthread_join` directly,
  checks handle/attribute layouts and runs 64 workers whose registered TLS
  destructors drop Rust vectors before join. This exercises the ABI from
  `no_std`, not upstream `thread_local!`. In each libc guest, 65 batches of
  four joinable workers alternate return and explicit exit. Check TLS/key
  ordering, stale IDs, two competing joiners, fork isolation, failed creation,
  and 161 detached workers. The detached stress also runs under the 32 MiB
  host limit. Separate host modes verify 32 registrations from four workers,
  initial TLS before `atexit`, and termination after `pthread_exit` in main.
  Issue #280 adds the stress gaps: `tests/sloplibc/libc-test-fork.c` keeps heap,
  pthread-key and timezone workers using their APIs while the main thread
  alternates `fork()` and `slop_clone(0)` 32 times; every child uses the same
  APIs, and a child that hangs is killed after 20 s. The shared-heap test repeats
  its child with `slop_clone(0)`. The zone-worker test synchronizes a reload
  worker with the creator's conversions and yields periodically, so removing the
  zone lock fails on one CPU as well as several. The environment test links
  libc-test with `-Wl,--wrap=free` and watches the exact retired entry: a fork
  child must free another thread's retired entry, and the parent keeps it until
  that worker exits. The thread test compares both the VMA count and total mapped
  bytes from `/proc/self/maps` (mounting `/proc` as PID 1 in QEMU) before and
  after the reuse loop, and adds a failed-start child where `RLIMIT_NPROC=0`
  makes clone fail after the stack and TLS mappings exist; both mappings are gone
  and the handle is reusable. `libc-test` also checks a table of synthetic
  program headers for `slop_tls_prepare` rejection cases, the startup exit 127
  and stderr diagnostic on malformed metadata, the same under the limited
  address-space run, execvp (EACCES across later misses, ENOEXEC without a shell,
  empty PATH entries and the default `/bin:/usr/bin` PATH), and
  `pthread_getattr_np` returning EOPNOTSUPP for the initial thread.
- `make userdb-fuzz` (part of `make check`) — generates 10,000 deterministic identity
  database files (seed `0x6A10`) and feeds every file to the passwd, group and shadow
  parsers through a host-only `libc-test` mode. It runs the debug, UBSan-trap and
  default builds under a 510-second limit per build (`USERDB_FUZZ_TIMEOUT=N` overrides it), requires every generated regular file to be enumerated and the full count reported,
  and writes a report. The corpus mixes valid and malformed fields, CRLF, NUL bytes,
  comments, 4 KiB boundaries, 256/257-member groups and random tails (#2c, D-047).
  The limit is a hang guard by D-081's rule, 4x the slowest measured run rounded up to
  30 s. The debug build's time depends on the order in which the directory lists the
  files. Since PR #296 a growing shadow buffer is copied and wiped instead of passed to
  `realloc`; measured on an x86_64 host on 2026-12-17, 10,000 files took 70-77 s in
  random orders (12-28 s before it) and 126 s largest first (1.6 s before). CI took 15 to
  75 s. The other two builds take about 1 s. Not measured on the D-070 host.
- `make resolv-unit` / `resolv-fuzz` (part of `make check`) — `resolv-test`, built
  with UBSan traps against the UBSan sloplibc: hand-made DNS names, queries and
  replies (malformed ones included), the `slopresolv.h` argument checks and status
  texts, then 12,000 generated DNS replies the same way as `slopnet-fuzz` (D-074).
- `make resolv-host-test` (part of `make check`) — `tests/sloplibc/resolv_test.py`
  drives `resolv-test lookup` and `resolv-test connect`, which call `slop_resolve` and
  `slop_tcp_connect`, against the scripted DNS server on 127.0.0.1 and 127.0.0.2 and
  TCP servers on loopback, as an ordinary user: answers, CNAME chains, NXDOMAIN,
  SERVFAIL, wrong ID, source or question (ignored), compression loops, timeouts with
  retry to the next server, TC completed over TCP, `/etc/hosts` first, the overall
  time limit, refused group- or world-writable, FIFO, directory and over-64 KiB files
  (a named file with a foreign owner only when run as root; the system's own file
  with a foreign owner is tested in QEMU, D-084), and TCP connections by address, hosts
  name and DNS name, falling through to the next address, refused, timed out, and a
  silent first address limited to its share of the time. Report in
  `build/reports/resolv-host-test-*.txt`.
- `make config-fuzz` (part of `make check`) — generates 10,000 deterministic
  configuration inputs (seed `0x6C0F`) and parses every file through a host-only
  `libc-test` mode (`slop-config-fuzz DIR`) in the debug, UBSan-trap and default builds,
  each under a 90-second limit. The corpus mixes valid `key = value` entries, comments,
  blanks, CRLF, missing `=`, empty keys, NUL bytes, quoted and inline-`#` values, 4 KiB
  line boundaries, random bytes and one over-large file. The same `libc-test` suite has
  the parser's syntax, limit, `file:line`, callback-stop and buffer-mode unit tests;
  `slopinit-test-run` covers the migration (`file:line` unit diagnostics, CRLF). Report
  in `build/reports/config-fuzz-*.txt` (#6, D-049).
- In `run-test-libc` and `run-test-libc-ubsan`, PID 1 forks a child that writes
  to a `PROT_NONE` page. The parent requires `SIGSEGV`. The host suite checks
  the page size, alignment errors, adjacent page and permission restoration
  without deliberately faulting.
- `make run-test-rust` (part of `run-tests`) — boots `rust-test` as `/init`: it runs its
  sixteen checks (including the Rust worker) as PID 1, prints `rust-test: PASS (16 checks)`
  on `ttyS0` and powers off through `slop_reboot`.

## In sloplibc's own repository

`make check` there runs every suite of this file that `make check` runs here, the static analysis of
all C and Rust sources and a second build. `ubsan-trap-run` checks only sloplibc's own programs and
libraries; here the top `Makefile` adds those of the other components. `make run-tests` boots
`run-test-libc`, `run-test-libc-ubsan` and `run-test-rust`. `make release` writes the source archive
and builds the library from it. All of them link what is built from `sloplibc/`, never the older
`sloplibc` in `sdk/` (D-260).

Here, `make split-test-sloplibc` writes that repository and tries it with short suites
([TESTING.md](../TESTING.md)), and `make run-test-sdk` boots `libc-test` there. The suites of
`slopcc-build/` that run these tests on the build by `slopcc` stay in Slopinux/slopinux.
