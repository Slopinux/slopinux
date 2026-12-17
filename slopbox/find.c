/*
 * find: walk directory trees without following symlinks (Stage 4 #5).
 *
 * Children are examined relative to the directory descriptor that was read, so a
 * directory swapped for a symlink while find walks it cannot redirect the walk
 * (issue #134).
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common.h"

struct find_options {
    const char *name;
    char type;
};

static int matches_type(mode_t mode, char type)
{
    if (type == 'f')
        return S_ISREG(mode);
    if (type == 'd')
        return S_ISDIR(mode);
    if (type == 'l')
        return S_ISLNK(mode);
    return 1;
}

static int print_entry(const char *path, const struct stat *st,
                       const struct find_options *options)
{
    if ((options->name == NULL ||
         box_glob_match(options->name, box_basename(path))) &&
        matches_type(st->st_mode, options->type)) {
        if (fputs(path, stdout) == EOF || fputc('\n', stdout) == EOF) {
            box_error("write error");
            return -1;
        }
    }
    return 0;
}

static int same_inode(const struct stat *a, const struct stat *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino;
}

static int walk_directory(int fd, const char *path,
                          const struct find_options *options)
{
    DIR *dir = fdopendir(fd);
    struct dirent *entry;
    int result = 0;

    if (dir == NULL) {
        int saved = errno;

        (void)close(fd);
        errno = saved;
        box_perror(path);
        return -1;
    }
    for (;;) {
        char *child;
        struct stat st;
        struct stat opened;
        int child_fd;

        errno = 0;
        entry = readdir(dir);
        if (entry == NULL) {
            if (errno != 0) {
                box_perror(path);
                result = -1;
            }
            break;
        }
        if (box_is_dot(entry->d_name))
            continue;
        child = box_path_join(path, entry->d_name);
        if (child == NULL) {
            box_error("out of memory");
            result = -1;
            break;
        }
        if (fstatat(fd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            box_perror(child);
            result = -1;
            free(child);
            continue;
        }
        if (print_entry(child, &st, options) != 0)
            result = -1;
        if (!S_ISDIR(st.st_mode)) {
            free(child);
            continue;
        }
        child_fd = openat(fd, entry->d_name,
                          O_RDONLY | O_NOFOLLOW | O_DIRECTORY | O_CLOEXEC);
        if (child_fd < 0) {
            box_perror(child);
            result = -1;
            free(child);
            continue;
        }
        if (fstat(child_fd, &opened) != 0) {
            box_perror(child);
            (void)close(child_fd);
            result = -1;
            free(child);
            continue;
        }
        if (!S_ISDIR(opened.st_mode) || !same_inode(&st, &opened)) {
            box_error("%s: directory changed during find", child);
            (void)close(child_fd);
            result = -1;
            free(child);
            continue;
        }
        if (walk_directory(child_fd, child, options) != 0)
            result = -1;
        free(child);
    }
    if (closedir(dir) != 0) {
        box_perror(path);
        result = -1;
    }
    return result;
}

static int find_path(const char *path, const struct find_options *options)
{
    struct stat st;
    struct stat opened;
    int fd;

    if (lstat(path, &st) != 0) {
        box_perror(path);
        return -1;
    }
    if (print_entry(path, &st, options) != 0)
        return -1;
    if (!S_ISDIR(st.st_mode))
        return 0;
    /* A trailing-slash symlink operand still resolves, as GNU find does; the
     * inode check refuses a swap between lstat() and open(). */
    fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        box_perror(path);
        return -1;
    }
    if (fstat(fd, &opened) != 0) {
        box_perror(path);
        (void)close(fd);
        return -1;
    }
    if (!S_ISDIR(opened.st_mode) || !same_inode(&st, &opened)) {
        box_error("%s: directory changed during find", path);
        (void)close(fd);
        return -1;
    }
    return walk_directory(fd, path, options);
}

int cmd_find(int argc, char **argv)
{
    struct find_options options;
    int first = 1;
    int paths_end;
    int result = 0;

    (void)memset(&options, 0, sizeof options);
    while (first < argc && argv[first][0] != '-')
        first++;
    paths_end = first;
    while (first < argc) {
        if (strcmp(argv[first], "--") == 0) {
            first++;
            if (first != argc)
                return box_usage("[PATH...] [-name PATTERN] [-type f|d|l]");
            break;
        }
        if (strcmp(argv[first], "-name") == 0) {
            if (++first >= argc)
                return box_usage("[PATH...] [-name PATTERN] [-type f|d|l]");
            options.name = argv[first];
        } else if (strcmp(argv[first], "-type") == 0) {
            if (++first >= argc || argv[first][0] == '\0' ||
                argv[first][1] != '\0' ||
                (argv[first][0] != 'f' && argv[first][0] != 'd' &&
                 argv[first][0] != 'l'))
                return box_usage("[PATH...] [-name PATTERN] [-type f|d|l]");
            options.type = argv[first][0];
        } else if (strcmp(argv[first], "-print") != 0) {
            return box_usage("[PATH...] [-name PATTERN] [-type f|d|l]");
        }
        first++;
    }
    if (paths_end == 1) {
        if (find_path(".", &options) != 0)
            result = 1;
    } else {
        for (int i = 1; i < paths_end; i++) {
            if (find_path(argv[i], &options) != 0)
                result = 1;
        }
    }
    return result;
}
