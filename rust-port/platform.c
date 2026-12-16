/* Only linked into the opt-in Rust port. Keep C ABI layouts in C. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#include "slop_syscall.h"
#include "../sloplibc/src/startup.h"

/* Cranelift emits TLSGD references. Even after relaxing them, GNU ld
 * retains a reference to this ABI entry in the unstripped symbol table.
 * The static x86_64 image has just module 1, immediately below the TP. */
void *__tls_get_addr(const size_t index[2])
{
    const struct slop_phdr *headers = (const struct slop_phdr *)getauxval(AT_PHDR);
    size_t count = getauxval(AT_PHNUM);
    if (index[0] != 1 || !headers || count > UINT16_MAX ||
        getauxval(AT_PHENT) != sizeof(*headers))
        abort();
    for (size_t i = 0; i < count; i++) {
        if (headers[i].type != 7) /* PT_TLS, validated by slop_tls_prepare */
            continue;
        size_t size = headers[i].memsz;
        size_t align = headers[i].align ? headers[i].align : 1;
        if (index[1] >= size || size > SIZE_MAX - (align - 1))
            abort();
        size_t span = (size + align - 1) & ~(align - 1);
        return (void *)((uintptr_t)__builtin_thread_pointer() - span + index[1]);
    }
    abort();
}

#ifndef SO_KEEPALIVE
#define SO_KEEPALIVE 9
#endif
#ifndef SO_LINGER
#define SO_LINGER 13
#endif
#ifndef TCP_NODELAY
#define TCP_NODELAY 1
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 02000000
#endif

struct slop_std_stat {
    unsigned long long dev, ino, nlink, rdev, size, blocks, blksize;
    unsigned int mode, uid, gid;
    long long atime_sec, atime_nsec, mtime_sec, mtime_nsec, ctime_sec, ctime_nsec;
};

struct slop_std_addr {
    int family;
    unsigned short port;
    unsigned int scope_id;
    unsigned char bytes[16];
};

struct slop_std_addr_array {
    size_t count;
    struct slop_std_addr addrs[64];
};

static void copy_stat(struct slop_std_stat *out, const struct stat *st)
{
    out->dev = st->st_dev;
    out->ino = st->st_ino;
    out->nlink = st->st_nlink;
    out->rdev = st->st_rdev;
    out->size = (unsigned long long)st->st_size;
    out->blocks = st->st_blocks;
    out->blksize = st->st_blksize;
    out->mode = st->st_mode;
    out->uid = st->st_uid;
    out->gid = st->st_gid;
    out->atime_sec = st->st_atim.tv_sec;
    out->atime_nsec = st->st_atim.tv_nsec;
    out->mtime_sec = st->st_mtim.tv_sec;
    out->mtime_nsec = st->st_mtim.tv_nsec;
    out->ctime_sec = st->st_ctim.tv_sec;
    out->ctime_nsec = st->st_ctim.tv_nsec;
}

int slop_std_stat_path(const char *path, int follow, struct slop_std_stat *out)
{
    struct stat st;
    if ((follow ? stat(path, &st) : lstat(path, &st)) != 0)
        return -1;
    copy_stat(out, &st);
    return 0;
}

int slop_std_stat_fd(int fd, struct slop_std_stat *out)
{
    struct stat st;
    if (fstat(fd, &st) != 0)
        return -1;
    copy_stat(out, &st);
    return 0;
}

int slop_std_open_opts(const char *path, int read, int write, int append,
                       int truncate, int create, int create_new)
{
    int flags = O_CLOEXEC;
    if (append)
        write = 1;
    if ((!read && !write) || (append && truncate && !create_new)) {
        errno = EINVAL;
        return -1;
    }
    if ((truncate || create || create_new) && !write) {
        errno = EINVAL;
        return -1;
    }
    if (create_new) {
        flags |= O_CREAT | O_EXCL;
    } else if (create) {
        flags |= O_CREAT;
    }
    if (truncate)
        flags |= O_TRUNC;
    if (append)
        flags |= O_APPEND;
    if (read && write)
        flags |= O_RDWR;
    else if (write)
        flags |= O_WRONLY;
    else
        flags |= O_RDONLY;
    return open(path, flags, 0666);
}

int slop_std_open_null(void)
{
    return open("/dev/null", O_RDWR | O_CLOEXEC, 0);
}

int slop_std_dup(int fd)
{
    return fcntl(fd, F_DUPFD_CLOEXEC, 3);
}

void *slop_std_opendir(const char *path)
{
    return opendir(path);
}

int slop_std_next_dirent(void *handle, char *name, size_t cap, unsigned char *type,
                         unsigned long long *ino)
{
    struct dirent *entry;
    do {
        errno = 0;
        entry = readdir((DIR *)handle);
        if (entry == NULL)
            return errno == 0 ? 0 : -1;
    } while (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."));
    size_t n = strlen(entry->d_name);
    if (n + 1 > cap) {
        errno = ERANGE;
        return -1;
    }
    memcpy(name, entry->d_name, n + 1);
    *type = entry->d_type;
    *ino = entry->d_ino;
    return 1;
}

void slop_std_closedir(void *handle)
{
    (void)closedir((DIR *)handle);
}

int slop_std_realpath(const char *path, char *out, size_t size)
{
    if (size < 4096) {
        errno = ERANGE;
        return -1;
    }
    return realpath(path, out) == NULL ? -1 : 0;
}

int slop_std_chmod(const char *path, unsigned int mode, int follow)
{
    if (!follow) {
        errno = EOPNOTSUPP;
        return -1;
    }
    return chmod(path, mode);
}

int slop_std_set_times_path(const char *path, int follow, int set_atime,
                            long long atime_sec, long long atime_nsec,
                            int set_mtime, long long mtime_sec, long long mtime_nsec)
{
    struct timespec times[2];
    if (set_atime) {
        times[0].tv_sec = atime_sec;
        times[0].tv_nsec = atime_nsec;
    } else {
        times[0].tv_sec = 0;
        times[0].tv_nsec = UTIME_OMIT;
    }
    if (set_mtime) {
        times[1].tv_sec = mtime_sec;
        times[1].tv_nsec = mtime_nsec;
    } else {
        times[1].tv_sec = 0;
        times[1].tv_nsec = UTIME_OMIT;
    }
    return utimensat(AT_FDCWD, path, times, follow ? 0 : AT_SYMLINK_NOFOLLOW);
}

int slop_std_set_times_fd(int fd, int set_atime, long long atime_sec, long long atime_nsec,
                          int set_mtime, long long mtime_sec, long long mtime_nsec)
{
    struct timespec times[2];
    if (set_atime) {
        times[0].tv_sec = atime_sec;
        times[0].tv_nsec = atime_nsec;
    } else {
        times[0].tv_sec = 0;
        times[0].tv_nsec = UTIME_OMIT;
    }
    if (set_mtime) {
        times[1].tv_sec = mtime_sec;
        times[1].tv_nsec = mtime_nsec;
    } else {
        times[1].tv_sec = 0;
        times[1].tv_nsec = UTIME_OMIT;
    }
    return utimensat(fd, NULL, times, 0);
}

int slop_std_clock_gettime(int clock_id, long long *sec, long long *nsec)
{
    struct timespec ts;
    if (clock_gettime(clock_id, &ts) != 0)
        return -1;
    *sec = ts.tv_sec;
    *nsec = ts.tv_nsec;
    return 0;
}

int slop_std_sigpipe(int ignore)
{
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = ignore ? SIG_IGN : SIG_DFL;
    return sigaction(SIGPIPE, &action, NULL);
}

int slop_std_init(void)
{
    /* These descriptors belong to the process for its entire lifetime. */
    static int reserved[3];
    for (int fd = 0; fd < 3; fd++) {
        if (fcntl(fd, F_GETFD, 0) >= 0)
            continue;
        if (errno != EBADF)
            return -1;
        reserved[fd] = open("/dev/null", O_RDWR);
        if (reserved[fd] != fd)
            return -1;
    }
    return slop_std_sigpipe(1);
}

void slop_std_exit(int code) __attribute__((noreturn));
void slop_std_exit(int code)
{
    exit(code);
}

int slop_std_env_copy(int index, char *buf, size_t cap)
{
    char *const *env = environ;
    if (env == NULL || index < 0)
        return -1;
    for (int i = 0; env[i] != NULL; i++) {
        if (i == index) {
            size_t len = strlen(env[i]);
            if (buf != NULL && cap > 0) {
                size_t copy = len < cap - 1 ? len : cap - 1;
                memcpy(buf, env[i], copy);
                buf[copy] = 0;
            }
            return (int)len;
        }
    }
    return -1;
}

/* Search PATH from envp (or environ), never invoking a shell. Returns 0 on
 * exec success, otherwise an errno value. Does not allocate. */
int slop_std_execve_env(const char *file, char *const argv[], char *const envp[])
{
    char *const *env = envp != NULL ? envp : environ;
    size_t flen;
    if (file == NULL || file[0] == 0)
        return ENOENT;
    flen = strlen(file);
    if (strchr(file, '/') != NULL) {
        execve(file, argv, env);
        return errno;
    }
    char candidate[4096];
    if (flen > sizeof candidate - 2)
        return ENAMETOOLONG;
    const char *path = NULL;
    if (envp != NULL) {
        for (char *const *e = envp; *e != NULL; e++) {
            if (strncmp(*e, "PATH=", 5) == 0) {
                path = *e + 5;
                break;
            }
        }
    } else {
        path = getenv("PATH");
    }
    if (path == NULL)
        path = "/bin:/usr/bin";
    int last = ENOENT;
    for (;;) {
        const char *end = strchr(path, ':');
        size_t len = end ? (size_t)(end - path) : strlen(path);
        if (len <= sizeof candidate - 2 - flen) {
            if (len != 0) {
                memcpy(candidate, path, len);
                candidate[len] = '/';
                memcpy(candidate + len + 1, file, flen + 1);
            } else {
                memcpy(candidate, file, flen + 1);
            }
            execve(candidate, argv, env);
            if (errno == EACCES)
                last = EACCES;
            else if (errno != ENOENT && errno != ENOTDIR)
                return errno;
        } else {
            last = ENAMETOOLONG;
        }
        if (end == NULL)
            return last;
        path = end + 1;
    }
}

/* ---- sockets ---- */

int slop_std_socket(int domain, int type, int protocol)
{
    return socket(domain, type | SOCK_CLOEXEC, protocol);
}

int slop_std_bind_addr(int fd, const struct slop_std_addr *a)
{
    if (a->family == AF_INET) {
        struct sockaddr_in sin;
        memset(&sin, 0, sizeof sin);
        sin.sin_family = AF_INET;
        sin.sin_port = htons(a->port);
        memcpy(&sin.sin_addr, a->bytes, 4);
        return bind(fd, (const struct sockaddr *)&sin, sizeof sin);
    }
    if (a->family == AF_INET6) {
        struct sockaddr_in6 sin6;
        memset(&sin6, 0, sizeof sin6);
        sin6.sin6_family = AF_INET6;
        sin6.sin6_port = htons(a->port);
        sin6.sin6_scope_id = a->scope_id;
        memcpy(&sin6.sin6_addr, a->bytes, 16);
        return bind(fd, (const struct sockaddr *)&sin6, sizeof sin6);
    }
    errno = EAFNOSUPPORT;
    return -1;
}

int slop_std_connect_addr(int fd, const struct slop_std_addr *a)
{
    if (a->family == AF_INET) {
        struct sockaddr_in sin;
        memset(&sin, 0, sizeof sin);
        sin.sin_family = AF_INET;
        sin.sin_port = htons(a->port);
        memcpy(&sin.sin_addr, a->bytes, 4);
        return connect(fd, (const struct sockaddr *)&sin, sizeof sin);
    }
    if (a->family == AF_INET6) {
        struct sockaddr_in6 sin6;
        memset(&sin6, 0, sizeof sin6);
        sin6.sin6_family = AF_INET6;
        sin6.sin6_port = htons(a->port);
        sin6.sin6_scope_id = a->scope_id;
        memcpy(&sin6.sin6_addr, a->bytes, 16);
        return connect(fd, (const struct sockaddr *)&sin6, sizeof sin6);
    }
    errno = EAFNOSUPPORT;
    return -1;
}

int slop_std_connect_timeout_addr(int fd, const struct slop_std_addr *a, int timeout_ms)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;
    int rc = slop_std_connect_addr(fd, a);
    if (rc == 0) {
        if (fcntl(fd, F_SETFL, flags) < 0)
            return -1;
        return 0;
    }
    if (errno != EINPROGRESS) {
        int saved = errno;
        (void)fcntl(fd, F_SETFL, flags);
        errno = saved;
        return -1;
    }
    struct pollfd pfd = {fd, POLLOUT, 0};
    int ready = -1;
    struct timespec start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &start) == 0) {
        int remaining = timeout_ms;
        while ((ready = poll(&pfd, 1, remaining)) < 0 && errno == EINTR) {
            if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
                break;
            long elapsed = (now.tv_sec - start.tv_sec) * 1000000000L + now.tv_nsec - start.tv_nsec;
            if (elapsed / 1000000 >= timeout_ms) {
                ready = 0;
                break;
            }
            remaining = timeout_ms - (int)(elapsed / 1000000);
        }
    }
    if (ready == 0) {
        (void)fcntl(fd, F_SETFL, flags);
        errno = ETIMEDOUT;
        return -1;
    }
    if (ready < 0) {
        int saved = errno;
        (void)fcntl(fd, F_SETFL, flags);
        errno = saved;
        return -1;
    }
    int error = 0;
    socklen_t len = sizeof error;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) != 0)
        error = errno;
    if (fcntl(fd, F_SETFL, flags) < 0 && error == 0)
        error = errno;
    if (error != 0) {
        errno = error;
        return -1;
    }
    return 0;
}

static void fill_addr(struct slop_std_addr *out, const struct sockaddr *sa, socklen_t len)
{
    memset(out, 0, sizeof *out);
    if (sa->sa_family == AF_INET && len >= (socklen_t)sizeof(struct sockaddr_in)) {
        const struct sockaddr_in *sin = (const struct sockaddr_in *)sa;
        out->family = AF_INET;
        out->port = ntohs(sin->sin_port);
        memcpy(out->bytes, &sin->sin_addr, 4);
    } else if (sa->sa_family == AF_INET6 && len >= (socklen_t)sizeof(struct sockaddr_in6)) {
        const struct sockaddr_in6 *sin6 = (const struct sockaddr_in6 *)sa;
        out->family = AF_INET6;
        out->port = ntohs(sin6->sin6_port);
        out->scope_id = sin6->sin6_scope_id;
        memcpy(out->bytes, &sin6->sin6_addr, 16);
    }
}

int slop_std_accept(int fd, struct slop_std_addr *peer)
{
    struct sockaddr_storage storage;
    socklen_t len = sizeof storage;
    int accepted = accept4(fd, (struct sockaddr *)&storage, &len, SOCK_CLOEXEC);
    if (accepted < 0)
        return -1;
    if (peer != NULL)
        fill_addr(peer, (const struct sockaddr *)&storage, len);
    return accepted;
}

int slop_std_get_addr(int fd, int peer, struct slop_std_addr *out)
{
    struct sockaddr_storage storage;
    socklen_t len = sizeof storage;
    int rc = peer ? getpeername(fd, (struct sockaddr *)&storage, &len)
                  : getsockname(fd, (struct sockaddr *)&storage, &len);
    if (rc != 0)
        return -1;
    fill_addr(out, (const struct sockaddr *)&storage, len);
    return 0;
}

ssize_t slop_std_sendto_addr(int fd, const void *buf, size_t len, int flags,
                             const struct slop_std_addr *a)
{
    if (a == NULL)
        return send(fd, buf, len, flags);
    if (a->family == AF_INET) {
        struct sockaddr_in sin;
        memset(&sin, 0, sizeof sin);
        sin.sin_family = AF_INET;
        sin.sin_port = htons(a->port);
        memcpy(&sin.sin_addr, a->bytes, 4);
        return sendto(fd, buf, len, flags, (const struct sockaddr *)&sin, sizeof sin);
    }
    if (a->family == AF_INET6) {
        struct sockaddr_in6 sin6;
        memset(&sin6, 0, sizeof sin6);
        sin6.sin6_family = AF_INET6;
        sin6.sin6_port = htons(a->port);
        sin6.sin6_scope_id = a->scope_id;
        memcpy(&sin6.sin6_addr, a->bytes, 16);
        return sendto(fd, buf, len, flags, (const struct sockaddr *)&sin6, sizeof sin6);
    }
    errno = EAFNOSUPPORT;
    return -1;
}

ssize_t slop_std_recvfrom_addr(int fd, void *buf, size_t len, int flags,
                               struct slop_std_addr *a)
{
    if (a == NULL)
        return recv(fd, buf, len, flags);
    struct sockaddr_storage storage;
    socklen_t alen = sizeof storage;
    ssize_t rc = recvfrom(fd, buf, len, flags, (struct sockaddr *)&storage, &alen);
    if (rc >= 0)
        fill_addr(a, (const struct sockaddr *)&storage, alen);
    return rc;
}

int slop_std_lookup_host(const char *host, unsigned short port, int socktype,
                         int protocol, struct slop_std_addr_array *out, int *gai_error)
{
    char service[6];
    unsigned int p = port;
    int pos = 0;
    char digits[6];
    do {
        digits[pos++] = (char)('0' + p % 10);
        p /= 10;
    } while (p != 0);
    for (int i = 0; i < pos; i++)
        service[i] = digits[pos - 1 - i];
    service[pos] = 0;
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = socktype;
    hints.ai_protocol = protocol;
    int rc = getaddrinfo(host, service, &hints, &res);
    if (gai_error != NULL)
        *gai_error = rc;
    if (rc != 0)
        return -1;
    out->count = 0;
    for (struct addrinfo *ai = res; ai != NULL && out->count < 64; ai = ai->ai_next) {
        if (ai->ai_addr == NULL)
            continue;
        struct slop_std_addr *slot = &out->addrs[out->count];
        fill_addr(slot, ai->ai_addr, ai->ai_addrlen);
        if (slot->family == AF_INET || slot->family == AF_INET6)
            out->count++;
    }
    freeaddrinfo(res);
    return 0;
}

int slop_std_set_nonblocking(int fd, int on)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    if (on)
        flags |= O_NONBLOCK;
    else
        flags &= ~O_NONBLOCK;
    return fcntl(fd, F_SETFL, flags);
}

int slop_std_setsockopt_int(int fd, int level, int optname, int val)
{
    return setsockopt(fd, level, optname, &val, sizeof val);
}

int slop_std_getsockopt_int(int fd, int level, int optname, int *out)
{
    socklen_t len = sizeof *out;
    return getsockopt(fd, level, optname, out, &len);
}

int slop_std_set_timeout(int fd, int send, int sec, int nsec)
{
    struct { long tv_sec; long tv_usec; } tv;
    tv.tv_sec = sec;
    tv.tv_usec = (nsec + 999) / 1000;
    if (tv.tv_usec == 1000000) {
        tv.tv_sec++;
        tv.tv_usec = 0;
    }
    return setsockopt(fd, SOL_SOCKET, send ? SO_SNDTIMEO : SO_RCVTIMEO, &tv, sizeof tv);
}

int slop_std_get_timeout(int fd, int send, long long *sec, long long *nsec)
{
    struct { long tv_sec; long tv_usec; } tv;
    socklen_t len = sizeof tv;
    if (getsockopt(fd, SOL_SOCKET, send ? SO_SNDTIMEO : SO_RCVTIMEO, &tv, &len) != 0)
        return -1;
    *sec = tv.tv_sec;
    *nsec = (long long)tv.tv_usec * 1000;
    return 0;
}

int slop_std_set_linger(int fd, int on, int sec)
{
    struct { int l_onoff; int l_linger; } value;
    value.l_onoff = on;
    value.l_linger = sec;
    return setsockopt(fd, SOL_SOCKET, SO_LINGER, &value, sizeof value);
}

int slop_std_get_linger(int fd, int *on, int *sec)
{
    struct { int l_onoff; int l_linger; } value;
    socklen_t len = sizeof value;
    if (getsockopt(fd, SOL_SOCKET, SO_LINGER, &value, &len) != 0)
        return -1;
    *on = value.l_onoff;
    *sec = value.l_linger;
    return 0;
}

/* ---- pthread / synchronization ---- */

int slop_std_spawn(pthread_t *id, size_t stack, void *(*run)(void *), void *data)
{
    pthread_attr_t attr;
    int rc = pthread_attr_init(&attr);
    if (rc)
        return rc;
    rc = pthread_attr_setstacksize(&attr, stack < PTHREAD_STACK_MIN ? PTHREAD_STACK_MIN : stack);
    if (!rc)
        rc = pthread_create(id, &attr, run, data);
    /* A successful create has already transferred ownership to the child. */
    if (pthread_attr_destroy(&attr) != 0)
        __builtin_trap();
    return rc;
}

long slop_std_futex(unsigned *word, int op, unsigned val, const struct timespec *timeout)
{
    return slop_syscall4(SLOP_SYS_futex, (long)word, op | 128, val, (long)timeout);
}

long slop_std_tid(void)
{
    return slop_syscall0(SLOP_SYS_gettid);
}

int slop_std_yield(void)
{
    return (int)slop_syscall0(SLOP_SYS_sched_yield);
}

int slop_std_name(const char *name)
{
    return prctl(15 /* PR_SET_NAME */, (unsigned long)name, 0, 0, 0);
}
