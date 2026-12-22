#ifndef SLOP_STDIO_H
#define SLOP_STDIO_H

#include <stdarg.h>
#include <stddef.h>

/*
 * Slopinux standard I/O (D-015, D-162). Each operation locks its stream.
 * Finish all direct uses before fclose. After a multithreaded fork, busy
 * streams in the child lose their buffers and report an error. Any held
 * stream lock counts as busy, even during a read-only query like ferror.
 * Streams are fully buffered except
 * stdout (line buffered) and stderr (unbuffered); reading stdin flushes stdout first.
 * Buffered output is flushed when main returns, not by _exit. Every stream opened by
 * fopen has O_CLOEXEC set.
 */

typedef struct slop_file FILE;

#define EOF (-1)
#define BUFSIZ 4096

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

/*
 * mode: "r", "w" or "a", optionally followed by '+', 'b' (ignored) and, with "w",
 * 'x' (fail with EEXIST if the file exists), each at most once and in any order.
 * Other modes fail with EINVAL. New files are created with mode 0666 minus the umask.
 */
FILE *fopen(const char *path, const char *mode);
int fileno(FILE *stream);
int fclose(FILE *stream);
int fflush(FILE *stream);

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream);

int fgetc(FILE *stream);
int getc(FILE *stream);
int getchar(void);
int fputc(int c, FILE *stream);
int putc(int c, FILE *stream);
int putchar(int c);
int fputs(const char *s, FILE *stream);
int puts(const char *s);

int feof(FILE *stream);
int ferror(FILE *stream);
void clearerr(FILE *stream);

/*
 * Formatted output (D-015). Supported: flags "-+ #0", width and precision (digits or
 * '*'), lengths hh h l ll j z t, conversions d i u o x X c s p %, and f F e E g G a A
 * for double (exact, rounded half to even). %n, wide characters (%lc %ls) and L fail
 * with EINVAL before anything is written. A result longer than INT_MAX fails with
 * EOVERFLOW, also before the conversion that would pass it is written. %s of NULL
 * prints "(null)"; %p prints "0x" and lowercase hex ("0x0" for NULL).
 */
int printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
int fprintf(FILE *stream, const char *format, ...) __attribute__((format(printf, 2, 3)));
int sprintf(char *buf, const char *format, ...) __attribute__((format(printf, 2, 3)));
int snprintf(char *buf, size_t size, const char *format, ...)
    __attribute__((format(printf, 3, 4)));
int vprintf(const char *format, va_list ap) __attribute__((format(printf, 1, 0)));
int vfprintf(FILE *stream, const char *format, va_list ap)
    __attribute__((format(printf, 2, 0)));
int vsprintf(char *buf, const char *format, va_list ap)
    __attribute__((format(printf, 2, 0)));
int vsnprintf(char *buf, size_t size, const char *format, va_list ap)
    __attribute__((format(printf, 3, 0)));

#endif
