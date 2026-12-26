# sloplogd status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### sloplogd

- **State:** SYSTEM-TESTED
- **Implemented:** checksummed append-only journal in `/var/log/slop/` with `fsync`, truncated-tail recovery, rotation (`max_file_size` 1 MiB, `keep_files` 4), sequence continuation, up to four root-only ingest clients (a fifth is refused and counted) and the query socket (0600), `/dev/log` datagram socket root:root 0666 with `SO_PASSCRED`/`SCM_CREDENTIALS`, sanitized idents, 4 KiB datagram limit, per-uid token bucket (100/s, burst 200) whose 64-slot table reclaims or evicts slots instead of refusing a new uid (D-078), spoof/oversize/rate/credential counters, root-owned config through the shared parser (D-053), missing journal parents created 0755 and the journal directory 0700; `login` failure records use the fixed service name `login` (D-048)
- **Protocol:** `sloplogd/include/sloplogd.h`, for every program that writes or reads the journal (D-269)
- **Missing:** kernel log capture, structured priorities, independent review
- **Builds:** ok 2026-12-05 (ELF audit)
- **Tests:** host `sloplogd-test` 91 checks PASS 2026-12-26 in the regular and UBSan builds, 24 of them with the messages kept in `tests/sloplogd/messages.py` (D-266), and `journal-chain-test` with `slopinit`'s forwarder and `sloplog`; the rate-limiter unit test `ratelimit-test` in both builds (more than 64 uids, slot reclaim and LRU eviction, steady-sender refill; #69, D-078) (filters, tail, follow, malformed records, a second ingest writer not displacing PID 1, restart, truncated tail, rotation, `/dev/log` credentials/ident/spoofing/oversize/rate, write-failure accounting, config diagnostics, no daemon) plus `journal-test` (record format, CRC32C, recovery, rotation, injected `ENOSPC`/`EIO`); QEMU journal checks in `run-test-slopinit` (including the mid-run `sloplogd` outage queue flush and dropped-bytes note, #163); the Stage 6 #9 suite returns a boot-1 record after reboot
- **Known problems:** query responses block the daemon while being written; no kernel log capture; a `/var` or `/var/log` created 0700 by an older daemon is not repaired by sloplogd

## Known issues

- `sloplogd` accepts at most four concurrent root-only ingest clients (PID 1, login and
  two spare slots), and counts and logs a refused fifth connection (D-053). The socket is
  protected only by its 0600 mode and the root-owned `/run/slop` directory. A `/var` or
  `/var/log` created 0700 by an older `sloplogd` (before D-147) is not repaired by the
  daemon; the administrator must change it to 0755.
- The journal is disk-backed (D-053): `/var/log/slop/journal.log` plus rotated
  `journal.log.N` files, mode 0600, 1 MiB and four files by default. It accepts four
  root-only ingest connections and a query blocks the daemon while its response is
  written. The rate table and the END counters reset when `sloplogd` restarts. `/dev/log`
  records carry no priority and no kernel-log capture exists; the first line of a datagram
  is the self-declared ident. The Stage 6 #9 suite returns a boot-1 record after a reboot;
  host and QEMU tests prove survival of a daemon restart, truncated/corrupt-tail recovery,
  rotation, filters and every `/dev/log` rejection/counter path.
- A `sloplogd` that dies mid-run is covered by `run-test-slopinit`: PID 1 reconnects,
  flushes the queued record and reports the overflow drop count after the automatic
  restart (#163); the host `logfwd-test` still covers the partial-record drop on a lost
  connection.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-273). The
   files are ready; the first release there is 0.1.1. `sloplog` and `stage6-journal-record` wait for
   that release, because they pin the header (D-272). Nobody has created the repository yet.
2. Before the last step of the move removes the source here: an SDK with the debug allocator's
   `sloplibc`, for `journal-fuzz-debug` (D-273).
3. Stage 7: kernel log capture and priorities.
