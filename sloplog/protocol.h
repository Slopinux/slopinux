#ifndef SLOPLOG_PROTOCOL_H
#define SLOPLOG_PROTOCOL_H

/*
 * Journal wire format (D-019, extended by D-048). Root-only Unix stream sockets keep
 * the managed-service protocol; /dev/log is a datagram channel.
 *
 * Managed ingest record (root-only /run/slop/log.sock):
 *   RECORD <timestamp_ns> <pid> <service> <stream> <len> [uid=<uid> gid=<gid>]\n
 *   <len raw bytes>
 * PID 1 adds the optional uid=/gid= fields only for a unit whose resolved identity
 * is not root; root units and the fixed login writer omit them (sloplogd then uses
 * its own uid/gid). A managed record with an explicit non-root uid shares the
 * per-uid token bucket with /dev/log and a dropped record counts as rate_limited;
 * records without uid= and records with uid=0 are unlimited.
 *
 * /dev/log datagram:
 *   <ident>\n<message>
 * The first line is the sender's self-declared ident (up to 63 bytes; bytes outside
 * [A-Za-z0-9._-] become '_'), the rest is the message. The daemon records the
 * kernel-supplied SCM_CREDENTIALS uid/gid instead of trusting the ident. A datagram
 * over 4096 bytes or without a newline is rejected. Managed service names cannot be
 * assigned through /dev/log; an ident equal to a name already seen on the root-only
 * channel is counted as a spoofing attempt but is still stored only as an ident.
 *
 * Query request (one line, root-only /run/slop/logq.sock):
 *   QUERY [service=NAME] [ident=NAME] [tail=N] [after=SEQ] [limit=N]\n
 *
 * Query response:
 *   ENTRY <seq> <timestamp_ns> <pid> <uid> <gid> <origin> <service> <ident> <stream> <len>\n
 *   <len raw bytes>
 *   ...
 *   END <next_seq> <disk_drops> <oversized> <rate_limited> <spoofed> <no_credentials> <malformed> <refused_ingest> <trusted_drops> <untrusted_drops> <byte_drops>\n
 *
 * origin is 0 for a managed service (service set, ident '-') and 1 for /dev/log
 * (service '-', ident set). service= filters managed records only; ident= filters
 * /dev/log records only. The END counters are cumulative since this sloplogd
 * started; disk_drops also counts a failed fsync, and refused_ingest counts
 * root-only ingest connections closed because all ingest slots were in use.
 * trusted_drops and untrusted_drops count failed writes per ring; byte_drops
 * is included in untrusted_drops and counts the per-uid storage quota.
 * Trusted managed records and /dev/log/non-root records occupy separate rings.
 * New END fields are appended; a reader that does not see a trailing field
 * keeps its previous value, and an older reader ignores fields after the ones it
 * knows. sloplogd writes one stderr line per refusal burst (consecutive refused
 * connections until an ingest connection is accepted).
 * Every field is ASCII. Managed service names contain no spaces and stream is "out"
 * or "err".
 */

#define SLOPLOG_SOCKET_DIR "/run/slop"
#define SLOPLOG_SOCKET_DIR_ENV "SLOPLOG_SOCKET_DIR"
#define SLOPLOG_INGEST_SOCKET "/run/slop/log.sock"
#define SLOPLOG_QUERY_SOCKET "/run/slop/logq.sock"
#define SLOPLOG_ENTRY_MAX 4096
#define SLOPLOG_HEADER_MAX 256

/* Persistent store and /dev/log paths (Stage 6 #7, D-048). */
#define SLOPLOG_JOURNAL_DIR "/var/log/slop"
#define SLOPLOG_JOURNAL_DIR_ENV "SLOPLOG_JOURNAL_DIR"
#define SLOPLOG_DEV_LOG "/dev/log"
#define SLOPLOG_DEV_LOG_ENV "SLOPLOG_DEV_LOG"
#define SLOPLOG_CONFIG "/etc/slop/sloplog.conf"
#define SLOPLOG_CONFIG_ENV "SLOPLOG_CONFIG"

#endif
