#ifndef SLOP_UNISTD_H
#define SLOP_UNISTD_H

#include <stddef.h>
#include <sys/types.h>

/* lseek() origins (lseek(2)). */
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/* Direct access, including traversal, requires excluding environment writers.
 * Serialize pointer replacement against all environment users. */
extern char **environ;

/*
 * Thin wrappers over the system calls of the same name. Each returns the kernel's
 * result, or -1 with errno set. None retries on EINTR; callers that need that (stdio
 * does) loop themselves.
 */
ssize_t read(int fd, void *buf, size_t count);
ssize_t write(int fd, const void *buf, size_t count);
ssize_t pread(int fd, void *buf, size_t count, off_t offset);
ssize_t pwrite(int fd, const void *buf, size_t count, off_t offset);
int close(int fd);
/*
 * Closes every descriptor from `first` to `last` inclusive (close_range(2)); with
 * CLOSE_RANGE_CLOEXEC it marks them close-on-exec instead. Returns 0, or -1 with
 * errno set (EINVAL when first > last or for an unknown flag).
 */
#define CLOSE_RANGE_UNSHARE 2U
#define CLOSE_RANGE_CLOEXEC 4U
int close_range(unsigned int first, unsigned int last, unsigned int flags);
off_t lseek(int fd, off_t offset, int whence);
int unlink(const char *path);
int unlinkat(int dirfd, const char *path, int flags);
int linkat(int oldfd, const char *oldpath, int newfd, const char *newpath, int flags);
int renameat(int oldfd, const char *oldpath, int newfd, const char *newpath);
int linkat(int oldfd, const char *oldpath, int newfd, const char *newpath, int flags);
int symlinkat(const char *target, int dirfd, const char *path);
ssize_t readlinkat(int dirfd, const char *path, char *buf, size_t size);
int rename(const char *oldpath, const char *newpath);
int link(const char *oldpath, const char *newpath);
int chown(const char *path, uid_t owner, gid_t group);
int fchown(int fd, uid_t owner, gid_t group);
int chdir(const char *path);
/* Changes the root directory (chroot(2)); needs CAP_SYS_CHROOT. */
int chroot(const char *path);
/* Sets the UTS namespace's host name; `len` at most 64 (sethostname(2)). */
int sethostname(const char *name, size_t len);
char *getcwd(char *buf, size_t size);
uid_t getuid(void);
gid_t getgid(void);
uid_t geteuid(void);
gid_t getegid(void);

/* Identity changes (Stage 6 #2b). Each returns 0, or -1 with errno set. */
/* Linux credentials are per thread here: setuid, setgid and related
 * setters do not update existing peers. Drop privileges before threading. */
int setuid(uid_t uid);
int setgid(gid_t gid);
int seteuid(uid_t uid);
int setegid(gid_t gid);
int setreuid(uid_t ruid, uid_t euid);
int setregid(gid_t rgid, gid_t egid);
int setresuid(uid_t ruid, uid_t euid, uid_t suid);
int setresgid(gid_t rgid, gid_t egid, gid_t sgid);
int getresuid(uid_t *ruid, uid_t *euid, uid_t *suid);
int getresgid(gid_t *rgid, gid_t *egid, gid_t *sgid);

/* Supplementary groups. getgroups returns the count or -1. */
int getgroups(int size, gid_t list[]);
int setgroups(size_t size, const gid_t list[]);

/* 1 if fd is a terminal, 0 otherwise with errno from the terminal query. */
int isatty(int fd);
int rmdir(const char *path);
int symlink(const char *target, const char *linkpath);
ssize_t readlink(const char *path, char *buf, size_t bufsiz);
mode_t umask(mode_t mask);
void sync(void);
int fsync(int fd);
int fdatasync(int fd);
int ftruncate(int fd, off_t length);

/* flock(2) operations. */
#define LOCK_SH 1
#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8
int flock(int fd, int operation);

/* access(2) modes: test for existence, or for read/write/execute permission. */
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4

/* Check `path` against the real user and group IDs. Returns 0, or -1 with errno set. */
int access(const char *path, int mode);

/* Process control (D-019). execve does not search PATH; use an absolute path. */
pid_t fork(void);
int execve(const char *path, char *const argv[], char *const envp[]);
/* Search PATH unless file contains '/'. ENOEXEC never invokes a shell. */
int execvp(const char *file, char *const argv[]);
int dup2(int oldfd, int newfd);
int pipe(int pipefd[2]);
int pipe2(int pipefd[2], int flags);
pid_t setsid(void);
int vhangup(void);
int setpgid(pid_t pid, pid_t pgid);
pid_t getpgrp(void);

/* Foreground process group of the terminal `fd` (tcgetpgrp(3), tcsetpgrp(3)). */
pid_t tcgetpgrp(int fd);
int tcsetpgrp(int fd, pid_t pgrp);

/* Sleep for the given seconds; returns the seconds left if a signal interrupted it. */
unsigned int sleep(unsigned int seconds);

/* Return the calling process ID, or -1 with errno set. */
pid_t getpid(void);

/* Terminate the process immediately, without flushing stdio. Never returns. */
void _exit(int status) __attribute__((noreturn));

#endif
