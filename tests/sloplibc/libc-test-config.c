/*
 * Host and QEMU tests for the shared `key = value` parser (Stage 6 #6, D-048).
 * The file tests create their own files in the current directory, which the libc
 * test script points at build/ on the host and which is the initramfs root in QEMU.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "libc-test.h"
#include "slopconfig.h"

#define CONFIG_FILE "slop-config-test.conf"
#define CONFIG_DIR "slop-config-test-dir"
#define CONFIG_VALUE_MAX 512

struct capture {
    int count;
    int stop_after;
    char keys[8][128];
    char values[8][CONFIG_VALUE_MAX];
    size_t lines[8];
    size_t value_lengths[8];
};

static int capture_line(void *context, const struct slop_config_entry *entry)
{
    struct capture *capture = context;
    int index = capture->count;

    if (index < 8) {
        (void)snprintf(capture->keys[index], sizeof capture->keys[index], "%s",
                       entry->key);
        (void)snprintf(capture->values[index], sizeof capture->values[index], "%s",
                       entry->value);
        capture->lines[index] = entry->line;
        capture->value_lengths[index] = strlen(entry->value);
    }
    capture->count++;
    return capture->stop_after > 0 && capture->count >= capture->stop_after;
}

static int ignore_line(void *context, const struct slop_config_entry *entry)
{
    (void)context;
    (void)entry;
    return 0;
}

static int write_bytes(const char *path, const void *data, size_t length)
{
    const char *bytes = data;
    size_t done = 0;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);

    if (fd < 0)
        return -1;
    while (done < length) {
        ssize_t written = write(fd, bytes + done, length - done);

        if (written < 0) {
            if (errno == EINTR)
                continue;
            (void)close(fd);
            return -1;
        }
        if (written == 0) {
            (void)close(fd);
            return -1;
        }
        done += (size_t)written;
    }
    return close(fd);
}

static int write_text(const char *path, const char *text)
{
    return write_bytes(path, text, strlen(text));
}

static void remove_file(const char *path)
{
    (void)unlink(path);
}

static void test_config_syntax(void)
{
    static const char text[] =
        "# comment\n"
        "   # indented comment\n"
        "\n"
        "  alpha  =  one\n"
        "beta=two words\n"
        "empty =\n"
        "hash = value # kept\n"
        "equals = a = b\n"
        "quoted = \"hello world\"\n"
        "crlf = yes\r\n"
        "\ttabbed\t=\tvalue\t\r\n";
    struct capture capture = {0};
    char error[256];

    remove_file(CONFIG_FILE);
    expect(write_text(CONFIG_FILE, text) == 0, "config: write the syntax file");
    expect(slop_config_parse_file(CONFIG_FILE, capture_line, &capture, error,
                                  sizeof error) == 0,
           "config: comments, blanks and values parse");
    expect(capture.count == 8, "config: comments and blank lines are skipped");
    expect(strcmp(capture.keys[0], "alpha") == 0 &&
               strcmp(capture.values[0], "one") == 0 &&
               capture.lines[0] == 4,
           "config: surrounding blanks are trimmed");
    expect(strcmp(capture.keys[1], "beta") == 0 &&
               strcmp(capture.values[1], "two words") == 0 && capture.lines[1] == 5,
           "config: no-space key/value and internal spaces");
    expect(strcmp(capture.keys[2], "empty") == 0 && capture.values[2][0] == '\0',
           "config: an empty value is allowed");
    expect(strcmp(capture.values[3], "value # kept") == 0,
           "config: an inline # is part of the value");
    expect(strcmp(capture.values[4], "a = b") == 0,
           "config: only the first = separates key and value");
    expect(strcmp(capture.values[5], "\"hello world\"") == 0,
           "config: quotes are plain value bytes");
    expect(strcmp(capture.values[6], "yes") == 0 && capture.lines[6] == 10,
           "config: a trailing CR is trimmed");
    expect(strcmp(capture.keys[7], "tabbed") == 0 &&
               strcmp(capture.values[7], "value") == 0 && capture.lines[7] == 11,
           "config: tabs around key and value are trimmed");
    remove_file(CONFIG_FILE);
}

static void test_config_duplicates_and_tail(void)
{
    static const char text[] = "key = one\nkey = two\nlast = tail";
    struct capture capture = {0};
    char error[256];

    remove_file(CONFIG_FILE);
    expect(write_text(CONFIG_FILE, text) == 0, "config: write duplicate keys");
    expect(slop_config_parse_file(CONFIG_FILE, capture_line, &capture, error,
                                  sizeof error) == 0,
           "config: a file without a final newline parses");
    expect(capture.count == 3, "config: duplicate keys are all delivered");
    expect(strcmp(capture.values[0], "one") == 0 &&
               strcmp(capture.values[1], "two") == 0 && capture.lines[2] == 3,
           "config: duplicate keys keep file order");
    expect(strcmp(capture.keys[2], "last") == 0 &&
               strcmp(capture.values[2], "tail") == 0,
           "config: the last line without a newline is delivered");
    remove_file(CONFIG_FILE);
}

static void test_config_stop(void)
{
    static const char text[] = "one = 1\ntwo = 2\nthree = 3\n";
    struct capture capture = {.stop_after = 2};
    char error[16] = "sentinel";

    remove_file(CONFIG_FILE);
    expect(write_text(CONFIG_FILE, text) == 0, "config: write the stop file");
    expect(slop_config_parse_file(CONFIG_FILE, capture_line, &capture, error,
                                  sizeof error) == 1,
           "config: a stopping callback returns 1");
    expect(capture.count == 2, "config: a stopping callback ends the parse");
    expect(strcmp(error, "sentinel") == 0,
           "config: a callback stop leaves the error buffer alone");
    remove_file(CONFIG_FILE);
}

static void test_config_errors(void)
{
    static const char missing[] = "ok = yes\nnot a pair\n";
    static const char empty_key[] = "= value\n";
    static const char nul_line[] = {'o', 'k', ' ', '=', ' ', '1', '\n',
                                    'b', 'a', 'd', '\0', 'x', '\n'};
    char error[256];
    char big[SLOP_CONFIG_MAX_LINE + 2];
    char *oversize;
    int result;

    remove_file(CONFIG_FILE);
    expect(write_text(CONFIG_FILE, missing) == 0, "config: write a missing = file");
    errno = 0;
    result = slop_config_parse_file(CONFIG_FILE, ignore_line, NULL, error,
                                    sizeof error);
    expect(result == -1 && errno == EINVAL, "config: a line without = fails");
    expect(strstr(error, "slop-config-test.conf:2: expected key = value") != NULL,
           "config: a syntax error has file:line");

    expect(write_text(CONFIG_FILE, empty_key) == 0, "config: write an empty key");
    errno = 0;
    result = slop_config_parse_file(CONFIG_FILE, ignore_line, NULL, error,
                                    sizeof error);
    expect(result == -1 && errno == EINVAL, "config: an empty key fails");
    expect(strstr(error, "slop-config-test.conf:1: empty key") != NULL,
           "config: an empty key has file:line");

    expect(write_bytes(CONFIG_FILE, nul_line, sizeof nul_line) == 0,
           "config: write a NUL byte");
    errno = 0;
    result = slop_config_parse_file(CONFIG_FILE, ignore_line, NULL, error,
                                    sizeof error);
    expect(result == -1 && errno == EINVAL, "config: a NUL byte fails");
    expect(strstr(error, "slop-config-test.conf:2: NUL byte") != NULL,
           "config: a NUL byte has file:line");

    memset(big, 'v', sizeof big);
    memcpy(big, "long = ", 7);
    expect(write_bytes(CONFIG_FILE, big, SLOP_CONFIG_MAX_LINE) == 0,
           "config: write a maximum-length line");
    result = slop_config_parse_file(CONFIG_FILE, ignore_line, NULL, error,
                                    sizeof error);
    expect(result == 0, "config: a line of exactly the maximum length parses");
    expect(write_bytes(CONFIG_FILE, big, SLOP_CONFIG_MAX_LINE + 1) == 0,
           "config: write an over-long line");
    errno = 0;
    result = slop_config_parse_file(CONFIG_FILE, ignore_line, NULL, error,
                                    sizeof error);
    expect(result == -1 && errno == EOVERFLOW,
           "config: an over-long line fails with EOVERFLOW");
    expect(strstr(error, "slop-config-test.conf:1: line longer than") != NULL,
           "config: an over-long line has file:line");

    {
        char *exact = malloc(SLOP_CONFIG_MAX_FILE);
        size_t offset = 0;

        expect(exact != NULL, "config: allocate an exact-size file");
        if (exact != NULL) {
            while (offset + 6 <= SLOP_CONFIG_MAX_FILE) {
                memcpy(exact + offset, "k = v\n", 6);
                offset += 6;
            }
            while (offset < SLOP_CONFIG_MAX_FILE)
                exact[offset++] = '#';
            expect(write_bytes(CONFIG_FILE, exact, SLOP_CONFIG_MAX_FILE) == 0,
                   "config: write an exact-size file");
            result = slop_config_parse_file(CONFIG_FILE, ignore_line, NULL, error,
                                            sizeof error);
            expect(result == 0,
                   "config: a file of exactly the maximum size parses");
            free(exact);
        }
    }

    oversize = malloc(SLOP_CONFIG_MAX_FILE + 1);
    expect(oversize != NULL, "config: allocate an over-large file");
    if (oversize != NULL) {
        memset(oversize, '#', SLOP_CONFIG_MAX_FILE + 1);
        expect(write_bytes(CONFIG_FILE, oversize, SLOP_CONFIG_MAX_FILE + 1) == 0,
               "config: write an over-large file");
        errno = 0;
        result = slop_config_parse_file(CONFIG_FILE, ignore_line, NULL, error,
                                        sizeof error);
        expect(result == -1 && errno == E2BIG,
               "config: an over-large file fails with E2BIG");
        expect(strstr(error, "larger than") != NULL,
               "config: an over-large file is diagnosed");
        free(oversize);
    }

    remove_file(CONFIG_FILE);
    errno = 0;
    result = slop_config_parse_file(CONFIG_FILE, ignore_line, NULL, error,
                                    sizeof error);
    expect(result == -1 && errno == ENOENT, "config: a missing file fails");
    expect(strstr(error, "cannot read") != NULL,
           "config: a read error names the file");

    (void)rmdir(CONFIG_DIR);
    expect(mkdir(CONFIG_DIR, 0700) == 0, "config: create a directory");
    errno = 0;
    result = slop_config_parse_file(CONFIG_DIR, ignore_line, NULL, error,
                                    sizeof error);
    expect(result == -1 && errno == EISDIR,
           "config: a directory fails with EISDIR without blocking");
    expect(rmdir(CONFIG_DIR) == 0, "config: remove the directory");
}

static void test_config_buffer(void)
{
    static const char text[] = "one = 1\ntwo = 2";
    struct capture capture = {0};
    char error[64];

    expect(slop_config_parse_buffer("memory", text, sizeof text - 1, capture_line,
                                    &capture, error, sizeof error) == 0,
           "config: a buffer without a final newline parses");
    expect(capture.count == 2 && strcmp(capture.values[0], "1") == 0 &&
               strcmp(capture.values[1], "2") == 0,
           "config: buffer entries are delivered in order");

    expect(slop_config_parse_buffer("memory", "", 0, capture_line, &capture, error,
                                    sizeof error) == 0,
           "config: an empty buffer parses");
}

void test_config(void)
{
    test_config_syntax();
    test_config_duplicates_and_tail();
    test_config_stop();
    test_config_errors();
    test_config_buffer();
}

int libc_test_config_fuzz(const char *directory)
{
    DIR *dir;
    struct dirent *entry;
    char path[4096];
    char error[256];
    unsigned long files = 0;

    dir = opendir(directory);
    if (dir == NULL)
        return 1;
    while ((entry = readdir(dir)) != NULL) {
        int length;

        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0)
            continue;
        length = snprintf(path, sizeof path, "%s/%s", directory, entry->d_name);
        if (length < 0 || (size_t)length >= sizeof path) {
            (void)closedir(dir);
            return 1;
        }
        (void)slop_config_parse_file(path, ignore_line, NULL, error,
                                     sizeof error);
        files++;
    }
    if (closedir(dir) != 0 || files == 0)
        return 1;
    (void)fprintf(stderr, "config-fuzz: parsed %lu files\n", files);
    return 0;
}
