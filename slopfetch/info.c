/*
 * System information for slopfetch. Everything is read through sloplibc or the
 * kernel: no external command is started, no file is trusted for its length, and
 * every string is bounded. A missing or malformed source only makes its field
 * "n/a" or "unknown".
 */
#include "info.h"

#include <dirent.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statfs.h>
#include <sys/utsname.h>
#include <unistd.h>

#define SLOPFETCH_LINE_MAX 256

static void copy_string(char *dst, size_t capacity, const char *src)
{
    size_t length;

    if (capacity == 0)
        return;
    length = strlen(src);
    if (length >= capacity)
        length = capacity - 1;
    memcpy(dst, src, length);
    dst[length] = '\0';
}

static void trim(char *text)
{
    size_t length = strlen(text);

    while (length > 0 &&
           (text[length - 1] == ' ' || text[length - 1] == '\t' ||
            text[length - 1] == '\r' || text[length - 1] == '\n'))
        text[--length] = '\0';
}

static char *skip_spaces(char *text)
{
    while (*text == ' ' || *text == '\t')
        text++;
    return text;
}

static void strip_quotes(char *text)
{
    size_t length = strlen(text);

    if (length >= 2 &&
        ((text[0] == '"' && text[length - 1] == '"') ||
         (text[0] == '\'' && text[length - 1] == '\'')))
    {
        (void)memmove(text, text + 1, length - 2);
        text[length - 2] = '\0';
    }
}

/* Reads one LF-terminated line, truncating a longer line and discarding its tail. */
static int next_line(FILE *file, char *buffer, size_t capacity)
{
    size_t length = 0;
    int character;

    if (capacity == 0)
        return 0;
    while ((character = fgetc(file)) != EOF)
    {
        if (character == '\n')
        {
            buffer[length] = '\0';
            return 1;
        }
        if (length + 1 < capacity)
            buffer[length++] = (char)character;
    }
    if (length == 0)
        return 0;
    buffer[length] = '\0';
    return 1;
}

static int parse_number(const char *text, unsigned long long *value)
{
    unsigned long long number = 0;

    text = skip_spaces((char *)text);
    if (*text < '0' || *text > '9')
        return 0;
    while (*text >= '0' && *text <= '9')
    {
        number = number * 10 + (unsigned long long)(*text - '0');
        text++;
    }
    *value = number;
    return 1;
}

static void read_os(struct fetch_info *info, const struct utsname *uts)
{
    static const char *const default_paths[] = {"/etc/os-release", "/usr/lib/os-release"};
    const char *override = getenv("SLOPFETCH_OS_RELEASE");
    const char *paths[2];
    size_t count = 0;
    size_t index;

    if (override != NULL && override[0] != '\0')
    {
        paths[count++] = override;
    }
    else
    {
        paths[0] = default_paths[0];
        paths[1] = default_paths[1];
        count = 2;
    }
    for (index = 0; index < count; index++)
    {
        FILE *file = fopen(paths[index], "r");
        char line[SLOPFETCH_LINE_MAX];
        char fallback[sizeof info->os] = "";

        if (file == NULL)
            continue;
        while (next_line(file, line, sizeof line))
        {
            if (strncmp(line, "PRETTY_NAME=", 12) == 0)
            {
                char *value = skip_spaces(line + 12);

                trim(value);
                strip_quotes(value);
                if (value[0] != '\0')
                {
                    copy_string(info->os, sizeof info->os, value);
                    break;
                }
            }
            if (fallback[0] == '\0' && strncmp(line, "NAME=", 5) == 0)
            {
                char *value = skip_spaces(line + 5);

                trim(value);
                strip_quotes(value);
                copy_string(fallback, sizeof fallback, value);
            }
        }
        (void)fclose(file);
        if (info->os[0] != '\0')
            return;
        if (fallback[0] != '\0')
        {
            copy_string(info->os, sizeof info->os, fallback);
            return;
        }
    }
    if (uts->sysname[0] != '\0')
        (void)snprintf(info->os, sizeof info->os, "Slopinux (%s)", uts->sysname);
    else
        copy_string(info->os, sizeof info->os, "Slopinux");
}

static void read_cpu(struct fetch_info *info, const struct utsname *uts)
{
    FILE *file = fopen("/proc/cpuinfo", "r");
    char line[SLOPFETCH_LINE_MAX];

    if (file != NULL)
    {
        while (next_line(file, line, sizeof line))
        {
            if (strncmp(line, "model name", 10) == 0 ||
                strncmp(line, "Processor", 9) == 0 ||
                strncmp(line, "Hardware", 8) == 0)
            {
                char *colon = strchr(line, ':');

                if (colon != NULL)
                {
                    char *value = skip_spaces(colon + 1);

                    trim(value);
                    if (value[0] != '\0')
                    {
                        copy_string(info->cpu, sizeof info->cpu, value);
                        break;
                    }
                }
            }
        }
        (void)fclose(file);
    }
    if (info->cpu[0] == '\0')
    {
        if (uts->machine[0] != '\0')
            (void)snprintf(info->cpu, sizeof info->cpu, "%s CPU", uts->machine);
        else
            copy_string(info->cpu, sizeof info->cpu, "unknown");
    }
}

static void read_memory(struct fetch_info *info)
{
    FILE *file = fopen("/proc/meminfo", "r");
    char line[SLOPFETCH_LINE_MAX];
    unsigned long long total = 0, available = 0, free = 0;

    if (file != NULL)
    {
        while (next_line(file, line, sizeof line))
        {
            if (strncmp(line, "MemTotal:", 9) == 0)
                (void)parse_number(line + 9, &total);
            else if (strncmp(line, "MemAvailable:", 13) == 0)
                (void)parse_number(line + 13, &available);
            else if (strncmp(line, "MemFree:", 8) == 0)
                (void)parse_number(line + 8, &free);
        }
        (void)fclose(file);
    }
    if (total == 0)
    {
        copy_string(info->memory, sizeof info->memory, "n/a");
        return;
    }
    if (available == 0)
        available = free;
    if (available > total)
        available = total;
    (void)snprintf(info->memory, sizeof info->memory,
                   "%llu MiB / %llu MiB (%llu%%)",
                   (total - available) / 1024, total / 1024,
                   total == 0 ? 0 : (total - available) * 100 / total);
}

static void read_uptime(struct fetch_info *info)
{
    FILE *file = fopen("/proc/uptime", "r");
    char line[SLOPFETCH_LINE_MAX];
    unsigned long long seconds = 0;

    if (file == NULL)
    {
        copy_string(info->uptime, sizeof info->uptime, "n/a");
        return;
    }
    if (!next_line(file, line, sizeof line) ||
        !parse_number(line, &seconds))
    {
        (void)fclose(file);
        copy_string(info->uptime, sizeof info->uptime, "n/a");
        return;
    }
    (void)fclose(file);
    if (seconds >= 86400)
        (void)snprintf(info->uptime, sizeof info->uptime, "%llud %lluh %llum",
                       seconds / 86400, (seconds % 86400) / 3600,
                       (seconds % 3600) / 60);
    else if (seconds >= 3600)
        (void)snprintf(info->uptime, sizeof info->uptime, "%lluh %llum",
                       seconds / 3600, (seconds % 3600) / 60);
    else if (seconds >= 60)
        (void)snprintf(info->uptime, sizeof info->uptime, "%llum",
                       seconds / 60);
    else
        (void)snprintf(info->uptime, sizeof info->uptime, "%llus", seconds);
}

static int store_name(const char *name)
{
    size_t index;

    if (strlen(name) != 64)
        return 0;
    for (index = 0; index < 64; index++)
    {
        char character = name[index];

        if (!((character >= '0' && character <= '9') ||
              (character >= 'a' && character <= 'f')))
            return 0;
    }
    return 1;
}

/* Returns 1 when the directory was read (even if it held no objects). */
static int count_store(const char *path, unsigned long long *count)
{
    DIR *dir = opendir(path);
    struct dirent *entry;

    *count = 0;
    if (dir == NULL)
        return 0;
    while ((entry = readdir(dir)) != NULL)
    {
        if (store_name(entry->d_name))
            (*count)++;
    }
    (void)closedir(dir);
    return 1;
}

static void read_packages(struct fetch_info *info)
{
    unsigned long long count = 0;
    int found = 0;
    const char *override = getenv("SLOPFETCH_SPAM_STORE");

    if (override != NULL && override[0] != '\0')
    {
        found = count_store(override, &count);
        goto done;
    }
    if (count_store("/var/lib/spam/store", &count))
    {
        found = 1;
        if (count != 0)
            goto done;
    }
    {
        const char *home = getenv("HOME");
        char path[512];

        if (home != NULL && home[0] != '\0')
        {
            int length = snprintf(path, sizeof path, "%s/.local/share/spam/store", home);

            if (length > 0 && (size_t)length < sizeof path &&
                count_store(path, &count))
                found = 1;
        }
    }
done:
    if (found)
        (void)snprintf(info->packages, sizeof info->packages, "%llu", count);
    else
        copy_string(info->packages, sizeof info->packages, "n/a");
}

static void read_disk(struct fetch_info *info)
{
    struct statfs statistics;
    unsigned long long block_size, total, available, used, percent;

    if (statfs("/", &statistics) != 0 || statistics.f_blocks == 0)
    {
        copy_string(info->disk, sizeof info->disk, "n/a");
        return;
    }
    block_size = statistics.f_frsize > 0 ? (unsigned long long)statistics.f_frsize
                                         : (unsigned long long)statistics.f_bsize;
    if (block_size == 0)
    {
        copy_string(info->disk, sizeof info->disk, "n/a");
        return;
    }
    total = (unsigned long long)statistics.f_blocks * block_size;
    available = (unsigned long long)(statistics.f_bavail <= statistics.f_blocks
                                        ? statistics.f_bavail
                                        : statistics.f_blocks) *
                block_size;
    used = total - available;
    percent = total == 0 ? 0 : used * 100 / total;
    if (total >= 1024ULL * 1024ULL * 1024ULL)
        (void)snprintf(info->disk, sizeof info->disk,
                       "%llu GiB / %llu GiB (%llu%%)",
                       used / (1024ULL * 1024ULL * 1024ULL),
                       total / (1024ULL * 1024ULL * 1024ULL), percent);
    else
        (void)snprintf(info->disk, sizeof info->disk,
                       "%llu MiB / %llu MiB (%llu%%)",
                       used / (1024ULL * 1024ULL),
                       total / (1024ULL * 1024ULL), percent);
}

static void read_user(struct fetch_info *info)
{
    struct passwd *entry = getpwuid(getuid());
    const char *environment = getenv("USER");

    if (entry != NULL && entry->pw_name != NULL && entry->pw_name[0] != '\0')
        copy_string(info->user, sizeof info->user, entry->pw_name);
    else if (environment != NULL && environment[0] != '\0')
        copy_string(info->user, sizeof info->user, environment);
    else
        (void)snprintf(info->user, sizeof info->user, "%llu",
                       (unsigned long long)getuid());
}

static void read_shell(struct fetch_info *info)
{
    struct passwd *entry = getpwuid(getuid());
    const char *environment = getenv("SHELL");

    if (environment != NULL && environment[0] != '\0')
        copy_string(info->shell, sizeof info->shell, environment);
    else if (entry != NULL && entry->pw_shell != NULL && entry->pw_shell[0] != '\0')
        copy_string(info->shell, sizeof info->shell, entry->pw_shell);
    else
        copy_string(info->shell, sizeof info->shell, "/bin/slopsh");
}

static void read_terminal(struct fetch_info *info)
{
    const char *environment = getenv("TERM");

    if (environment != NULL && environment[0] != '\0')
        copy_string(info->terminal, sizeof info->terminal, environment);
    else
        copy_string(info->terminal, sizeof info->terminal,
                    isatty(1) ? "tty" : "unknown");
}

/* Values come from files and the environment; never let a control byte reach the
 * terminal as part of the fetch output. */
static void sanitize(char *text)
{
    for (; *text != '\0'; text++)
    {
        unsigned char character = (unsigned char)*text;

        if (character < 0x20 || character > 0x7e)
            *text = '?';
    }
}

void fetch_info_collect(struct fetch_info *info)
{
    struct utsname uts;

    (void)memset(info, 0, sizeof *info);
    (void)memset(&uts, 0, sizeof uts);
    (void)uname(&uts);
    read_os(info, &uts);
    if (uts.nodename[0] != '\0' && strcmp(uts.nodename, "(none)") != 0)
        copy_string(info->host, sizeof info->host, uts.nodename);
    else
        copy_string(info->host, sizeof info->host, "unknown");
    if (uts.release[0] != '\0')
        copy_string(info->kernel, sizeof info->kernel, uts.release);
    else
        copy_string(info->kernel, sizeof info->kernel, "unknown");
    read_cpu(info, &uts);
    read_memory(info);
    read_uptime(info);
    read_packages(info);
    read_user(info);
    read_shell(info);
    read_terminal(info);
    read_disk(info);
    sanitize(info->os);
    sanitize(info->host);
    sanitize(info->kernel);
    sanitize(info->uptime);
    sanitize(info->packages);
    sanitize(info->shell);
    sanitize(info->user);
    sanitize(info->memory);
    sanitize(info->cpu);
    sanitize(info->disk);
    sanitize(info->terminal);
}
