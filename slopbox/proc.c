/*
 * Process commands: ps reads /proc, kill sends signals (Stage 4 #5).
 */

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "common.h"
#include "proc.h"


static int parse_uint_prefix(const char **cursor, unsigned int *value)
{
    unsigned int number = 0;
    int any = 0;

    while (**cursor >= '0' && **cursor <= '9') {
        unsigned int digit = (unsigned int)(**cursor - '0');

        if (number > (0xffffffffU - digit) / 10U)
            return -1;
        number = number * 10U + digit;
        any = 1;
        (*cursor)++;
    }
    if (!any)
        return -1;
    *value = number;
    return 0;
}

/* Returns 1 on success, 0 when the process disappeared, -1 on an error. */
static int read_process(const char *name, struct process *process)
{
    char path[64];
    unsigned int pid;
    FILE *in;
    int written;

    if (box_parse_uint(name, &pid) != 0 || pid > 0x7fffffffU)
        return 0;
    written = snprintf(path, sizeof path, "/proc/%s/stat", name);
    if (written < 0 || (size_t)written >= sizeof path)
        return 0;
    in = fopen(path, "rb");
    if (in == NULL) {
        if (errno == ENOENT || errno == ESRCH)
            return 0;
        box_perror(path);
        return -1;
    }
    return box_parse_process_stream(in, path, pid, process);
}

/*
 * Reads and parses an opened /proc/PID/stat stream and closes it. The process can
 * exit between the open and the read; the read then fails with ESRCH (or ENOENT),
 * which counts as "disappeared" (0), not as an error. Split out so a host test can
 * create that race deterministically (tests/slopbox/ps-race-test.c).
 */
int box_parse_process_stream(FILE *in, const char *path, unsigned int pid,
                             struct process *process)
{
    char *text;
    size_t length;
    char *open;
    char *close;
    const char *cursor;
    unsigned int ppid;

    errno = 0;
    if (box_read_all(in, &text, &length) != 0) {
        int saved = errno;

        if (saved != ENOENT && saved != ESRCH) {
            errno = saved;
            box_perror(path);
        }
        (void)fclose(in);
        return saved == ENOENT || saved == ESRCH ? 0 : -1;
    }
    if (fclose(in) != 0) {
        box_perror(path);
        free(text);
        return -1;
    }
    {
        char *terminated = realloc(text, length + 1);

        if (terminated == NULL) {
            box_error("out of memory");
            free(text);
            return -1;
        }
        text = terminated;
        text[length] = '\0';
    }
    open = strchr(text, '(');
    close = strrchr(text, ')');
    if (open == NULL || close == NULL || close <= open) {
        free(text);
        return 0;
    }
    process->pid = (int)pid;
    process->state = '?';
    process->ppid = 0;
    {
        size_t command_length = (size_t)(close - open - 1);

        if (command_length >= sizeof process->command)
            command_length = sizeof process->command - 1;
        memcpy(process->command, open + 1, command_length);
        process->command[command_length] = '\0';
    }
    cursor = close + 1;
    if (*cursor == ' ')
        cursor++;
    if (*cursor == '\0') {
        free(text);
        return 0;
    }
    process->state = *cursor++;
    if (*cursor == ' ')
        cursor++;
    if (parse_uint_prefix(&cursor, &ppid) != 0 || ppid > 0x7fffffffU) {
        free(text);
        return 0;
    }
    process->ppid = (int)ppid;
    free(text);
    return 1;
}

static void sort_processes(struct process *processes, size_t count)
{
    for (size_t i = 1; i < count; i++) {
        struct process current = processes[i];
        size_t j = i;

        while (j > 0 && processes[j - 1].pid > current.pid) {
            processes[j] = processes[j - 1];
            j--;
        }
        processes[j] = current;
    }
}

int cmd_ps(int argc, char **argv)
{
    DIR *directory;
    struct dirent *entry;
    struct process *processes = NULL;
    size_t count = 0;
    size_t capacity = 0;
    int result = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-e") != 0 && strcmp(argv[i], "-A") != 0 &&
            strcmp(argv[i], "-a") != 0)
            return box_usage("[-e]");
    }
    directory = opendir("/proc");
    if (directory == NULL) {
        box_perror("/proc");
        return 1;
    }
    for (;;) {
        struct process process;
        int status;

        errno = 0;
        entry = readdir(directory);
        if (entry == NULL) {
            if (errno != 0) {
                box_perror("/proc");
                result = 1;
            }
            break;
        }
        if (entry->d_name[0] < '0' || entry->d_name[0] > '9')
            continue;
        status = read_process(entry->d_name, &process);
        if (status < 0) {
            result = 1;
            continue;
        }
        if (status == 0)
            continue;
        if (count == capacity) {
            size_t next = capacity == 0 ? 32 : capacity * 2;
            struct process *grown;

            if (next < capacity || next > (size_t)-1 / sizeof *processes) {
                box_error("out of memory");
                result = 1;
                break;
            }
            grown = realloc(processes, next * sizeof *processes);
            if (grown == NULL) {
                box_error("out of memory");
                result = 1;
                break;
            }
            processes = grown;
            capacity = next;
        }
        processes[count++] = process;
    }
    if (closedir(directory) != 0) {
        box_perror("/proc");
        result = 1;
    }
    sort_processes(processes, count);
    if (printf("%5s %5s %s %s\n", "PID", "PPID", "STAT", "COMMAND") < 0) {
        box_error("write error");
        result = 1;
    }
    for (size_t i = 0; i < count; i++) {
        if (printf("%5d %5d %c %s\n", processes[i].pid, processes[i].ppid,
                   processes[i].state, processes[i].command) < 0) {
            box_error("write error");
            result = 1;
            break;
        }
    }
    free(processes);
    return result;
}

struct signal_name {
    const char *name;
    int number;
};

static const struct signal_name signals[] = {
    { "HUP", 1 },   { "INT", 2 },    { "QUIT", 3 },  { "ILL", 4 },
    { "TRAP", 5 },  { "ABRT", 6 },   { "BUS", 7 },   { "FPE", 8 },
    { "KILL", 9 },  { "USR1", 10 },  { "SEGV", 11 }, { "USR2", 12 },
    { "PIPE", 13 }, { "ALRM", 14 },  { "TERM", 15 }, { "STKFLT", 16 },
    { "CHLD", 17 }, { "CONT", 18 },  { "STOP", 19 }, { "TSTP", 20 },
    { "TTIN", 21 }, { "TTOU", 22 },  { "URG", 23 },  { "XCPU", 24 },
    { "XFSZ", 25 }, { "VTALRM", 26 }, { "PROF", 27 }, { "WINCH", 28 },
    { "IO", 29 },   { "PWR", 30 },   { "SYS", 31 },
};

static int text_equal(const char *left, const char *right)
{
    while (*left != '\0' && *right != '\0') {
        char a = *left++;
        char b = *right++;

        if (a >= 'a' && a <= 'z')
            a = (char)(a - ('a' - 'A'));
        if (b >= 'a' && b <= 'z')
            b = (char)(b - ('a' - 'A'));
        if (a != b)
            return 0;
    }
    return *left == '\0' && *right == '\0';
}

static int parse_signal(const char *text, int *number)
{
    unsigned int value;

    if (text == NULL || *text == '\0')
        return -1;
    if (text[0] >= '0' && text[0] <= '9') {
        if (box_parse_uint(text, &value) != 0 || value > 64U)
            return -1;
        *number = (int)value;
        return 0;
    }
    if ((text[0] == 'S' || text[0] == 's') &&
        (text[1] == 'I' || text[1] == 'i') &&
        (text[2] == 'G' || text[2] == 'g'))
        text += 3;
    for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++) {
        if (text_equal(text, signals[i].name)) {
            *number = signals[i].number;
            return 0;
        }
    }
    return -1;
}

int cmd_kill(int argc, char **argv)
{
    int signal_number_value = 15;
    int first = 1;
    int result = 0;

    if (argc < 2)
        return box_usage("[-SIGNAL] PID...");
    if (strcmp(argv[1], "-l") == 0) {
        if (argc != 2)
            return box_usage("[-SIGNAL] PID...");
        for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++) {
            if (printf("%s%s", i == 0 ? "" : " ", signals[i].name) < 0) {
                box_error("write error");
                return 1;
            }
        }
        if (fputc('\n', stdout) == EOF) {
            box_error("write error");
            return 1;
        }
        return 0;
    }
    if (strcmp(argv[1], "-s") == 0) {
        if (argc < 4 || parse_signal(argv[2], &signal_number_value) != 0)
            return box_usage("[-SIGNAL] PID...");
        first = 3;
    } else if (argv[1][0] == '-' && argv[1][1] != '\0') {
        if (strcmp(argv[1], "--") == 0) {
            first = 2;
        } else {
            if (parse_signal(argv[1] + 1, &signal_number_value) != 0)
                return box_usage("[-SIGNAL] PID...");
            first = 2;
        }
    }
    if (first >= argc)
        return box_usage("[-SIGNAL] PID...");
    for (int i = first; i < argc; i++) {
        unsigned int pid;

        if (box_parse_uint(argv[i], &pid) != 0 || pid > 0x7fffffffU) {
            box_error("invalid pid '%s'", argv[i]);
            return 2;
        }
        if (kill((pid_t)pid, signal_number_value) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
    }
    return result;
}
