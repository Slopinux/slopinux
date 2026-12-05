#ifndef SLOP_SYS_STAT_H
#define SLOP_SYS_STAT_H

#include <sys/types.h>

#ifndef SLOP_TIMESPEC_DEFINED
#define SLOP_TIMESPEC_DEFINED
/* POSIX <time.h> type, also exposed by <sys/stat.h>. */
struct timespec {
    time_t tv_sec;
    long tv_nsec;
};
#endif

/*
 * The x86_64 Linux `struct stat` filled by stat(2), fstat(2) and lstat(2): 144 bytes,
 * layout fixed by the kernel ABI (stat(2), kernel x86_64 stat definition; D-006).
 * sloplibc/src/stat.c checks the size and offsets at compile time.
 */
struct stat {
    dev_t st_dev;
    ino_t st_ino;
    nlink_t st_nlink;
    mode_t st_mode;
    uid_t st_uid;
    gid_t st_gid;
    unsigned int slop_pad0;
    dev_t st_rdev;
    off_t st_size;
    blksize_t st_blksize;
    blkcnt_t st_blocks;
    struct timespec st_atim;
    struct timespec st_mtim;
    struct timespec st_ctim;
    long slop_reserved[3];
};

#define st_atime st_atim.tv_sec
#define st_mtime st_mtim.tv_sec
#define st_ctime st_ctim.tv_sec

/* File type bits of st_mode (inode(7)). */
#define S_IFMT   0170000
#define S_IFSOCK 0140000
#define S_IFLNK  0120000
#define S_IFREG  0100000
#define S_IFBLK  0060000
#define S_IFDIR  0040000
#define S_IFCHR  0020000
#define S_IFIFO  0010000

#define S_ISREG(m)  (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m)  (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m)  (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m)  (((m) & S_IFMT) == S_IFBLK)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#define S_ISLNK(m)  (((m) & S_IFMT) == S_IFLNK)
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)

/* Permission bits. */
#define S_ISUID 04000
#define S_ISGID 02000
#define S_ISVTX 01000
#define S_IRWXU 0700
#define S_IRUSR 0400
#define S_IWUSR 0200
#define S_IXUSR 0100
#define S_IRWXG 070
#define S_IRGRP 040
#define S_IWGRP 020
#define S_IXGRP 010
#define S_IRWXO 07
#define S_IROTH 04
#define S_IWOTH 02
#define S_IXOTH 01

/* Each returns 0, or -1 with errno set. lstat does not follow a final symlink. */
int stat(const char *path, struct stat *buf);
int fstat(int fd, struct stat *buf);
int lstat(const char *path, struct stat *buf);
/* Directory-relative calls (Stage 8 #2); flags may hold AT_SYMLINK_NOFOLLOW. */
int fstatat(int dirfd, const char *path, struct stat *buf, int flags);
int mkdirat(int dirfd, const char *path, mode_t mode);
int fchmod(int fd, mode_t mode);

int mkdir(const char *path, mode_t mode);
int mknod(const char *path, mode_t mode, dev_t dev);
int chmod(const char *path, mode_t mode);
int utimensat(int dirfd, const char *path, const struct timespec times[2],
              int flags);

/* utimensat(2) special tv_nsec values. */
#define UTIME_NOW  ((1L << 30) - 1L)
#define UTIME_OMIT ((1L << 30) - 2L)

/* Linux dev_t encoding (major(7), makedev(3)). */
#define SLOP_DEV_MAJOR(dev) \
    ((unsigned int)(((dev) >> 8) & 0xfffU) | (unsigned int)(((dev) >> 32) & ~0xfffU))
#define SLOP_DEV_MINOR(dev) \
    ((unsigned int)((dev) & 0xffU) | (unsigned int)(((dev) >> 12) & ~0xffU))
#define makedev(major, minor) \
    ((dev_t)((((unsigned long)(major) & 0xfffUL) << 8) | \
             ((unsigned long)(minor) & 0xffUL) | \
             (((unsigned long)(major) & ~0xfffUL) << 32) | \
             (((unsigned long)(minor) & ~0xffUL) << 12)))

#endif
