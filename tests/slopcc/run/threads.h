/* The thread-local objects and functions the units of the threads run test share. */
#ifndef THREADS_H
#define THREADS_H

struct pair { char a; long b[2]; int c; };

/* threads.c.in */
extern _Thread_local int tl_int;
extern _Thread_local long tl_long;
extern _Thread_local unsigned char tl_uchar;
extern _Thread_local struct pair tl_pair;

/* threads.2.c.in */
extern _Thread_local int unit2_int;
extern _Thread_local short unit2_array[];
int unit2_sum(void);
int unit2_static(void);
struct pair *unit2_pair(const struct pair *from);

/* threads.gcc.c.in */
extern _Thread_local int gcc_int;
extern _Thread_local int gcc_zero;
extern _Thread_local int gcc_array[3];
int gcc_sum(void);
int gcc_reads(void);
void gcc_writes(int v);
int *gcc_address(void);

#endif
