#ifndef SLOP_STRING_H
#define SLOP_STRING_H

#include <stddef.h>

/* Memory functions used by the compiler and by libc itself. */
void *memcpy(void *dest, const void *src, size_t count);
void *memmove(void *dest, const void *src, size_t count);
void *memset(void *dest, int value, size_t count);
int memcmp(const void *left, const void *right, size_t count);
/* 0 if equal, nonzero otherwise; a compiler helper for Rust code (D-067). */
int bcmp(const void *left, const void *right, size_t count);
void *memchr(const void *s, int c, size_t count);

/* strtok keeps one position per thread. Use strtok_r for nested token streams. */
size_t strlen(const char *s);
char *strcpy(char *dest, const char *src);
char *strncpy(char *dest, const char *src, size_t count);
int strcmp(const char *left, const char *right);
int strncmp(const char *left, const char *right, size_t count);
char *strcat(char *dest, const char *src);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *haystack, const char *needle);
char *strtok(char *str, const char *delim);
char *strtok_r(char *str, const char *delim, char **saveptr);
char *strdup(const char *s);

/* Unknown numbers use a per-thread buffer overwritten by the next unknown number. */
char *strerror(int error);

#endif
