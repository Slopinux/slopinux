#ifndef SLOP_STDLIB_H
#define SLOP_STDLIB_H

#include <stddef.h>

/*
 * Single-threaded heap allocator on brk(2). malloc(0) returns NULL; free(NULL) is a
 * no-op. Errors set errno and return NULL (ENOMEM, EINVAL).
 */
void *malloc(size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void free(void *ptr);

#endif
