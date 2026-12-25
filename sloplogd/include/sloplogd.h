#ifndef SLOPLOGD_H
#define SLOPLOGD_H

/*
 * The journal protocol of sloplogd (D-019, D-048), for every program that writes to the
 * journal or reads it. sloplogd owns this file: no other program writes the format out
 * again (D-266). Root-only Unix stream sockets carry managed records and queries;
 * /dev/log is a datagram channel.
 *
 * The protocol has no version number. It only grows: what is valid today keeps its
 * meaning, and a new field is optional and comes after the others or has a name (KEY=).
 * sloplogd is released first, because it refuses a RECORD with a field that it does not
 * know. Something incompatible gets a new first word in place of RECORD, QUERY, ENTRY
 * or END. tests/sloplogd/messages.py keeps messages that every later version must
 * understand.
 *
 * Managed ingest record (root-only /run/slop/log.sock):
 *   RECORD <timestamp_ns> <pid> <service> <stream> <len> [uid=<uid> gid=<gid>]\n
 *   <len raw bytes>
 * PID 1 adds the optional uid=/gid= fields only for a unit whose resolved identity
 * is not root; root units and the fixed login writer omit them (sloplogd then uses
 * its own uid/gid). SLOPLOG_RECORD and SLOPLOG_RECORD_ID below write the line. A
 * managed record with an explicit non-root uid shares the per-uid token bucket with
 * /dev/log and a dropped record counts as rate_limited; records without uid= and
 * records with uid=0 are unlimited.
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
 * Query request (one line, root-only /run/slop/logq.sock; at most
 * SLOPLOG_QUERY_MAX - 1 bytes with the newline):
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

/* A client that honours SLOPLOG_SOCKET_DIR_ENV looks for the sockets in that directory
 * instead. The tests use it; programs that handle passwords do not read it. */
#define SLOPLOG_SOCKET_DIR "/run/slop"
#define SLOPLOG_SOCKET_DIR_ENV "SLOPLOG_SOCKET_DIR"
#define SLOPLOG_INGEST_NAME "log.sock"
#define SLOPLOG_QUERY_NAME "logq.sock"
#define SLOPLOG_INGEST_SOCKET SLOPLOG_SOCKET_DIR "/" SLOPLOG_INGEST_NAME
#define SLOPLOG_QUERY_SOCKET SLOPLOG_SOCKET_DIR "/" SLOPLOG_QUERY_NAME
#define SLOPLOG_DEV_LOG "/dev/log"

/* The longest payload, and buffers for a RECORD, ENTRY or END line and a QUERY line. */
#define SLOPLOG_ENTRY_MAX 4096
#define SLOPLOG_HEADER_MAX 256
#define SLOPLOG_QUERY_MAX 256

/* printf formats of the RECORD line: unsigned long long timestamp_ns, int pid,
 * const char *service, const char *stream, unsigned long len, and with _ID also
 * unsigned int uid and unsigned int gid. */
#define SLOPLOG_RECORD "RECORD %llu %d %s %s %lu\n"
#define SLOPLOG_RECORD_ID "RECORD %llu %d %s %s %lu uid=%u gid=%u\n"

#endif
