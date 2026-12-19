/* The C half of tests/rust/abi.rs. Only linked into rust-test. */
#include <dirent.h>
#include <errno.h>
#include <netinet/in.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <slopcrypto.h>
#include <slopresolv.h>
#include <stddef.h>
#include <sys/auxv.h>
#include <sys/capability.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <unistd.h>

/* No initialized TLS in this fixture. Access this byte alongside libc's errno. */
static _Thread_local unsigned char tls_byte;

unsigned char *rust_tls_byte(void)
{
    return &tls_byte;
}

unsigned char rust_tls_read(void)
{
    return tls_byte;
}

int rust_errno_exchange(int next)
{
    int previous = errno;
    errno = next;
    return previous;
}

#define TYPE(t) sizeof(t), _Alignof(t)
#define FIELD(t, f) offsetof(struct t, f)

/* Access by index so a shorter table on either side cannot cause an overread. */
size_t rust_abi_value(size_t index)
{
    static const size_t values[] = {
        TYPE(char), TYPE(int), TYPE(unsigned int), TYPE(unsigned long), TYPE(void *),
        TYPE(size_t), TYPE(ssize_t), TYPE(pid_t), TYPE(off_t), TYPE(socklen_t),
        TYPE(pthread_key_t), TYPE(pthread_t), TYPE(pthread_attr_t),
        offsetof(pthread_attr_t, stack_size), offsetof(pthread_attr_t, guard_size),
        offsetof(pthread_attr_t, detach_state), offsetof(pthread_attr_t, stack_addr),
        TYPE(struct iovec), FIELD(iovec, iov_base), FIELD(iovec, iov_len),
        TYPE(stack_t), offsetof(stack_t, ss_sp), offsetof(stack_t, ss_flags), offsetof(stack_t, ss_size),
        TYPE(siginfo_t), offsetof(siginfo_t, si_signo), offsetof(siginfo_t, si_errno),
        offsetof(siginfo_t, si_code), offsetof(siginfo_t, si_addr),
        TYPE(struct addrinfo), FIELD(addrinfo, ai_flags), FIELD(addrinfo, ai_family),
        FIELD(addrinfo, ai_socktype), FIELD(addrinfo, ai_protocol), FIELD(addrinfo, ai_addrlen),
        FIELD(addrinfo, ai_addr), FIELD(addrinfo, ai_canonname), FIELD(addrinfo, ai_next),
        TYPE(struct timespec), FIELD(timespec, tv_sec), FIELD(timespec, tv_nsec),
        TYPE(struct stat), FIELD(stat, st_dev), FIELD(stat, st_ino), FIELD(stat, st_nlink),
        FIELD(stat, st_mode), FIELD(stat, st_uid), FIELD(stat, st_gid), FIELD(stat, slop_pad0),
        FIELD(stat, st_rdev), FIELD(stat, st_size), FIELD(stat, st_blksize), FIELD(stat, st_blocks),
        FIELD(stat, st_atim), FIELD(stat, st_mtim), FIELD(stat, st_ctim), FIELD(stat, slop_reserved),
        TYPE(struct dirent), FIELD(dirent, d_ino), FIELD(dirent, d_off), FIELD(dirent, d_reclen),
        FIELD(dirent, d_type), FIELD(dirent, d_name),
        TYPE(struct statfs), FIELD(statfs, f_type), FIELD(statfs, f_bsize), FIELD(statfs, f_blocks),
        FIELD(statfs, f_bfree), FIELD(statfs, f_bavail), FIELD(statfs, f_files),
        FIELD(statfs, f_ffree), FIELD(statfs, f_fsid), FIELD(statfs, f_namelen),
        FIELD(statfs, f_frsize), FIELD(statfs, f_flags), FIELD(statfs, f_spare),
        TYPE(struct winsize), FIELD(winsize, ws_row), FIELD(winsize, ws_col),
        FIELD(winsize, ws_xpixel), FIELD(winsize, ws_ypixel),
        TYPE(struct pollfd), FIELD(pollfd, fd), FIELD(pollfd, events), FIELD(pollfd, revents),
        TYPE(struct pollfd), FIELD(pollfd, fd), FIELD(pollfd, events), FIELD(pollfd, revents),
        TYPE(sigset_t), offsetof(sigset_t, bits),
        TYPE(struct sigaction), FIELD(sigaction, sa_handler), FIELD(sigaction, sa_mask),
        FIELD(sigaction, sa_flags),
        TYPE(struct rlimit), FIELD(rlimit, rlim_cur), FIELD(rlimit, rlim_max),
        TYPE(struct slop_cap_header), FIELD(slop_cap_header, version), FIELD(slop_cap_header, pid),
        TYPE(struct slop_cap_data), FIELD(slop_cap_data, effective), FIELD(slop_cap_data, permitted),
        FIELD(slop_cap_data, inheritable),
        TYPE(struct sockaddr_in), FIELD(sockaddr_in, sin_family), FIELD(sockaddr_in, sin_port),
        FIELD(sockaddr_in, sin_addr), FIELD(sockaddr_in, sin_zero),
        TYPE(struct sockaddr_in6), FIELD(sockaddr_in6, sin6_family), FIELD(sockaddr_in6, sin6_port),
        FIELD(sockaddr_in6, sin6_flowinfo), FIELD(sockaddr_in6, sin6_addr), FIELD(sockaddr_in6, sin6_scope_id),
        TYPE(struct slop_addr), FIELD(slop_addr, family), FIELD(slop_addr, bytes),
        TYPE(struct slop_resolve_config), FIELD(slop_resolve_config, hosts_path),
        FIELD(slop_resolve_config, resolv_path), FIELD(slop_resolve_config, port),
        TYPE(struct slop_resolve_result), FIELD(slop_resolve_result, count),
        FIELD(slop_resolve_result, canonical), FIELD(slop_resolve_result, error),
        TYPE(struct slop_resolve_buffer), FIELD(slop_resolve_buffer, message),
        TYPE(slop_sha256_ctx), offsetof(slop_sha256_ctx, state),
        offsetof(slop_sha256_ctx, bit_length), offsetof(slop_sha256_ctx, block),
        offsetof(slop_sha256_ctx, used),
        AT_PAGESZ, PROT_NONE, PROT_READ, PROT_WRITE, MAP_PRIVATE, MAP_ANONYMOUS,
    };

    return index < sizeof values / sizeof values[0] ? values[index] : (size_t)-1;
}
