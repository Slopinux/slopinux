/*
 * Test helper for issue #119 (D-083): drive and inspect the real setuid `passwd` from
 * an unprivileged account in the QEMU login image.
 *
 * This program is installed only in the test-only `passwd-lock-initramfs` image; it is
 * never part of a default image. It does not change `passwd`'s code or add a hook to
 * it: it runs `/bin/passwd` as a child, uses the caller's kill(2) permission (the real
 * uid of the setuid child is the caller's), and inspects the public metadata of
 * /etc/shadow, /etc/.slopuser.lock and /proc. It never reads /etc/shadow as the
 * unprivileged caller.
 *
 * Commands:
 *   stop STAGE OLD NEW   Start /bin/passwd, stop it with SIGSTOP at STAGE
 *                        (prompt, locked, staged, renamed), print `stopped`, then wait
 *                        for its end (after the caller continues or kills it) and
 *                        print `done`.
 *   try-edit OLD NEW     Start another /bin/passwd and report how it ends.
 *   inspect PID OLD_INODE [FORBIDDEN]
 *                        Print process, lock, temporary-file, shadow-inode and
 *                        secret-exposure facts. FORBIDDEN is searched in a readable
 *                        temporary file (when run as root).
 *   grow-shadow LINES    As root, append LINES valid locked shadow entries so the
 *                        locked write stage is long enough to observe from another
 *                        process.
 *
 * `stop` exits after the child ends. Run it in the shell background; it prints and
 * flushes each result line.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define OUTPUT_MAX 4096
#define PROMPT_TIMEOUT_MS 30000
#define STAGE_TIMEOUT_MS 60000
#define EDIT_TIMEOUT_MS 60000
#define SHADOW_MAX (1024UL * 1024UL)

struct child_io {
    pid_t pid;
    int in_fd;
    int out_fd;
    char out[OUTPUT_MAX];
    size_t used;
};

struct inspect_info {
    int missing;
    char state;
    int lock;
    int temp;
    long long temp_size;
    unsigned int temp_uid;
    unsigned int temp_mode;
    int temp_read;
    int temp_secret;
    int shadow_changed;
    unsigned long long shadow_ino;
    int mem_open;
};

static void emit(const char *format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    (void)vfprintf(stdout, format, arguments);
    va_end(arguments);
    (void)fputc('\n', stdout);
    (void)fflush(stdout);
}

static long long now_ms(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return -1;
    return (long long)now.tv_sec * 1000LL + (long long)(now.tv_nsec / 1000000L);
}

static int parse_unsigned(const char *text, unsigned long long *value)
{
    unsigned long long result = 0;

    if (text == NULL || *text == '\0')
        return -1;
    for (; *text != '\0'; text++) {
        unsigned int digit;

        if (*text < '0' || *text > '9')
            return -1;
        digit = (unsigned int)(*text - '0');
        if (result > (0xffffffffffffffffULL - digit) / 10ULL)
            return -1;
        result = result * 10ULL + digit;
    }
    *value = result;
    return 0;
}

static int write_all_fd(int fd, const void *data, size_t length)
{
    const char *bytes = data;
    size_t done = 0;

    while (done < length) {
        ssize_t written = write(fd, bytes + done, length - done);

        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            return -1;
        done += (size_t)written;
    }
    return 0;
}

static void append_output(struct child_io *child, const char *bytes, size_t length)
{
    size_t room;

    if (child->used >= OUTPUT_MAX - 1)
        return;
    room = OUTPUT_MAX - 1 - child->used;
    if (length > room)
        length = room;
    memcpy(child->out + child->used, bytes, length);
    child->used += length;
    child->out[child->used] = '\0';
}

static int child_wait_text(struct child_io *child, const char *needle, int timeout_ms)
{
    long long deadline = now_ms() + timeout_ms;

    if (deadline < 0)
        return -1;
    for (;;) {
        struct pollfd pfd;
        long long remaining;
        char buffer[256];
        ssize_t got;
        int ready;

        child->out[child->used] = '\0';
        if (strstr(child->out, needle) != NULL)
            return 1;
        remaining = deadline - now_ms();
        if (remaining <= 0)
            return 0;
        pfd.fd = child->out_fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        ready = poll(&pfd, 1, (int)(remaining > 1000 ? 1000 : remaining));
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (ready == 0)
            continue;
        got = read(child->out_fd, buffer, sizeof buffer);
        if (got < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (got == 0)
            return 0;
        append_output(child, buffer, (size_t)got);
    }
}

static void child_drain_output(struct child_io *child)
{
    for (;;) {
        char buffer[512];
        ssize_t got = read(child->out_fd, buffer, sizeof buffer);

        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            break;
        append_output(child, buffer, (size_t)got);
    }
}

static int spawn_program(const char *path, char *const arguments[],
                         struct child_io *child)
{
    int input[2];
    int output[2];
    pid_t pid;

    memset(child, 0, sizeof *child);
    child->in_fd = -1;
    child->out_fd = -1;
    if (pipe(input) != 0)
        return -1;
    if (pipe(output) != 0) {
        int saved = errno;

        (void)close(input[0]);
        (void)close(input[1]);
        errno = saved;
        return -1;
    }
    pid = fork();
    if (pid < 0) {
        int saved = errno;

        (void)close(input[0]);
        (void)close(input[1]);
        (void)close(output[0]);
        (void)close(output[1]);
        errno = saved;
        return -1;
    }
    if (pid == 0) {
        char *environment[4];

        (void)close(input[1]);
        (void)close(output[0]);
        if (dup2(input[0], 0) < 0 || dup2(output[1], 1) < 0 ||
            dup2(output[1], 2) < 0)
            _exit(127);
        if (input[0] > 2)
            (void)close(input[0]);
        if (output[1] > 2)
            (void)close(output[1]);
        environment[0] = "PATH=/bin";
        environment[1] = "TERM=linux";
        environment[2] = "HOME=/home/alice";
        environment[3] = NULL;
        execve(path, arguments, environment);
        _exit(127);
    }
    (void)close(input[0]);
    (void)close(output[1]);
    child->pid = pid;
    child->in_fd = input[1];
    child->out_fd = output[0];
    return 0;
}

static int spawn_passwd(struct child_io *child)
{
    char *arguments[2];

    arguments[0] = "passwd";
    arguments[1] = NULL;
    return spawn_program("/bin/passwd", arguments, child);
}

/* Wait until `pid` is stopped (WUNTRACED) or another state; returns 1 stopped, 0 not. */
static int child_wait_stopped(pid_t pid, int *status_out)
{
    int status = 0;
    pid_t got;

    do {
        got = waitpid(pid, &status, WUNTRACED);
    } while (got < 0 && errno == EINTR);
    *status_out = status;
    if (got == pid && WIFSTOPPED(status))
        return 1;
    return 0;
}

static int wait_child_end(pid_t pid, int *status_out)
{
    int status = 0;
    pid_t got;

    do {
        got = waitpid(pid, &status, 0);
    } while (got < 0 && errno == EINTR);
    *status_out = status;
    return got == pid ? 0 : -1;
}

static int read_proc_file(const char *path, char *buffer, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    size_t used = 0;

    if (fd < 0)
        return -1;
    while (used + 1 < size) {
        ssize_t got = read(fd, buffer + used, size - 1 - used);

        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0) {
            int saved = errno;

            (void)close(fd);
            errno = saved;
            return -1;
        }
        if (got == 0)
            break;
        used += (size_t)got;
    }
    (void)close(fd);
    buffer[used] = '\0';
    return 0;
}

/* Does /proc/locks show an FLOCK held by `pid` on /etc/.slopuser.lock? */
static int lock_held_by(pid_t pid)
{
    struct stat lock_stat;
    char locks[8192];
    char *line;
    char *line_save = NULL;
    unsigned long long inode;

    if (pid <= 0)
        return 0;
    if (stat("/etc/.slopuser.lock", &lock_stat) != 0)
        return 0;
    inode = (unsigned long long)lock_stat.st_ino;
    if (read_proc_file("/proc/locks", locks, sizeof locks) != 0)
        return 0;
    line = strtok_r(locks, "\n", &line_save);
    while (line != NULL) {
        char *fields[8];
        char *field_save = NULL;
        char *token;
        size_t count = 0;

        token = strtok_r(line, " \t\r", &field_save);
        while (token != NULL && count < 8) {
            fields[count++] = token;
            token = strtok_r(NULL, " \t\r", &field_save);
        }
        if (count >= 6 && strcmp(fields[1], "FLOCK") == 0) {
            unsigned long long found_pid = 0;
            unsigned long long found_inode = 0;
            const char *colon = strrchr(fields[5], ':');

            if (parse_unsigned(fields[4], &found_pid) == 0 &&
                found_pid == (unsigned long long)pid && colon != NULL &&
                parse_unsigned(colon + 1, &found_inode) == 0 &&
                found_inode == inode)
                return 1;
        }
        line = strtok_r(NULL, "\n", &line_save);
    }
    return 0;
}

static int is_shadow_temp(const char *name)
{
    return strncmp(name, "shadow.tmp.", 11) == 0;
}

static int scan_temps(char *path_out, size_t path_size, long long *size_out,
                      unsigned int *uid_out, unsigned int *mode_out, int *count_out)
{
    DIR *directory = opendir("/etc");
    struct dirent *entry;
    int count = 0;

    *path_out = '\0';
    *size_out = 0;
    *uid_out = 0;
    *mode_out = 0;
    if (directory == NULL)
        return -1;
    for (;;) {
        errno = 0;
        entry = readdir(directory);
        if (entry == NULL) {
            int saved = errno;

            (void)closedir(directory);
            if (saved != 0) {
                errno = saved;
                return -1;
            }
            break;
        }
        if (!is_shadow_temp(entry->d_name))
            continue;
        count++;
        if (count == 1) {
            struct stat st;
            int length = snprintf(path_out, path_size, "/etc/%s", entry->d_name);

            if (length < 0 || (size_t)length >= path_size) {
                (void)closedir(directory);
                errno = ENAMETOOLONG;
                return -1;
            }
            if (stat(path_out, &st) == 0) {
                *size_out = (long long)st.st_size;
                *uid_out = (unsigned int)st.st_uid;
                *mode_out = (unsigned int)(st.st_mode & 07777);
            }
        }
    }
    *count_out = count;
    return 0;
}

static int file_contains(const char *path, const char *needle)
{
    int fd;
    char buffer[16384];
    size_t needle_length;
    size_t carry = 0;
    int found = 0;

    if (needle == NULL || *needle == '\0')
        return 0;
    needle_length = strlen(needle);
    fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return 0;
    for (;;) {
        ssize_t got = read(fd, buffer + carry, sizeof buffer - carry);

        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0)
            break;
        if (got == 0)
            break;
        {
            size_t total = carry + (size_t)got;
            size_t i;

            for (i = 0; i + needle_length <= total; i++) {
                if (memcmp(buffer + i, needle, needle_length) == 0) {
                    found = 1;
                    break;
                }
            }
            if (found)
                break;
            if (total >= needle_length - 1) {
                carry = needle_length - 1;
                memmove(buffer, buffer + total - carry, carry);
            } else {
                carry = total;
            }
        }
    }
    (void)close(fd);
    return found;
}

static int inspect_process(pid_t pid, unsigned long long old_inode,
                           const char *forbidden, struct inspect_info *info)
{
    char path[128];
    char buffer[1024];
    struct stat st;
    char temp_path[256];
    int length;

    memset(info, 0, sizeof *info);
    info->state = '?';
    info->temp_secret = -1;
    info->missing = pid <= 0 ? 1 : 0;
    if (pid > 0) {
        length = snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
        if (length < 0 || (size_t)length >= sizeof path ||
            read_proc_file(path, buffer, sizeof buffer) != 0) {
            info->missing = 1;
        } else {
            char *close_paren = strrchr(buffer, ')');

            if (close_paren != NULL && close_paren[1] == ' ' &&
                close_paren[2] != '\0')
                info->state = close_paren[2];
        }
        info->lock = lock_held_by(pid);
        length = snprintf(path, sizeof path, "/proc/%d/mem", (int)pid);
        if (length > 0 && (size_t)length < sizeof path) {
            int fd = open(path, O_RDONLY | O_CLOEXEC);

            if (fd >= 0) {
                info->mem_open = 1;
                (void)close(fd);
            }
        }
    }
    if (scan_temps(temp_path, sizeof temp_path, &info->temp_size,
                   &info->temp_uid, &info->temp_mode, &info->temp) != 0) {
        info->temp = -1;
    } else if (info->temp > 0) {
        int fd = open(temp_path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);

        if (fd >= 0) {
            info->temp_read = 1;
            (void)close(fd);
            if (forbidden != NULL)
                info->temp_secret = file_contains(temp_path, forbidden);
        }
    }
    if (stat("/etc/shadow", &st) == 0) {
        info->shadow_ino = (unsigned long long)st.st_ino;
        info->shadow_changed = old_inode != 0 &&
                               (unsigned long long)st.st_ino != old_inode;
    }
    return 0;
}

static int format_inspect(char *buffer, size_t size, const char *prefix,
                          const char *stage, pid_t pid,
                          unsigned long long old_inode,
                          const struct inspect_info *info)
{
    if (stage != NULL && *stage != '\0')
        return snprintf(buffer, size,
                        "passwd-lock-probe: %s stage=%s pid=%d state=%c "
                        "missing=%d lock=%d temp=%d temp_size=%lld temp_uid=%u "
                        "temp_mode=%o temp_read=%d temp_secret=%d "
                        "shadow_changed=%d old_inode=%llu shadow_ino=%llu "
                        "mem_open=%d",
                        prefix, stage, (int)pid, info->state, info->missing,
                        info->lock, info->temp, info->temp_size,
                        info->temp_uid, info->temp_mode, info->temp_read,
                        info->temp_secret, info->shadow_changed, old_inode,
                        info->shadow_ino, info->mem_open);
    return snprintf(buffer, size,
                    "passwd-lock-probe: %s pid=%d state=%c missing=%d lock=%d "
                    "temp=%d temp_size=%lld temp_uid=%u temp_mode=%o "
                    "temp_read=%d temp_secret=%d shadow_changed=%d "
                    "old_inode=%llu shadow_ino=%llu mem_open=%d",
                    prefix, (int)pid, info->state, info->missing, info->lock,
                    info->temp, info->temp_size, info->temp_uid,
                    info->temp_mode, info->temp_read, info->temp_secret,
                    info->shadow_changed, old_inode, info->shadow_ino,
                    info->mem_open);
}

static void emit_inspect(const char *prefix, const char *stage, pid_t pid,
                         unsigned long long old_inode,
                         const struct inspect_info *info)
{
    char line[768];

    if (format_inspect(line, sizeof line, prefix, stage, pid, old_inode,
                       info) < 0)
        return;
    emit("%s", line);
}

static int shadow_inode(unsigned long long *inode)
{
    struct stat st;

    if (stat("/etc/shadow", &st) != 0)
        return -1;
    *inode = (unsigned long long)st.st_ino;
    return 0;
}

static int count_temps(void)
{
    char path[256];
    long long size;
    unsigned int uid;
    unsigned int mode;
    int count = 0;

    if (scan_temps(path, sizeof path, &size, &uid, &mode, &count) != 0)
        return -1;
    return count;
}

static int command_stop(const char *stage, const char *old_password,
                        const char *new_password)
{
    struct child_io child;
    struct inspect_info info;
    struct inspect_info final_info;
    unsigned long long old_inode = 0;
    unsigned long long final_inode = 0;
    const char *attempt_old = old_password;
    int status = 0;
    int stopped = 0;
    long long deadline;
    int updated;
    int changed;
    int lock_timeout;
    int exit_code = -1;
    int signaled = 0;
    int sig = 0;
    char line[512];

    memset(&child, 0, sizeof child);
    child.in_fd = -1;
    child.out_fd = -1;
    if (strcmp(stage, "prompt") != 0 && strcmp(stage, "locked") != 0 &&
        strcmp(stage, "staged") != 0 && strcmp(stage, "renamed") != 0) {
        emit("passwd-lock-probe: error unknown stage %s", stage);
        return 2;
    }
    if (strcmp(stage, "prompt") == 0) {
        int length;

        if (shadow_inode(&old_inode) != 0) {
            emit("passwd-lock-probe: error cannot stat /etc/shadow: %s",
                 strerror(errno));
            return 1;
        }
        if (spawn_passwd(&child) != 0) {
            emit("passwd-lock-probe: error cannot start passwd: %s",
                 strerror(errno));
            return 1;
        }
        length = snprintf(line, sizeof line, "%s\n", old_password);
        if (length < 0 ||
            (size_t)length >= sizeof line ||
            child_wait_text(&child, "Current password: ", PROMPT_TIMEOUT_MS) != 1 ||
            write_all_fd(child.in_fd, line, (size_t)length) != 0) {
            emit("passwd-lock-probe: error old password prompt failed");
            (void)kill(child.pid, SIGKILL);
            (void)wait_child_end(child.pid, &status);
            return 1;
        }
        (void)snprintf(line, sizeof line, "%s\n", new_password);
        length = (int)strlen(line);
        if (child_wait_text(&child, "New password: ", PROMPT_TIMEOUT_MS) != 1 ||
            write_all_fd(child.in_fd, line, (size_t)length) != 0 ||
            child_wait_text(&child, "Retype new password: ",
                            PROMPT_TIMEOUT_MS) != 1) {
            emit("passwd-lock-probe: error new password prompts failed");
            (void)kill(child.pid, SIGKILL);
            (void)wait_child_end(child.pid, &status);
            return 1;
        }
        /* The old password is verified and the first new password is held in memory;
         * the caller stops the process at the prompt, before it takes the lock. */
        if (kill(child.pid, SIGSTOP) != 0 || !child_wait_stopped(child.pid, &status)) {
            emit("passwd-lock-probe: error could not stop at prompt");
            (void)kill(child.pid, SIGKILL);
            (void)wait_child_end(child.pid, &status);
            return 1;
        }
        stopped = 1;
        if (write_all_fd(child.in_fd, line, (size_t)length) != 0) {
            /* The retype line stays buffered for a continue to consume. */
            emit("passwd-lock-probe: error could not buffer the retype line");
        }
        (void)close(child.in_fd);
        child.in_fd = -1;
    } else {
        int attempt;

        /* A stop can miss the short stage and let passwd finish its change. Retry
         * with the new password as the old one (re-hashing the same plaintext is
         * allowed), so the caller still gets a deterministic stopped holder. */
        for (attempt = 0; attempt < 12 && !stopped; attempt++) {
            char input[512];
            int length;
            int baseline_temps;
            unsigned long long iteration = 0;
            int reaped = 0;

            if (count_temps() != 0 && strcmp(stage, "staged") == 0) {
                emit("passwd-lock-probe: error a stale temp file exists before start");
                return 1;
            }
            if (shadow_inode(&old_inode) != 0) {
                emit("passwd-lock-probe: error cannot stat /etc/shadow: %s",
                     strerror(errno));
                return 1;
            }
            baseline_temps = count_temps();
            if (baseline_temps < 0) {
                emit("passwd-lock-probe: error cannot scan /etc: %s",
                     strerror(errno));
                return 1;
            }
            if (spawn_passwd(&child) != 0) {
                emit("passwd-lock-probe: error cannot start passwd: %s",
                     strerror(errno));
                return 1;
            }
            length = snprintf(input, sizeof input, "%s\n%s\n%s\n",
                              attempt_old, new_password, new_password);
            if (length < 0 || (size_t)length >= sizeof input ||
                write_all_fd(child.in_fd, input, (size_t)length) != 0) {
                emit("passwd-lock-probe: error cannot feed passwd");
                (void)kill(child.pid, SIGKILL);
                (void)wait_child_end(child.pid, &status);
                return 1;
            }
            (void)close(child.in_fd);
            child.in_fd = -1;
            deadline = now_ms() + STAGE_TIMEOUT_MS;
            if (deadline < 0)
                deadline = 0;
            for (;;) {
                pid_t check;
                unsigned long long loop_inode = 0;
                int same;
                int loop_temps = 0;
                int loop_lock = 0;
                int ready = 0;

                iteration++;
                if (strcmp(stage, "staged") == 0) {
                    /* Only the directory scan and the signal in this loop: the
                     * temp file's window is short. Do not stop before the file
                     * has content, so the handler inspecting it sees shadow data.
                     * The stopped state classifies the stage. */
                    loop_temps = count_temps();
                    if (loop_temps > baseline_temps) {
                        char temp_path[256];
                        long long temp_size = 0;
                        unsigned int temp_uid = 0;
                        unsigned int temp_mode = 0;
                        int temp_count = 0;

                        if (scan_temps(temp_path, sizeof temp_path, &temp_size,
                                       &temp_uid, &temp_mode, &temp_count) == 0 &&
                            temp_count > baseline_temps && temp_size > 0)
                            ready = 1;
                    }
                } else if (strcmp(stage, "renamed") == 0) {
                    same = shadow_inode(&loop_inode) == 0 &&
                           loop_inode == old_inode;
                    if (!same)
                        ready = 1;
                } else {
                    same = shadow_inode(&loop_inode) == 0 &&
                           loop_inode == old_inode;
                    loop_temps = count_temps();
                    if (same && loop_temps == baseline_temps) {
                        loop_lock = lock_held_by(child.pid);
                        if (loop_lock)
                            ready = 1;
                    }
                }
                if (ready) {
                    if (kill(child.pid, SIGSTOP) == 0 &&
                        child_wait_stopped(child.pid, &status)) {
                        stopped = 1;
                    } else if (WIFEXITED(status) || WIFSIGNALED(status)) {
                        reaped = 1;
                    }
                    break;
                }
                if ((iteration & 255UL) == 0) {
                    check = waitpid(child.pid, &status, WNOHANG);
                    if (check == child.pid) {
                        reaped = 1;
                        break;
                    }
                }
                if (now_ms() > deadline)
                    break;
            }
            if (stopped)
                break;
            if (!reaped) {
                (void)kill(child.pid, SIGKILL);
                (void)wait_child_end(child.pid, &status);
            }
            child_drain_output(&child);
            (void)close(child.out_fd);
            child.out_fd = -1;
            child.in_fd = -1;
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
                strstr(child.out, "password updated for ") != NULL) {
                /* The miss let passwd finish. Its new password is now current. */
                attempt_old = new_password;
                continue;
            }
            emit("passwd-lock-probe: error stage %s not observed (status %d "
                 "exited=%d code=%d signaled=%d sig=%d updated=%d)",
                 stage, status, WIFEXITED(status) ? 1 : 0,
                 WIFEXITED(status) ? WEXITSTATUS(status) : -1,
                 WIFSIGNALED(status) ? 1 : 0,
                 WIFSIGNALED(status) ? WTERMSIG(status) : 0,
                 strstr(child.out, "password updated for ") != NULL);
            return 1;
        }
        if (!stopped) {
            emit("passwd-lock-probe: error stage %s not observed after retries",
                 stage);
            return 1;
        }
    }
    inspect_process(child.pid, old_inode, NULL, &info);
    emit_inspect("stopped", stage, child.pid, old_inode, &info);

    if (wait_child_end(child.pid, &status) != 0) {
        emit("passwd-lock-probe: error wait failed");
        return 1;
    }
    child_drain_output(&child);
    (void)close(child.out_fd);
    child.out_fd = -1;
    if (WIFEXITED(status))
        exit_code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) {
        signaled = 1;
        sig = WTERMSIG(status);
    }
    updated = strstr(child.out, "password updated for ") != NULL;
    changed = strstr(child.out, "was changed while passwd was running") != NULL;
    lock_timeout = strstr(child.out, "held the account database lock for ") != NULL;
    (void)shadow_inode(&final_inode);
    inspect_process(0, old_inode, NULL, &final_info);
    emit("passwd-lock-probe: done stage=%s exited=%d code=%d signaled=%d sig=%d "
         "lock=%d temp=%d temp_read=%d shadow_changed=%d old_inode=%llu "
         "shadow_ino=%llu updated=%d changed=%d lock_timeout=%d",
         stage, WIFEXITED(status) ? 1 : 0, exit_code, signaled, sig,
         final_info.lock, final_info.temp, final_info.temp_read,
         final_info.shadow_changed, old_inode,
         final_inode == 0 ? final_info.shadow_ino : final_inode,
         updated, changed, lock_timeout);
    return 0;
}

static int command_try_edit(const char *old_password, const char *new_password)
{
    struct child_io child;
    unsigned long long old_inode = 0;
    unsigned long long new_inode = 0;
    char input[512];
    int length;
    long long started;
    long long elapsed = 0;
    int status = 0;
    int done = 0;
    int timed_out = 0;
    int exit_code = -1;
    int signaled = 0;
    int sig = 0;
    int updated;
    int changed;
    int lock_timeout;
    int authfail;

    if (shadow_inode(&old_inode) != 0) {
        emit("passwd-lock-probe: error cannot stat /etc/shadow: %s",
             strerror(errno));
        return 1;
    }
    if (spawn_passwd(&child) != 0) {
        emit("passwd-lock-probe: error cannot start passwd: %s", strerror(errno));
        return 1;
    }
    length = snprintf(input, sizeof input, "%s\n%s\n%s\n",
                      old_password, new_password, new_password);
    if (length < 0 || (size_t)length >= sizeof input ||
        write_all_fd(child.in_fd, input, (size_t)length) != 0) {
        emit("passwd-lock-probe: error cannot feed passwd");
        (void)kill(child.pid, SIGKILL);
        (void)wait_child_end(child.pid, &status);
        return 1;
    }
    (void)close(child.in_fd);
    child.in_fd = -1;
    started = now_ms();
    if (started < 0)
        started = 0;
    for (;;) {
        struct timespec pause;
        pid_t check;

        check = waitpid(child.pid, &status, WNOHANG);
        if (check == child.pid) {
            done = 1;
            break;
        }
        if (check < 0 && errno != EINTR)
            break;
        if (now_ms() - started > EDIT_TIMEOUT_MS) {
            (void)kill(child.pid, SIGKILL);
            (void)wait_child_end(child.pid, &status);
            timed_out = 1;
            done = 1;
            break;
        }
        pause.tv_sec = 0;
        pause.tv_nsec = 10000000L;
        while (nanosleep(&pause, &pause) != 0 && errno == EINTR)
            ;
    }
    elapsed = now_ms() - started;
    child_drain_output(&child);
    (void)close(child.out_fd);
    child.out_fd = -1;
    if (done && !timed_out) {
        if (WIFEXITED(status))
            exit_code = WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) {
            signaled = 1;
            sig = WTERMSIG(status);
        }
    }
    (void)shadow_inode(&new_inode);
    updated = strstr(child.out, "password updated for ") != NULL;
    changed = strstr(child.out, "was changed while passwd was running") != NULL;
    lock_timeout = strstr(child.out, "held the account database lock for ") != NULL;
    authfail = strstr(child.out, "authentication failure") != NULL;
    emit("passwd-lock-probe: edit exited=%d code=%d signaled=%d sig=%d "
         "timed_out=%d elapsed_ms=%lld updated=%d lock_timeout=%d changed=%d "
         "authfail=%d shadow_changed=%d",
         WIFEXITED(status) ? 1 : 0, exit_code, signaled, sig, timed_out,
         elapsed, updated, lock_timeout, changed, authfail,
         old_inode != 0 && new_inode != old_inode);
    return 0;
}

struct login_result {
    int exited;
    int code;
    int signaled;
    int sig;
    int ok;
    int uid;
    int incorrect;
};

/* Run the real /bin/login (as root) on pipes with a correct password while a stopped
 * passwd holds the account lock: it must authenticate and start the user's shell. */
static void run_login_check(const char *user, const char *password,
                            struct login_result *result)
{
    struct child_io child;
    char *arguments[3];
    char input[512];
    int length;
    int status = 0;
    int done = 0;
    long long deadline;

    memset(result, 0, sizeof *result);
    arguments[0] = "login";
    arguments[1] = (char *)user;
    arguments[2] = NULL;
    if (spawn_program("/bin/login", arguments, &child) != 0) {
        result->code = -1;
        return;
    }
    length = snprintf(input, sizeof input, "%s\nid\nexit\n", password);
    if (length < 0 || (size_t)length >= sizeof input ||
        write_all_fd(child.in_fd, input, (size_t)length) != 0) {
        (void)kill(child.pid, SIGKILL);
        (void)wait_child_end(child.pid, &status);
        result->code = -1;
        return;
    }
    (void)close(child.in_fd);
    child.in_fd = -1;
    deadline = now_ms() + 30000;
    for (;;) {
        struct timespec pause;
        pid_t check = waitpid(child.pid, &status, WNOHANG);

        if (check == child.pid) {
            done = 1;
            break;
        }
        if (check < 0 && errno != EINTR)
            break;
        if (now_ms() > deadline) {
            (void)kill(child.pid, SIGKILL);
            (void)wait_child_end(child.pid, &status);
            break;
        }
        pause.tv_sec = 0;
        pause.tv_nsec = 10000000L;
        while (nanosleep(&pause, &pause) != 0 && errno == EINTR)
            ;
    }
    child_drain_output(&child);
    (void)close(child.out_fd);
    if (done) {
        if (WIFEXITED(status)) {
            result->exited = 1;
            result->code = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            result->signaled = 1;
            result->sig = WTERMSIG(status);
        }
    }
    result->uid = strstr(child.out, "uid=") != NULL;
    result->incorrect = strstr(child.out, "Login incorrect") != NULL;
    result->ok = result->exited && result->code == 0 && result->uid &&
                  !result->incorrect;
}

static int command_login_check(const char *user, const char *password)
{
    struct login_result result;

    run_login_check(user, password, &result);
    emit("passwd-lock-probe: login user=%s exited=%d code=%d signaled=%d sig=%d "
         "ok=%d uid=%d incorrect=%d",
         user, result.exited, result.code, result.signaled, result.sig,
         result.ok, result.uid, result.incorrect);
    return result.ok ? 0 : 1;
}

/*
 * Root helper for the QEMU suite: started as root before the root session logs out,
 * it waits for /tmp/root-helper.request
 * ("PID OLD_INODE FORBIDDEN LOGINUSER LOGINPASSWORD"), inspects the stopped holder
 * with root privileges (including reading its staged shadow file), runs the real
 * /bin/login with those credentials, and writes both result lines to
 * /tmp/root-helper.result for the unprivileged session to read.
 */
static int command_root_helper(void)
{
    char request[512];
    char *tokens[6];
    char *save = NULL;
    char *token;
    size_t count = 0;
    unsigned long long pid_value = 0;
    unsigned long long inode_value = 0;
    long long deadline;
    int ready = 0;
    struct inspect_info info;
    struct login_result login;
    char inspect_line[768];
    char result_text[2048];
    int length;
    int fd;

    if (geteuid() != 0) {
        emit("passwd-lock-probe: error root-helper needs root");
        return 1;
    }
    deadline = now_ms() + 240000;
    for (;;) {
        if (read_proc_file("/tmp/root-helper.request", request,
                           sizeof request) == 0) {
            char *p = request;

            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
                p++;
            if (*p != '\0') {
                ready = 1;
                memmove(request, p, strlen(p) + 1);
                break;
            }
        }
        if (now_ms() > deadline)
            break;
        {
            struct timespec pause;

            pause.tv_sec = 0;
            pause.tv_nsec = 10000000L;
            while (nanosleep(&pause, &pause) != 0 && errno == EINTR)
                ;
        }
    }
    if (!ready) {
        emit("passwd-lock-probe: error root-helper timed out waiting for a request");
        return 1;
    }
    token = strtok_r(request, " \t\r\n", &save);
    while (token != NULL && count < 6) {
        tokens[count++] = token;
        token = strtok_r(NULL, " \t\r\n", &save);
    }
    if (count != 5 || parse_unsigned(tokens[0], &pid_value) != 0 ||
        parse_unsigned(tokens[1], &inode_value) != 0 ||
        pid_value > 0x7fffffffULL) {
        emit("passwd-lock-probe: error root-helper bad request");
        return 1;
    }
    inspect_process((pid_t)pid_value, inode_value, tokens[2], &info);
    run_login_check(tokens[3], tokens[4], &login);
    if (format_inspect(inspect_line, sizeof inspect_line, "inspect", "",
                       (pid_t)pid_value, inode_value, &info) < 0)
        inspect_line[0] = '\0';
    length = snprintf(result_text, sizeof result_text,
                      "%s\n"
                      "passwd-lock-probe: login user=%s exited=%d code=%d "
                      "signaled=%d sig=%d ok=%d uid=%d incorrect=%d\n",
                      inspect_line, tokens[3], login.exited, login.code,
                      login.signaled, login.sig, login.ok, login.uid,
                      login.incorrect);
    if (length < 0 || (size_t)length >= sizeof result_text) {
        emit("passwd-lock-probe: error root-helper result too long");
        return 1;
    }
    fd = open("/tmp/root-helper.result.tmp",
              O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0 ||
        write_all_fd(fd, result_text, (size_t)length) != 0 ||
        fsync(fd) != 0 ||
        close(fd) != 0 ||
        rename("/tmp/root-helper.result.tmp", "/tmp/root-helper.result") != 0) {
        emit("passwd-lock-probe: error root-helper cannot write the result: %s",
             strerror(errno));
        return 1;
    }
    emit("passwd-lock-probe: root-helper done");
    return 0;
}

static int command_inspect(pid_t pid, unsigned long long old_inode,
                           const char *forbidden)
{
    struct inspect_info info;

    inspect_process(pid, old_inode, forbidden, &info);
    emit_inspect("inspect", "", pid, old_inode, &info);
    return 0;
}

static int command_grow_shadow(unsigned long long lines)
{
    struct stat st;
    int fd;
    char *buffer;
    size_t capacity;
    size_t used = 0;
    unsigned long long i;
    char template_line[64];
    size_t line_length;
    unsigned long long total;

    if (geteuid() != 0) {
        emit("passwd-lock-probe: error grow-shadow needs root");
        return 1;
    }
    if (lines == 0 || lines > 100000ULL) {
        emit("passwd-lock-probe: error grow-shadow line count out of range");
        return 2;
    }
    if (stat("/etc/shadow", &st) != 0) {
        emit("passwd-lock-probe: error cannot stat /etc/shadow: %s",
             strerror(errno));
        return 1;
    }
    (void)snprintf(template_line, sizeof template_line,
                   "d00000:!:19000:0:99999:7:::\n");
    line_length = strlen(template_line);
    total = (unsigned long long)st.st_size + lines * (unsigned long long)line_length;
    if (total >= SHADOW_MAX) {
        emit("passwd-lock-probe: error shadow would reach %llu bytes", total);
        return 1;
    }
    fd = open("/etc/shadow", O_WRONLY | O_APPEND | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        emit("passwd-lock-probe: error cannot open /etc/shadow: %s",
             strerror(errno));
        return 1;
    }
    capacity = 8192;
    buffer = malloc(capacity);
    if (buffer == NULL) {
        (void)close(fd);
        emit("passwd-lock-probe: error out of memory");
        return 1;
    }
    for (i = 0; i < lines; i++) {
        int length = snprintf(buffer + used, capacity - used,
                              "d%05llu:!:19000:0:99999:7:::\n", i);

        if (length < 0 || (size_t)length >= capacity - used) {
            if (write_all_fd(fd, buffer, used) != 0) {
                emit("passwd-lock-probe: error writing shadow: %s",
                     strerror(errno));
                free(buffer);
                (void)close(fd);
                return 1;
            }
            used = 0;
            length = snprintf(buffer, capacity, "d%05llu:!:19000:0:99999:7:::\n", i);
        }
        if (length < 0 || (size_t)length >= capacity) {
            free(buffer);
            (void)close(fd);
            emit("passwd-lock-probe: error line too long");
            return 1;
        }
        used += (size_t)length;
    }
    if (used > 0 && write_all_fd(fd, buffer, used) != 0) {
        emit("passwd-lock-probe: error writing shadow: %s", strerror(errno));
        free(buffer);
        (void)close(fd);
        return 1;
    }
    free(buffer);
    if (fsync(fd) != 0) {
        emit("passwd-lock-probe: error syncing shadow: %s", strerror(errno));
        (void)close(fd);
        return 1;
    }
    if (close(fd) != 0) {
        emit("passwd-lock-probe: error closing shadow: %s", strerror(errno));
        return 1;
    }
    (void)stat("/etc/shadow", &st);
    emit("passwd-lock-probe: grow lines=%llu size=%lld inode=%llu", lines,
         (long long)st.st_size, (unsigned long long)st.st_ino);
    return 0;
}

static int usage(void)
{
    (void)fprintf(stderr,
                  "usage: passwd-lock-probe stop STAGE OLD NEW\n"
                  "       passwd-lock-probe try-edit OLD NEW\n"
                  "       passwd-lock-probe inspect PID OLD_INODE [FORBIDDEN]\n"
                  "       passwd-lock-probe grow-shadow LINES\n"
                  "       passwd-lock-probe login-check USER PASSWORD\n"
                  "       passwd-lock-probe root-helper\n");
    return 2;
}

int main(int argc, char **argv)
{
    struct sigaction ignore;

    memset(&ignore, 0, sizeof ignore);
    ignore.sa_handler = SIG_IGN;
    (void)sigaction(SIGPIPE, &ignore, NULL);
    ignore.sa_handler = SIG_IGN;
    (void)sigaction(SIGHUP, &ignore, NULL);
    if (argc < 2)
        return usage();
    if (strcmp(argv[1], "stop") == 0) {
        if (argc != 5)
            return usage();
        return command_stop(argv[2], argv[3], argv[4]);
    }
    if (strcmp(argv[1], "try-edit") == 0) {
        if (argc != 4)
            return usage();
        return command_try_edit(argv[2], argv[3]);
    }
    if (strcmp(argv[1], "inspect") == 0) {
        unsigned long long pid_value = 0;
        unsigned long long inode_value = 0;

        if (argc != 4 && argc != 5)
            return usage();
        if (parse_unsigned(argv[2], &pid_value) != 0 ||
            parse_unsigned(argv[3], &inode_value) != 0 ||
            pid_value > 0x7fffffffULL)
            return usage();
        return command_inspect((pid_t)pid_value, inode_value,
                               argc == 5 ? argv[4] : NULL);
    }
    if (strcmp(argv[1], "grow-shadow") == 0) {
        unsigned long long lines = 0;

        if (argc != 3 || parse_unsigned(argv[2], &lines) != 0)
            return usage();
        return command_grow_shadow(lines);
    }
    if (strcmp(argv[1], "login-check") == 0) {
        if (argc != 4)
            return usage();
        return command_login_check(argv[2], argv[3]);
    }
    if (strcmp(argv[1], "root-helper") == 0) {
        if (argc != 2)
            return usage();
        return command_root_helper();
    }
    return usage();
}
