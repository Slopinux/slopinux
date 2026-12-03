/*
 * Disk and mount commands: df, mount, umount (Stage 4 #5).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/statfs.h>

#include "common.h"

static int blocks_to_1k(unsigned long blocks, unsigned long unit,
                        unsigned long long *value)
{
    if (unit == 0 || blocks > (~0ULL) / unit)
        return -1;
    *value = ((unsigned long long)blocks * unit + 1023ULL) / 1024ULL;
    return 0;
}

static void human_size(unsigned long long kilobytes, char *buffer,
                       size_t capacity)
{
    static const char units[] = "KMGTPE";
    unsigned long long value = kilobytes;
    size_t unit = 0;

    while (value >= 1024ULL && unit + 1 < sizeof units) {
        value = (value + 512ULL) / 1024ULL;
        unit++;
    }
    (void)snprintf(buffer, capacity, "%llu%c", value, units[unit]);
}

static int show_filesystem(const char *path, int human)
{
    struct statfs fs;
    unsigned long long total;
    unsigned long long free_blocks;
    unsigned long long available;
    unsigned long long used;
    unsigned long long percent;
    unsigned long unit;
    char total_text[32];
    char used_text[32];
    char available_text[32];

    if (statfs(path, &fs) != 0) {
        box_perror(path);
        return -1;
    }
    unit = (unsigned long)(fs.f_frsize > 0 ? fs.f_frsize : fs.f_bsize);
    if (blocks_to_1k(fs.f_blocks, unit, &total) != 0 ||
        blocks_to_1k(fs.f_bfree, unit, &free_blocks) != 0 ||
        blocks_to_1k(fs.f_bavail, unit, &available) != 0) {
        box_error("%s: filesystem size is out of range", path);
        return -1;
    }
    used = free_blocks < total ? total - free_blocks : 0;
    if (used + available == 0) {
        percent = 0;
    } else if (available > (~0ULL) - used ||
               used > (~0ULL) / 100ULL) {
        percent = 100;
    } else {
        percent = used * 100ULL / (used + available);
    }
    if (human) {
        human_size(total, total_text, sizeof total_text);
        human_size(used, used_text, sizeof used_text);
        human_size(available, available_text, sizeof available_text);
        if (printf("%-16s %8s %8s %8s %3llu%% %s\n", path, total_text,
                   used_text, available_text, percent, path) < 0) {
            box_error("write error");
            return -1;
        }
    } else {
        if (printf("%-16s %10llu %10llu %10llu %3llu%% %s\n", path, total,
                   used, available, percent, path) < 0) {
            box_error("write error");
            return -1;
        }
    }
    return 0;
}

int cmd_df(int argc, char **argv)
{
    int human = 0;
    int first = 1;
    int result = 0;

    while (first < argc) {
        const char *argument = argv[first];

        if (strcmp(argument, "--") == 0) {
            first++;
            break;
        }
        if (argument[0] != '-' || argument[1] == '\0')
            break;
        for (const char *p = argument + 1; *p != '\0'; p++) {
            if (*p == 'h')
                human = 1;
            else
                return box_usage("[-h] [PATH...]");
        }
        first++;
    }
    if (human) {
        if (puts("Filesystem           Size     Used    Avail Use% Mounted on") ==
            EOF) {
            box_error("write error");
            return 1;
        }
    } else if (puts("Filesystem         1K-blocks       Used  Available Use% Mounted on") ==
               EOF) {
        box_error("write error");
        return 1;
    }
    if (first == argc) {
        if (show_filesystem("/", human) != 0)
            result = 1;
    } else {
        for (int i = first; i < argc; i++) {
            if (show_filesystem(argv[i], human) != 0)
                result = 1;
        }
    }
    if (fflush(stdout) != 0) {
        box_error("write error");
        result = 1;
    }
    return result;
}

struct mount_option {
    const char *name;
    unsigned long set;
    unsigned long clear;
};

static const struct mount_option mount_options[] = {
    { "ro", MS_RDONLY, 0 },        { "rw", 0, MS_RDONLY },
    { "nosuid", MS_NOSUID, 0 },    { "suid", 0, MS_NOSUID },
    { "nodev", MS_NODEV, 0 },      { "dev", 0, MS_NODEV },
    { "noexec", MS_NOEXEC, 0 },    { "exec", 0, MS_NOEXEC },
    { "sync", MS_SYNCHRONOUS, 0 }, { "async", 0, MS_SYNCHRONOUS },
    { "dirsync", MS_DIRSYNC, 0 },  { "noatime", MS_NOATIME, 0 },
    { "atime", 0, MS_NOATIME },    { "nodiratime", MS_NODIRATIME, 0 },
    { "diratime", 0, MS_NODIRATIME },
    { "relatime", MS_RELATIME, MS_STRICTATIME },
    { "norelatime", 0, MS_RELATIME },
    { "strictatime", MS_STRICTATIME, MS_RELATIME },
    { "nostrictatime", 0, MS_STRICTATIME },
    { "remount", MS_REMOUNT, 0 },  { "bind", MS_BIND, 0 },
    { "move", MS_MOVE, 0 },        { "rec", MS_REC, 0 },
    { "silent", MS_SILENT, 0 },    { "private", MS_PRIVATE, 0 },
    { "slave", MS_SLAVE, 0 },      { "shared", MS_SHARED, 0 },
};

static int option_equal(const char *text, size_t length, const char *name)
{
    return strlen(name) == length && memcmp(text, name, length) == 0;
}

static int append_data(char **data, size_t *length, const char *text,
                       size_t text_length)
{
    char *grown;
    size_t next = *length + (size_t)(*length != 0) + text_length;

    if (next < *length)
        return -1;
    grown = realloc(*data, next + 1);
    if (grown == NULL)
        return -1;
    *data = grown;
    if (*length != 0)
        (*data)[(*length)++] = ',';
    memcpy(*data + *length, text, text_length);
    *length = next;
    (*data)[*length] = '\0';
    return 0;
}

static int parse_mount_options(const char *text, unsigned long *flags,
                               char **data, size_t *data_length)
{
    const char *cursor = text;

    while (*cursor != '\0') {
        const char *start = cursor;
        size_t length;

        while (*cursor != '\0' && *cursor != ',')
            cursor++;
        length = (size_t)(cursor - start);
        if (length != 0) {
            int recognized = 0;

            if (option_equal(start, length, "defaults")) {
                recognized = 1;
            } else {
                for (size_t i = 0;
                     i < sizeof mount_options / sizeof mount_options[0]; i++) {
                    if (option_equal(start, length, mount_options[i].name)) {
                        *flags |= mount_options[i].set;
                        *flags &= ~mount_options[i].clear;
                        recognized = 1;
                        break;
                    }
                }
            }
            if (!recognized &&
                append_data(data, data_length, start, length) != 0) {
                box_error("out of memory");
                return -1;
            }
        }
        if (*cursor == ',')
            cursor++;
    }
    return 0;
}

int cmd_mount(int argc, char **argv)
{
    const char *type = NULL;
    unsigned long flags = 0;
    char *data = NULL;
    size_t data_length = 0;
    int first = 1;
    int result;

    while (first < argc) {
        const char *argument = argv[first];

        if (strcmp(argument, "--") == 0) {
            first++;
            break;
        }
        if (argument[0] != '-' || argument[1] == '\0')
            break;
        if (strcmp(argument, "-r") == 0) {
            flags |= MS_RDONLY;
        } else if (strcmp(argument, "-w") == 0) {
            flags &= ~MS_RDONLY;
        } else if (strcmp(argument, "-t") == 0) {
            if (++first >= argc) {
                free(data);
                return box_usage("[-r] [-t TYPE] [-o OPTIONS] SOURCE TARGET");
            }
            type = argv[first];
        } else if (strcmp(argument, "-o") == 0) {
            if (++first >= argc) {
                free(data);
                return box_usage("[-r] [-t TYPE] [-o OPTIONS] SOURCE TARGET");
            }
            if (parse_mount_options(argv[first], &flags, &data, &data_length) !=
                0) {
                free(data);
                return 1;
            }
        } else {
            free(data);
            return box_usage("[-r] [-t TYPE] [-o OPTIONS] SOURCE TARGET");
        }
        first++;
    }
    if (argc - first != 2) {
        free(data);
        return box_usage("[-r] [-t TYPE] [-o OPTIONS] SOURCE TARGET");
    }
    result = mount(argv[first], argv[first + 1], type, flags,
                   data_length == 0 ? NULL : data);
    if (result != 0)
        box_perror(argv[first + 1]);
    free(data);
    return result == 0 ? 0 : 1;
}

int cmd_umount(int argc, char **argv)
{
    int flags = 0;
    int first = 1;
    int result = 0;

    while (first < argc) {
        const char *argument = argv[first];

        if (strcmp(argument, "--") == 0) {
            first++;
            break;
        }
        if (argument[0] != '-' || argument[1] == '\0')
            break;
        for (const char *p = argument + 1; *p != '\0'; p++) {
            if (*p == 'f')
                flags |= MNT_FORCE;
            else if (*p == 'l')
                flags |= MNT_DETACH;
            else
                return box_usage("[-f] [-l] TARGET...");
        }
        first++;
    }
    if (first >= argc)
        return box_usage("[-f] [-l] TARGET...");
    for (int i = first; i < argc; i++) {
        if (umount2(argv[i], flags) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
    }
    return result;
}
