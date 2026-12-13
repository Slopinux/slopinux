#ifndef SLOP_SYS_RESOURCE_H
#define SLOP_SYS_RESOURCE_H

/*
 * Resource limits (getrlimit(2), setrlimit(2)). x86_64 Linux resource numbers and
 * struct layout, defined here instead of the kernel UAPI headers (D-006).
 */
typedef unsigned long rlim_t;

#define RLIM_INFINITY (~0UL)

#define RLIMIT_CPU    0
#define RLIMIT_FSIZE  1
#define RLIMIT_DATA   2
#define RLIMIT_STACK  3
#define RLIMIT_CORE   4
#define RLIMIT_RSS    5
#define RLIMIT_NPROC  6
#define RLIMIT_NOFILE 7
#define RLIMIT_MEMLOCK 8
#define RLIMIT_AS     9

struct rlimit {
    rlim_t rlim_cur;
    rlim_t rlim_max;
};

/* Each returns 0, or -1 with errno set. */
int getrlimit(int resource, struct rlimit *limit);
int setrlimit(int resource, const struct rlimit *limit);

#endif
