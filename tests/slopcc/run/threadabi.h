/* The types and functions the units of the threadabi run test share. */
#ifndef THREADABI_H
#define THREADABI_H

struct small { short a, b; int c; };                  /* one INTEGER eightbyte */
struct mixed { double d; long l; };                   /* SSE and INTEGER */
struct large { long v[5]; };                          /* MEMORY */
struct counted { char c; _Atomic int n; float f; };   /* with an _Atomic member */

extern _Thread_local struct small tl_small;
extern _Thread_local struct mixed tl_mixed;
extern _Thread_local struct large tl_large;
extern _Thread_local struct counted tl_counted;

/* threadabi.c.in */
struct small slopcc_small(struct small s, int by);
struct counted slopcc_counted(struct counted s);

/* threadabi.gcc.c.in */
struct small gcc_small(struct small s, int by);
struct mixed gcc_mixed(struct mixed m);
struct large gcc_large(struct large l);
struct counted gcc_counted(struct counted s);
long gcc_sum(int n, ...);
long gcc_reads(void);
void *gcc_thread_pointer(void);

#endif
