#ifndef SLOP_STDIO_IMPL_H
#define SLOP_STDIO_IMPL_H

#include <stddef.h>
#include <stdio.h>

/* Stream flags. */
#define SLOP_F_READ    0x01u /* opened for reading */
#define SLOP_F_WRITE   0x02u /* opened for writing */
#define SLOP_F_EOF     0x04u /* end-of-file indicator */
#define SLOP_F_ERR     0x08u /* error indicator */
#define SLOP_F_LINEBUF 0x10u /* flush after a newline */
#define SLOP_F_STATIC  0x20u /* stdin/stdout/stderr: not freed by fclose */

/* What the buffer currently holds. */
enum slop_file_state {
    SLOP_IDLE = 0,
    SLOP_READING, /* buf[pos..len) is unread input */
    SLOP_WRITING  /* buf[0..pos) is pending output */
};

struct slop_file {
    int fd;
    unsigned int flags;
    enum slop_file_state state;
    unsigned char *buf; /* NULL with cap 0: unbuffered */
    size_t cap;
    size_t pos;
    size_t len;
    struct slop_file *next; /* list of open streams, for fflush(NULL) and exit */
};

/* Writes n bytes through the stream's buffer; returns how many were accepted. */
size_t slop_stdio_write(FILE *f, const void *data, size_t n);

#endif
