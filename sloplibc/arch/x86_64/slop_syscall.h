#ifndef SLOP_ARCH_X86_64_SYSCALL_H
#define SLOP_ARCH_X86_64_SYSCALL_H

/*
 * x86_64 Linux syscall numbers used by Slopinux. Defined here instead of including
 * kernel UAPI headers (D-006). Reference: the Linux x86_64 syscall table
 * (Documentation/arch/x86/x86_64 entry documentation and arch/x86/entry/syscalls).
 *
 * Raw convention: the value in %rax is the syscall number, arguments go in
 * %rdi %rsi %rdx %r10 %r8 %r9, %rcx and %r11 are clobbered, and the result is
 * a non-negative value or a negative errno in -4095..-1.
 */

#define SLOP_SYS_read       0L
#define SLOP_SYS_write      1L
#define SLOP_SYS_open       2L
#define SLOP_SYS_close      3L
#define SLOP_SYS_stat       4L
#define SLOP_SYS_fstat      5L
#define SLOP_SYS_lstat      6L
#define SLOP_SYS_lseek      8L
#define SLOP_SYS_brk        12L
#define SLOP_SYS_rt_sigaction   13L
#define SLOP_SYS_rt_sigprocmask 14L
#define SLOP_SYS_nanosleep  35L
#define SLOP_SYS_getpid     39L
#define SLOP_SYS_unlink     87L
#define SLOP_SYS_reboot     169L
#define SLOP_SYS_gettid     186L
#define SLOP_SYS_exit_group 231L
#define SLOP_SYS_clock_gettime 228L
#define SLOP_SYS_tgkill     234L

/* The kernel returns results in -4095..-1 on error (ARCHITECTURE.md §5). */
#define SLOP_SYSCALL_ERR_MAX 4095L

static inline int slop_syscall_failed(long result)
{
    return result < 0 && result >= -SLOP_SYSCALL_ERR_MAX;
}

/* System-call entry point implemented in arch/x86_64/syscall.S. */
long slop_syscall6(long number, long a1, long a2, long a3, long a4, long a5, long a6);

static inline long slop_syscall0(long number)
{
    return slop_syscall6(number, 0, 0, 0, 0, 0, 0);
}

static inline long slop_syscall1(long number, long a1)
{
    return slop_syscall6(number, a1, 0, 0, 0, 0, 0);
}

static inline long slop_syscall2(long number, long a1, long a2)
{
    return slop_syscall6(number, a1, a2, 0, 0, 0, 0);
}

static inline long slop_syscall3(long number, long a1, long a2, long a3)
{
    return slop_syscall6(number, a1, a2, a3, 0, 0, 0);
}

static inline long slop_syscall4(long number, long a1, long a2, long a3, long a4)
{
    return slop_syscall6(number, a1, a2, a3, a4, 0, 0);
}

#endif
