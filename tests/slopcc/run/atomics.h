/* The objects and the work the threads of the atomics run test share: WORK is compiled
 * by slopcc in atomics.c.in and by GCC in atomics.gcc.c.in. */
#ifndef ATOMICS_H
#define ATOMICS_H

#define NTHREADS 4
#define ROUNDS 20000

struct shared {
    unsigned i;
    unsigned long l;
    unsigned short s;
    unsigned char c;
    int lock;
    unsigned long plain;        /* only changed while lock is held */
    unsigned cas;
    unsigned long swap;         /* what exchanges put in and took out */
    int refs;
    int data[8], ready, sum;
};

struct result {
    int n;
    unsigned long ints, longs, shorts, chars, seen;
    int last;
};

#define WORK(S, R)                                                                           \
    unsigned k, e;                                                                           \
    int free_lock;                                                                           \
                                                                                             \
    if ((R)->n == 0) {                                                                       \
        for (k = 0; k < 8; k++)                                                              \
            (S)->data[k] = (int)(k * k);                                                     \
        __atomic_store_n(&(S)->ready, 1, __ATOMIC_RELEASE);                                  \
    } else if ((R)->n == 1) {                                                                \
        while (!__atomic_load_n(&(S)->ready, __ATOMIC_ACQUIRE))                              \
            ;                                                                                \
        for (k = 0; k < 8; k++)                                                              \
            (S)->sum += (S)->data[k];                                                        \
    }                                                                                        \
    for (k = 0; k < ROUNDS; k++) {                                                           \
        (R)->ints += __atomic_add_fetch(&(S)->i, 1, __ATOMIC_RELAXED);                       \
        (R)->longs += __atomic_add_fetch(&(S)->l, 3, __ATOMIC_ACQ_REL);                      \
        (R)->shorts += __atomic_add_fetch(&(S)->s, 1, __ATOMIC_ACQUIRE);                     \
        (R)->chars += __atomic_sub_fetch(&(S)->c, 1, __ATOMIC_RELEASE);                      \
        {                                                                                    \
            if (k % 4 != 0) {                                                                \
                while (__atomic_exchange_n(&(S)->lock, 1, __ATOMIC_ACQUIRE) != 0)            \
                    ;                                                                        \
            } else {                                                                         \
                do {                                                                         \
                    free_lock = 0;                                                           \
                } while (!__atomic_compare_exchange_n(&(S)->lock, &free_lock, 1, 0,          \
                                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED));  \
            }                                                                                \
            (S)->plain += 2;                                                                 \
            (S)->plain--;                                                                    \
            __atomic_store_n(&(S)->lock, 0, __ATOMIC_RELEASE);                               \
        }                                                                                    \
        e = __atomic_load_n(&(S)->cas, __ATOMIC_RELAXED);                                    \
        while (!__atomic_compare_exchange_n(&(S)->cas, &e, e + 2, 0, __ATOMIC_ACQ_REL,       \
                                            __ATOMIC_ACQUIRE))                               \
            ;                                                                                \
        (R)->seen += __atomic_exchange_n(&(S)->swap, 1, __ATOMIC_ACQ_REL);                   \
    }                                                                                        \
    (R)->last = __atomic_sub_fetch(&(S)->refs, 1, __ATOMIC_ACQ_REL) == 0;

void slopcc_work(struct shared *s, struct result *r);
void gcc_work(struct shared *s, struct result *r);

#endif
