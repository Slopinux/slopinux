/*
 * slopas: the Slopinux assembler (Stage 8 #14g, D-142, docs/slopcc/README.md §11).
 *
 *   slopas [--64] -o out.o file.s
 *
 * --64  accepted and ignored: slopas only writes x86-64 objects (GCC's driver passes it)
 * -o    the object file to write (required)
 *
 * The input is one file of GNU `as` AT&T syntax, already preprocessed; standard input
 * is not read. Exit status: 0 success, 1 errors in the input or in reading or writing
 * (diagnostics on standard error; the output file is not touched unless writing
 * starts, see write_output), 2 usage errors.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "as.h"

#define USAGE "usage: slopas [--64] -o out.o file.s\n"

static int usage(const char *why, const char *what)
{
    if (what != NULL)
        (void)fprintf(stderr, "slopas: %s: %s\n", why, what);
    else
        (void)fprintf(stderr, "slopas: %s\n", why);
    (void)fputs(USAGE, stderr);
    return 2;
}

static int write_all(int fd, const unsigned char *data, size_t len)
{
    while (len != 0) {
        ssize_t n = write(fd, data, len);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        data += n;
        len -= (size_t)n;
    }
    return 0;
}

/* Reads a regular file of at most AS_MAX_INPUT bytes into the arena. */
static char *read_input(struct as *as, const char *path, size_t *len)
{
    struct stat st;
    size_t size, got = 0;
    char *data;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);

    if (fd < 0) {
        (void)fprintf(stderr, "slopas: cannot open %s: %s\n", path, strerror(errno));
        return NULL;
    }
    if (fstat(fd, &st) != 0) {
        (void)fprintf(stderr, "slopas: cannot read %s: %s\n", path, strerror(errno));
        (void)close(fd);
        return NULL;
    }
    if (!S_ISREG(st.st_mode)) {
        (void)fprintf(stderr, "slopas: %s: not a regular file\n", path);
        (void)close(fd);
        return NULL;
    }
    if (st.st_size < 0 || (unsigned long long)st.st_size > AS_MAX_INPUT) {
        (void)fprintf(stderr, "slopas: %s: larger than %u bytes\n", path, AS_MAX_INPUT);
        (void)close(fd);
        return NULL;
    }
    size = (size_t)st.st_size;
    data = as_alloc(as, size + 1u);
    if (data == NULL) {
        (void)close(fd);
        return NULL;
    }
    /* Read one byte more than fstat promised, so that a file that grew is noticed. */
    for (;;) {
        ssize_t n = read(fd, data + got, size + 1u - got);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            (void)fprintf(stderr, "slopas: cannot read %s: %s\n", path, strerror(errno));
            (void)close(fd);
            return NULL;
        }
        if (n == 0)
            break;
        got += (size_t)n;
        if (got > size) {
            (void)fprintf(stderr, "slopas: %s: changed while being read\n", path);
            (void)close(fd);
            return NULL;
        }
    }
    if (close(fd) != 0) {
        (void)fprintf(stderr, "slopas: cannot read %s: %s\n", path, strerror(errno));
        return NULL;
    }
    *len = got;
    return data;
}

/* -o naming the input file (by name, hard link or symbolic link): refused before
 * anything is written. */
static int same_file(const char *input, const char *output)
{
    struct stat in, out;

    if (stat(input, &in) != 0 || stat(output, &out) != 0)
        return 0;
    if (in.st_dev != out.st_dev || in.st_ino != out.st_ino)
        return 0;
    (void)fprintf(stderr, "slopas: cannot write %s: it is the input %s\n", output, input);
    return 1;
}

/*
 * Writes the object (README §11). A new file is created with mode 0666 less the umask;
 * an existing one is written only if it is a regular file, and keeps its mode. When
 * writing fails, the file is removed only if this run created it: slopas never removes
 * a file it did not create.
 */
static int write_output(const char *path, const unsigned char *data, size_t len)
{
    int created = 1, fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOCTTY, 0666);
    struct stat st;
    const char *what = NULL;

    if (fd < 0 && errno == EEXIST) {
        created = 0;
        /* a FIFO or device is refused before it is opened (a directory fails to open) */
        if (stat(path, &st) == 0 && !S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) {
            (void)fprintf(stderr, "slopas: cannot write %s: not a regular file\n", path);
            return -1;
        }
        fd = open(path, O_WRONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
        if (fd >= 0 && fstat(fd, &st) != 0) {
            what = strerror(errno);
        } else if (fd >= 0 && !S_ISREG(st.st_mode)) {
            what = "not a regular file";
        } else if (fd >= 0 && ftruncate(fd, 0) != 0) {
            what = strerror(errno);
        }
        if (what != NULL) {
            (void)fprintf(stderr, "slopas: cannot write %s: %s\n", path, what);
            (void)close(fd);
            return -1;
        }
    }
    if (fd < 0) {
        (void)fprintf(stderr, "slopas: cannot %s %s: %s\n", created ? "create" : "write", path,
                      strerror(errno));
        return -1;
    }
    if (write_all(fd, data, len) < 0)
        what = strerror(errno);
    if (close(fd) != 0 && what == NULL)
        what = strerror(errno);
    if (what == NULL)
        return 0;
    if (!created) {
        (void)fprintf(stderr, "slopas: cannot write %s: %s (the partly written file is left)\n",
                      path, what);
    } else {
        (void)fprintf(stderr, "slopas: cannot write %s: %s\n", path, what);
        if (unlink(path) != 0)
            (void)fprintf(stderr, "slopas: cannot remove the partly written %s: %s\n", path,
                          strerror(errno));
    }
    return -1;
}

int main(int argc, char **argv)
{
    const char *output = NULL, *input = NULL;
    struct as as;
    char *text;
    size_t len = 0, outlen = 0;
    unsigned char *obj = NULL;
    int i, rc = 1;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--64") == 0)
            continue;
        if (strcmp(a, "-o") == 0) {
            if (i + 1 >= argc)
                return usage("option requires an argument", "-o");
            if (output != NULL)
                return usage("more than one output file", argv[i + 1]);
            output = argv[++i];
            if (output[0] == '\0')
                return usage("empty output file name", NULL);
            continue;
        }
        if (a[0] == '-' && a[1] != '\0')
            return usage("unknown option", a);
        if (strcmp(a, "-") == 0)
            return usage("standard input is not read; name a file", NULL);
        if (input != NULL)
            return usage("more than one input file", a);
        if (a[0] == '\0')
            return usage("empty input file name", NULL);
        input = a;
    }
    if (input == NULL)
        return usage("no input file", NULL);
    if (output == NULL)
        return usage("no output file (-o)", NULL);

    if (same_file(input, output))
        return 1;
    as_init(&as);
    text = read_input(&as, input, &len);
    if (text != NULL && as_assemble(&as, input, text, len) == 0 && !as.errors &&
        as_write_object(&as, &obj, &outlen) == 0 && !as.errors &&
        write_output(output, obj, outlen) == 0)
        rc = 0;
    as_release(&as);
    return rc;
}
