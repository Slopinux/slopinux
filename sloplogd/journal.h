#ifndef SLOPLOG_JOURNAL_H
#define SLOPLOG_JOURNAL_H

#include <stddef.h>
#include <sys/types.h>

/*
 * On-disk journal format (Stage 6 #7, D-048).
 *
 * One file holds records back to back. Each record is a 48-byte header followed by
 * service, ident and payload bytes:
 *
 *   offset  size  field
 *   0       8     magic "SLOPJNL1"
 *   8       4     total record length, little endian (header + strings + payload)
 *   12      4     CRC32C (Castagnoli) of bytes 16..total-1, little endian
 *   16      8     sequence number, little endian
 *   24      8     timestamp in nanoseconds since the epoch, little endian
 *   32      4     pid, little endian
 *   36      4     uid, little endian
 *   40      4     gid, little endian
 *   44      1     origin: 0 managed service, 1 /dev/log
 *   45      1     stream: 0 stdout, 1 stderr
 *   46      1     service length (0..63)
 *   47      1     ident length (0..63)
 *   48      ...   service bytes, ident bytes, payload bytes
 *
 * The CRC covers the sequence number through the payload, not the magic, length or
 * CRC field. A reader validates the magic, the length bound and the checksum before
 * using a record; the first invalid or truncated record ends the scan. The writer
 * truncates the active file at that point on startup so appends restart cleanly.
 *
 * The active file is <dir>/journal.log. Rotation renames it to journal.log.1 and
 * older files shift up; keep_files counts the active file plus the rotated ones.
 * Every active-file record is written with one write(2) followed by fsync(2).
 */

#define JOURNAL_MAGIC_SIZE 8
#define JOURNAL_HEADER_SIZE 48
#define JOURNAL_SERVICE_MAX 64
#define JOURNAL_IDENT_MAX 64
#define JOURNAL_DATA_MAX 4096
#define JOURNAL_RECORD_MAX \
    (JOURNAL_HEADER_SIZE + JOURNAL_SERVICE_MAX - 1 + JOURNAL_IDENT_MAX - 1 + \
     JOURNAL_DATA_MAX)
#define JOURNAL_PATH_MAX 4096

enum journal_origin {
    JOURNAL_ORIGIN_MANAGED = 0,
    JOURNAL_ORIGIN_DEVLOG = 1
};

enum journal_stream {
    JOURNAL_STREAM_OUT = 0,
    JOURNAL_STREAM_ERR = 1
};

struct journal_record {
    unsigned long long seq;
    unsigned long long timestamp_ns;
    int pid;
    uid_t uid;
    gid_t gid;
    unsigned int origin;
    unsigned int stream;
    char service[JOURNAL_SERVICE_MAX];
    char ident[JOURNAL_IDENT_MAX];
    unsigned int len;
    char data[JOURNAL_DATA_MAX];
};

struct journal_store {
    char dir[JOURNAL_PATH_MAX];
    unsigned long long max_file_size;
    unsigned int keep_files;
    int fd;
    unsigned long long current_size;
    unsigned long long next_seq;
    unsigned long long disk_drops;
};

/* CRC32C (Castagnoli), reflected polynomial 0x82F63B78. Exposed for the unit test. */
unsigned int journal_crc32c(const void *data, size_t length);

/*
 * Encode a record into `buffer` (at least JOURNAL_RECORD_MAX bytes). `record->seq` is
 * used as given. Returns 0 and sets *length, or -1 with errno EINVAL/ENOSPC.
 */
int journal_encode(const struct journal_record *record, unsigned char *buffer,
                   size_t capacity, size_t *length);

/*
 * Decode one complete record. `length` may be larger than the record; *used receives
 * the record length. Returns 0, or -1 with errno EINVAL for a bad magic, length,
 * field combination or checksum.
 */
int journal_decode(const unsigned char *buffer, size_t length,
                   struct journal_record *record, size_t *used);

/*
 * Open (creating if needed) the journal in `dir`, recover the active file, and find
 * the next sequence number across all kept files. Returns 0 or -1 with errno set.
 */
int journal_open(struct journal_store *store, const char *dir,
                 unsigned long long max_file_size, unsigned int keep_files);
void journal_close(struct journal_store *store);

/*
 * Append one record, assigning its sequence number. The record is synced before this
 * returns. On failure the active file is truncated back to its previous length, the
 * disk-drop counter grows, and -1 is returned with errno set. A caller may retry.
 */
int journal_append(struct journal_store *store, struct journal_record *record);

/* Return 0 to continue, non-zero to stop the walk (journal_walk returns that value). */
typedef int (*journal_visit)(const struct journal_record *record, void *context);

/*
 * Visit matching records oldest first across every kept file. `after` skips sequence
 * numbers <= after. A non-NULL `service` filters managed records only; a non-NULL
 * `ident` filters /dev/log records only. /dev/log records have no managed service
 * name and are never selected by `service`, and managed records are never selected
 * by `ident`. A corrupt or truncated tail ends the scan of its file; newer files are
 * still read.
 */
int journal_walk(const struct journal_store *store, unsigned long long after,
                 const char *service, const char *ident, journal_visit visit,
                 void *context);
int journal_merge(const struct journal_store *first, const struct journal_store *second,
                  unsigned long long after, const char *service, const char *ident,
                  journal_visit visit, void *context);
/* Remove rotations outside a reduced budget, including pre-split history. */
int journal_trim(const struct journal_store *store);

/*
 * Host-test fault injection. The definitions exist only in the SLOPLOG_TEST build;
 * the declarations are always visible so the static analyzer can check the test
 * source without special flags.
 */
void journal_test_fail_next_write(int error);
void journal_test_fail_next_fsync(int error);

#endif
