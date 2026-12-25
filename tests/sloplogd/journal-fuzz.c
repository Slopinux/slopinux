/*
 * Host-only fuzz harness for the on-disk journal record parser (Stage 6 #7/#8).
 *
 * Usage: journal-fuzz CORPUS_DIR
 *
 * Every regular file is read and fed to journal_decode, advancing by the decoded length
 * so concatenated records are exercised too. Invalid input is expected and stops that
 * file's scan; only an I/O error or an input larger than the harness bound fails.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "journal.h"

#define MAX_INPUT (JOURNAL_RECORD_MAX * 8)
#define MAX_PATH 4096

static unsigned long files;
static unsigned long records;

static int read_file(const char *path, unsigned char **data, size_t *size)
{
    struct stat st;
    unsigned char *buffer;
    size_t used = 0;
    int fd;

    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_size < 0 || (unsigned long long)st.st_size > MAX_INPUT) {
        (void)close(fd);
        errno = EINVAL;
        return -1;
    }
    buffer = malloc(st.st_size == 0 ? 1 : (size_t)st.st_size);
    if (buffer == NULL) {
        (void)close(fd);
        return -1;
    }
    while (used < (size_t)st.st_size) {
        ssize_t got = read(fd, buffer + used, (size_t)st.st_size - used);

        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0) {
            int saved = got < 0 ? errno : EIO;

            free(buffer);
            (void)close(fd);
            errno = saved;
            return -1;
        }
        used += (size_t)got;
    }
    if (close(fd) != 0) {
        int saved = errno;

        free(buffer);
        errno = saved;
        return -1;
    }
    *data = buffer;
    *size = used;
    return 0;
}

static void fuzz_buffer(const unsigned char *data, size_t size)
{
    size_t offset = 0;

    while (offset < size) {
        struct journal_record record;
        size_t used = 0;

        if (journal_decode(data + offset, size - offset, &record, &used) != 0)
            break;
        if (used == 0 || used > size - offset)
            break;
        records++;
        offset += used;
    }
}

int main(int argc, char **argv)
{
    struct dirent *entry;
    DIR *directory;

    if (argc != 2) {
        (void)fprintf(stderr, "usage: journal-fuzz CORPUS_DIR\n");
        return 2;
    }
    directory = opendir(argv[1]);
    if (directory == NULL) {
        (void)fprintf(stderr, "journal-fuzz: cannot open %s: %s\n", argv[1],
                      strerror(errno));
        return 1;
    }
    while ((entry = readdir(directory)) != NULL) {
        unsigned char *data = NULL;
        size_t size = 0;
        char path[MAX_PATH];
        int length;

        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;
        length = snprintf(path, sizeof path, "%s/%s", argv[1], entry->d_name);
        if (length < 0 || (size_t)length >= sizeof path) {
            (void)fprintf(stderr, "journal-fuzz: path too long\n");
            (void)closedir(directory);
            return 1;
        }
        if (read_file(path, &data, &size) != 0) {
            (void)fprintf(stderr, "journal-fuzz: cannot read %s: %s\n", path,
                          strerror(errno));
            (void)closedir(directory);
            return 1;
        }
        fuzz_buffer(data, size);
        free(data);
        files++;
    }
    if (closedir(directory) != 0) {
        (void)fprintf(stderr, "journal-fuzz: cannot close the corpus: %s\n",
                      strerror(errno));
        return 1;
    }
    (void)fprintf(stderr, "journal-fuzz: parsed %lu files, %lu records\n",
                  files, records);
    return 0;
}
