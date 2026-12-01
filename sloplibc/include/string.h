#ifndef SLOP_STRING_H
#define SLOP_STRING_H

#include <stddef.h>

/* Memory functions used by the compiler and by libc itself. */
void *memcpy(void *dest, const void *src, size_t count);
void *memmove(void *dest, const void *src, size_t count);
void *memset(void *dest, int value, size_t count);
int memcmp(const void *left, const void *right, size_t count);

#endif
