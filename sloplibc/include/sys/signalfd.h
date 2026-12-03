#ifndef SLOP_SYS_SIGNALFD_H
#define SLOP_SYS_SIGNALFD_H

#include <signal.h>

/*
 * signalfd(2): a file descriptor that delivers blocked signals as records. This is
 * Slopinux's alternative to asynchronous signal handlers (D-018). The record layout is
 * the x86_64 Linux ABI's struct signalfd_siginfo (128 bytes); sys/signalfd.c checks it.
 */

struct signalfd_siginfo {
    unsigned int ssi_signo;
    int ssi_errno;
    int ssi_code;
    unsigned int ssi_pid;
    unsigned int ssi_uid;
    int ssi_fd;
    unsigned int ssi_tid;
    unsigned int ssi_band;
    unsigned int ssi_overrun;
    unsigned int ssi_trapno;
    int ssi_status;
    int ssi_int;
    unsigned long long ssi_ptr;
    unsigned long long ssi_utime;
    unsigned long long ssi_stime;
    unsigned long long ssi_addr;
    unsigned short ssi_addr_lsb;
    unsigned short slop_pad2;
    int ssi_syscall;
    unsigned long long ssi_call_addr;
    unsigned int ssi_arch;
    unsigned char slop_pad[28];
};

#define SFD_CLOEXEC  02000000
#define SFD_NONBLOCK 04000

/*
 * Create (fd == -1) or update a signalfd for `mask`. The signals must be blocked with
 * sigprocmask(SIG_BLOCK, ...) first, or the default action runs instead.
 */
int signalfd(int fd, const sigset_t *mask, int flags);

#endif
