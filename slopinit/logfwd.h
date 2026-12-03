#ifndef SLOPINIT_LOGFWD_H
#define SLOPINIT_LOGFWD_H

#include <stddef.h>

/* Bounded, non-blocking journal forwarder. It never blocks PID 1. */
void logfwd_init(void);
void logfwd_record(const char *service, int pid, const char *stream,
                   const char *data, size_t len);
void logfwd_flush(void);

/* Format to the console and the journal as the "slopinit" service. */
void slop_log(const char *format, ...) __attribute__((format(printf, 1, 2)));

#endif
