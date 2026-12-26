#ifndef SLOPLOG_CONFIG_H
#define SLOPLOG_CONFIG_H

#include <stddef.h>

/*
 * /etc/slop/sloplog.conf (Stage 6 #7, D-053). The syntax and bounds come from the
 * shared Stage 6 #6 parser (slopconfig.h, D-049): one `key = value` per line, blank
 * lines and lines whose first non-space byte is `#` ignored, values are decimal
 * bytes/counts. A missing file keeps the defaults. A malformed line or value is
 * reported as file:line; an invalid value is ignored and a syntax error stops the
 * file at that line after keeping the values parsed before it.
 *
 * Keys: max_file_size (8192..64 MiB), keep_files (1..64), rate (1..1000000
 * records/s per uid), burst (1..1000000).
 */

/* Where sloplogd keeps its files, and what overrides these paths and the one of
 * /dev/log. Only sloplogd uses them; the protocol is in include/sloplogd.h. */
#define SLOPLOG_JOURNAL_DIR "/var/log/slop"
#define SLOPLOG_JOURNAL_DIR_ENV "SLOPLOG_JOURNAL_DIR"
#define SLOPLOG_DEV_LOG_ENV "SLOPLOG_DEV_LOG"
#define SLOPLOG_CONFIG "/etc/slop/sloplog.conf"
#define SLOPLOG_CONFIG_ENV "SLOPLOG_CONFIG"

#define SLOPLOG_DEFAULT_MAX_FILE_SIZE 1048576ULL
#define SLOPLOG_DEFAULT_KEEP_FILES 4
#define SLOPLOG_DEFAULT_RATE 100
#define SLOPLOG_DEFAULT_BURST 200

struct sloplog_config {
    unsigned long long max_file_size;
    unsigned int keep_files;
    unsigned int rate;
    unsigned int burst;
};

void sloplog_config_defaults(struct sloplog_config *config);

/* Read `path`; always leaves `config` usable. Diagnostics go to stderr. */
void sloplog_config_load(const char *path, struct sloplog_config *config);

#endif
