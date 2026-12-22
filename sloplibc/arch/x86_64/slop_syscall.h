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
#define SLOP_SYS_poll       7L
#define SLOP_SYS_lseek      8L
#define SLOP_SYS_mmap       9L
#define SLOP_SYS_mprotect   10L
#define SLOP_SYS_munmap     11L
#define SLOP_SYS_brk        12L
#define SLOP_SYS_rt_sigaction   13L
#define SLOP_SYS_rt_sigprocmask 14L
#define SLOP_SYS_rt_sigreturn 15
#define SLOP_SYS_sigaltstack 131L
#define SLOP_SYS_rt_sigpending  127L
#define SLOP_SYS_ioctl      16L
#define SLOP_SYS_pread64    17L
#define SLOP_SYS_pwrite64   18L
#define SLOP_SYS_readv      19L
#define SLOP_SYS_writev     20L
#define SLOP_SYS_preadv     295L
#define SLOP_SYS_pwritev    296L
#define SLOP_SYS_access     21L
#define SLOP_SYS_sched_yield 24L
#define SLOP_SYS_dup2       33L
#define SLOP_SYS_nanosleep  35L
#define SLOP_SYS_getpid     39L
#define SLOP_SYS_socket     41L
#define SLOP_SYS_connect    42L
#define SLOP_SYS_accept     43L
#define SLOP_SYS_sendto     44L
#define SLOP_SYS_recvfrom   45L
#define SLOP_SYS_sendmsg    46L
#define SLOP_SYS_recvmsg    47L
#define SLOP_SYS_shutdown   48L
#define SLOP_SYS_bind       49L
#define SLOP_SYS_listen     50L
#define SLOP_SYS_getsockname 51L
#define SLOP_SYS_getpeername 52L
#define SLOP_SYS_socketpair 53L
#define SLOP_SYS_setsockopt 54L
#define SLOP_SYS_getsockopt 55L
#define SLOP_SYS_fork       57L
#define SLOP_SYS_clone      56
#define SLOP_SYS_execve     59L
#define SLOP_SYS_exit       60
#define SLOP_SYS_wait4      61L
#define SLOP_SYS_kill       62L
#define SLOP_SYS_uname      63L
#define SLOP_SYS_getrlimit  97L
#define SLOP_SYS_fcntl      72L
#define SLOP_SYS_flock      73L
#define SLOP_SYS_fsync      74L
#define SLOP_SYS_fdatasync  75L
#define SLOP_SYS_ftruncate  77L
#define SLOP_SYS_getcwd     79L
#define SLOP_SYS_chdir      80L
#define SLOP_SYS_rename     82L
#define SLOP_SYS_mkdir      83L
#define SLOP_SYS_rmdir      84L
#define SLOP_SYS_link       86L
#define SLOP_SYS_unlink     87L
#define SLOP_SYS_symlink    88L
#define SLOP_SYS_readlink   89L
#define SLOP_SYS_chmod      90L
#define SLOP_SYS_fchmod     91L
#define SLOP_SYS_fchown     93L
#define SLOP_SYS_umask      95L
#define SLOP_SYS_chown      92L
#define SLOP_SYS_times      100L
#define SLOP_SYS_getuid     102L
#define SLOP_SYS_syslog     103L
#define SLOP_SYS_getgid     104L
#define SLOP_SYS_setuid     105L
#define SLOP_SYS_setgid     106L
#define SLOP_SYS_geteuid    107L
#define SLOP_SYS_getegid    108L
#define SLOP_SYS_setpgid    109L
#define SLOP_SYS_setreuid   113L
#define SLOP_SYS_setregid   114L
#define SLOP_SYS_getgroups  115L
#define SLOP_SYS_setgroups  116L
#define SLOP_SYS_setresuid  117L
#define SLOP_SYS_getresuid  118L
#define SLOP_SYS_setresgid  119L
#define SLOP_SYS_getresgid  120L
#define SLOP_SYS_getpgrp    111L
#define SLOP_SYS_capget     125L
#define SLOP_SYS_capset     126L
#define SLOP_SYS_setsid     112L
#define SLOP_SYS_mknod      133L
#define SLOP_SYS_statfs     137L
#define SLOP_SYS_fstatfs    138L
#define SLOP_SYS_vhangup    153L
#define SLOP_SYS_sync       162L
#define SLOP_SYS_pivot_root 155L
#define SLOP_SYS_setrlimit  160L
#define SLOP_SYS_prctl      157L
#define SLOP_SYS_arch_prctl 158L
#define SLOP_SYS_chroot     161L
#define SLOP_SYS_mount      165L
#define SLOP_SYS_umount2    166L
#define SLOP_SYS_reboot     169L
#define SLOP_SYS_sethostname 170L
#define SLOP_SYS_gettid     186L
#define SLOP_SYS_fgetxattr  193L
#define SLOP_SYS_futex      202L
#define SLOP_SYS_getdents64 217L
#define SLOP_SYS_set_tid_address 218L
#define SLOP_SYS_clock_gettime 228L
#define SLOP_SYS_exit_group 231L
#define SLOP_SYS_tgkill     234L
#define SLOP_SYS_openat       257L
#define SLOP_SYS_mkdirat      258L
#define SLOP_SYS_newfstatat   262L
#define SLOP_SYS_unlinkat     263L
#define SLOP_SYS_renameat     264L
#define SLOP_SYS_linkat       265L
#define SLOP_SYS_symlinkat    266L
#define SLOP_SYS_readlinkat   267L
#define SLOP_SYS_unshare    272L
#define SLOP_SYS_accept4    288L
#define SLOP_SYS_signalfd4  289L
#define SLOP_SYS_utimensat  280L
#define SLOP_SYS_pipe2      293L
#define SLOP_SYS_finit_module 313L
#define SLOP_SYS_getrandom  318L
#define SLOP_SYS_memfd_create 319L
#define SLOP_SYS_close_range 436L

/* The kernel returns results in -4095..-1 on error (ARCHITECTURE.md §5). */
#define SLOP_SYSCALL_ERR_MAX 4095L

#ifndef __ASSEMBLER__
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

static inline long slop_syscall5(long number, long a1, long a2, long a3, long a4,
                                 long a5)
{
    return slop_syscall6(number, a1, a2, a3, a4, a5, 0);
}
#endif

#endif
