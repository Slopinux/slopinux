#ifndef SLOP_MALLOC_TEST_H
#define SLOP_MALLOC_TEST_H

/* Shared by malloc-test.c and malloc-test-probe.c (D-121). */

#include <stddef.h>

/* Test hooks in malloc.c (SLOP_MALLOC_TEST builds only, malloc-test-hooks.h). */
extern unsigned long slop_malloc_test_visits;
extern unsigned long slop_malloc_test_poison_bytes;
extern unsigned long slop_malloc_test_brk_limit;
extern unsigned long slop_malloc_test_call_last;
extern unsigned long slop_malloc_test_call_max;
void slop_malloc_test_heap(unsigned long *base, unsigned long *end);
size_t slop_malloc_test_largest_free(void);
int slop_malloc_test_check(void);

/* Output through write(2) only (malloc-test.c). */
void out(const char *s);
void out_num(unsigned long v);

/* The probes (malloc-test-probe.c, default builds); 2 for an unknown mode. */
int malloc_test_probe(int argc, char **argv);

#endif
