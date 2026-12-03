#ifndef SLOPLOG_PROTOCOL_H
#define SLOPLOG_PROTOCOL_H

/*
 * Journal wire format (D-019). Both channels are Unix stream sockets under /run/slop.
 *
 * Ingest record:
 *   RECORD <timestamp_ns> <pid> <service> <stream> <len>\n<len raw bytes>
 *
 * Query request (one line):
 *   QUERY [service=NAME] [tail=N] [after=SEQ] [limit=N]\n
 *
 * Query response:
 *   ENTRY <seq> <timestamp_ns> <pid> <service> <stream> <len>\n<len raw bytes>
 *   ...
 *   END <next_seq> <dropped>\n
 *
 * Every field is ASCII. service names contain no spaces and stream is "out" or "err".
 */

#define SLOPLOG_SOCKET_DIR "/run/slop"
#define SLOPLOG_SOCKET_DIR_ENV "SLOPLOG_SOCKET_DIR"
#define SLOPLOG_INGEST_SOCKET "/run/slop/log.sock"
#define SLOPLOG_QUERY_SOCKET "/run/slop/logq.sock"
#define SLOPLOG_ENTRY_MAX 4096
#define SLOPLOG_HEADER_MAX 256
#define SLOPLOG_RING_ENTRIES 256

#endif
