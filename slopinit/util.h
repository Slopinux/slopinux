#ifndef SLOPINIT_UTIL_H
#define SLOPINIT_UTIL_H

#include <stddef.h>

typedef unsigned long long slop_u64;

/* Monotonic milliseconds for deadlines and restart timers. */
slop_u64 slop_now_ms(void);

/* Wall-clock nanoseconds for journal timestamps. */
slop_u64 slop_realtime_ns(void);

/* Write the whole buffer, retrying short writes and EINTR. Returns 0 or -1. */
int slop_write_all(int fd, const void *buf, size_t len);

/* Read a regular file into buf (NUL-terminated); returns the length or -1. */
long slop_read_file(const char *path, char *buf, size_t cap);

/* Parse unsigned decimal digits; returns 0 on success, -1 on empty/overflow. */
int slop_parse_uint(const char *text, unsigned int *value);

/* Service names are 1..63 bytes of [A-Za-z0-9_-]. */
int slop_valid_name(const char *name);

/* Create an absolute directory path and its parents; EEXIST is success. */
int slop_mkdir_p(const char *path);

#endif
