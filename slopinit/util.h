#ifndef SLOPINIT_UTIL_H
#define SLOPINIT_UTIL_H

#include <stddef.h>

typedef unsigned long long slop_u64;

/* Monotonic milliseconds for deadlines and restart timers. */
slop_u64 slop_now_ms(void);

/* Wall-clock nanoseconds for journal timestamps. */
slop_u64 slop_realtime_ns(void);

/* Write the whole buffer, retrying short writes and EINTR. Returns 0, or -1 with
 * errno set (EIO if write() made no progress). Also used by slopctl and sloplog. */
int slop_write_all(int fd, const void *buf, size_t len);

/* Parse unsigned decimal digits; returns 0 on success, -1 on empty/overflow. */
int slop_parse_uint(const char *text, unsigned int *value);

/* Service names are 1..63 bytes of [A-Za-z0-9_-]. */
int slop_valid_name(const char *name);

/* Create an absolute directory path and its parents; EEXIST is success. */
int slop_mkdir_p(const char *path);

/*
 * Open the tty behind the console, for an interactive unit or the rescue shell.
 * Linux never makes /dev/console itself a controlling terminal (it is opened as if
 * O_NOCTTY), so this opens the active console device named in
 * /sys/class/tty/console/active (the last entry is the primary one, e.g. "ttyS0").
 * Falls back to /dev/console, which works without job-control signals. Returns the
 * descriptor, or -1 with errno set.
 */
int slop_open_console_tty(void);

#endif
