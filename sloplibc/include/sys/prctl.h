#ifndef SLOP_SYS_PRCTL_H
#define SLOP_SYS_PRCTL_H

/*
 * Process attributes (prctl(2)) used by SPAM's build sandbox (D-112). x86_64 Linux
 * values, defined here instead of the kernel UAPI headers (D-006).
 */
#define PR_SET_PDEATHSIG     1
#define PR_GET_PDEATHSIG     2
#define PR_GET_DUMPABLE      3
#define PR_SET_DUMPABLE      4
#define PR_CAPBSET_READ      23
#define PR_CAPBSET_DROP      24
#define PR_GET_SECUREBITS    27
#define PR_SET_SECUREBITS    28
#define PR_SET_NO_NEW_PRIVS  38
#define PR_GET_NO_NEW_PRIVS  39
#define PR_CAP_AMBIENT       47

/* PR_CAP_AMBIENT operations (arg2). */
#define PR_CAP_AMBIENT_IS_SET    1
#define PR_CAP_AMBIENT_RAISE     2
#define PR_CAP_AMBIENT_LOWER     3
#define PR_CAP_AMBIENT_CLEAR_ALL 4

/* Security bits (capabilities(7), PR_SET_SECUREBITS). */
#define SECBIT_NOROOT                    (1UL << 0)
#define SECBIT_NOROOT_LOCKED             (1UL << 1)
#define SECBIT_NO_SETUID_FIXUP           (1UL << 2)
#define SECBIT_NO_SETUID_FIXUP_LOCKED    (1UL << 3)
#define SECBIT_KEEP_CAPS                 (1UL << 4)
#define SECBIT_KEEP_CAPS_LOCKED          (1UL << 5)
#define SECBIT_NO_CAP_AMBIENT_RAISE      (1UL << 6)
#define SECBIT_NO_CAP_AMBIENT_RAISE_LOCKED (1UL << 7)

/*
 * One prctl operation. Slopinux passes the four further arguments explicitly (unused
 * ones as 0) instead of a variadic list. Returns the operation's non-negative result,
 * or -1 with errno set.
 */
int prctl(int option, unsigned long arg2, unsigned long arg3, unsigned long arg4,
          unsigned long arg5);

#endif
