#ifndef SLOP_DIRENT_H
#define SLOP_DIRENT_H

#include <sys/types.h>

/*
 * Directory reading on top of getdents64(2). The returned record is owned by the DIR
 * and is overwritten by the next readdir() call (POSIX permits this).
 */

#define DT_UNKNOWN 0
#define DT_FIFO    1
#define DT_CHR     2
#define DT_DIR     4
#define DT_BLK     6
#define DT_REG     8
#define DT_LNK     10
#define DT_SOCK    12

struct dirent {
    ino_t d_ino;
    off_t d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[256];
};

typedef struct slop_dir DIR;

DIR *opendir(const char *path);
/* Take over an open directory descriptor; closedir closes it (Stage 8 #3). */
DIR *fdopendir(int fd);
int dirfd(DIR *dir);
struct dirent *readdir(DIR *dir);
int closedir(DIR *dir);

#endif
