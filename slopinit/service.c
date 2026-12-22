/*
 * Service unit parsing and dependency ordering (D-019). Units are plain `key = value`
 * files under available/; a symlink under enabled/ selects the boot set. No shell,
 * no systemd syntax, no environment expansion.
 */

#include <dirent.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <slopuserdb.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "service.h"
#include "slopconfig.h"
#include "util.h"

static void set_error(struct service_table *table, const char *format, ...)
{
    va_list ap;

    va_start(ap, format);
    (void)vsnprintf(table->last_error, sizeof table->last_error, format, ap);
    va_end(ap);
    table->errors++;
}

static int has_suffix(const char *text, const char *suffix)
{
    size_t text_len = strlen(text);
    size_t suffix_len = strlen(suffix);

    return text_len > suffix_len &&
           strcmp(text + text_len - suffix_len, suffix) == 0;
}

static void init_service(struct service *svc, const char *name)
{
    memset(svc, 0, sizeof *svc);
    (void)snprintf(svc->name, sizeof svc->name, "%s", name);
    (void)snprintf(svc->workdir, sizeof svc->workdir, "/");
    svc->type = SERVICE_SIMPLE;
    svc->restart = RESTART_ON_FAILURE;
    svc->restart_delay_ms = 1000;
    svc->stop_timeout_ms = 5000;
    svc->start_timeout_ms = 0;
    svc->ready_timeout_ms = 30000;
    svc->console = 1;
    svc->state = SERVICE_STOPPED;
    svc->notify_fd = -1;
    svc->notify_peer = -1;
    svc->out_fd = -1;
    svc->err_fd = -1;
}

static int parse_bool(const char *value, int *result)
{
    if (strcmp(value, "yes") == 0 || strcmp(value, "true") == 0 ||
        strcmp(value, "1") == 0) {
        *result = 1;
        return 0;
    }
    if (strcmp(value, "no") == 0 || strcmp(value, "false") == 0 ||
        strcmp(value, "0") == 0) {
        *result = 0;
        return 0;
    }
    return -1;
}

static int add_dep(char deps[SLOP_DEP_MAX][SLOP_NAME_MAX], int *count,
                   const char *name)
{
    int i;

    if (!slop_valid_name(name))
        return -1;
    for (i = 0; i < *count; i++) {
        if (strcmp(deps[i], name) == 0)
            return 0;
    }
    if (*count >= SLOP_DEP_MAX)
        return -1;
    (void)snprintf(deps[*count], SLOP_NAME_MAX, "%s", name);
    (*count)++;
    return 0;
}

static int parse_deps(char deps[SLOP_DEP_MAX][SLOP_NAME_MAX], int *count,
                      char *value)
{
    char *save = NULL;
    char *token = strtok_r(value, " ,\t", &save);

    while (token != NULL) {
        if (add_dep(deps, count, token) != 0)
            return -1;
        token = strtok_r(NULL, " ,\t", &save);
    }
    return 0;
}

static int parse_seconds(const char *value, unsigned int *ms)
{
    unsigned int seconds;

    if (slop_parse_uint(value, &seconds) != 0 || seconds > 3600)
        return -1;
    *ms = seconds * 1000U;
    return 0;
}

/* Virtual terminals are tty1..tty63; tty0 is the current VT, not a stable target
 * for a service. The x86 serial ports exposed by QEMU are ttyS0..ttyS3. A leading
 * zero would name a device that does not exist. */
static int valid_tty_name(const char *name)
{
    unsigned int number;
    const char *digits;

    if (strncmp(name, "tty", 3) != 0)
        return 0;
    digits = name + 3;
    if (*digits == 'S') {
        digits++;
        if (slop_parse_uint(digits, &number) != 0)
            return 0;
        return number <= 3 && (digits[0] != '0' || digits[1] == '\0');
    }
    if (*digits == '\0' || *digits == '0')
        return 0;
    if (slop_parse_uint(digits, &number) != 0)
        return 0;
    return number >= 1 && number <= 63;
}

/* The same conservative account-name syntax as the identity database parser (D-047). */
static int valid_account_name(const char *name)
{
    size_t i;
    size_t length = strlen(name);

    if (length == 0 || length >= SLOP_ACCOUNT_MAX)
        return 0;
    if (name[0] == '-' || name[0] == '.')
        return 0;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return 0;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

/* The libc's location of a failed lookup ("/etc/passwd:3: REASON", D-077), or the
 * errno text when it has none. */
static const char *lookup_failure(char *buffer, size_t size, int error)
{
    if (slop_userdb_error(buffer, size) != 0)
        (void)snprintf(buffer, size, "%s", strerror(error));
    return buffer;
}

/* The group list's primary gid stays first; sorting the rest keeps a definition
 * comparison independent of the order of lines in /etc/group (D-052). */
static void sort_supplementary_groups(struct service *svc)
{
    int i;

    for (i = 2; i < svc->group_count; i++) {
        gid_t value = svc->groups[i];
        int j = i - 1;

        while (j >= 1 && svc->groups[j] > value) {
            svc->groups[j + 1] = svc->groups[j];
            j--;
        }
        svc->groups[j + 1] = value;
    }
}

/*
 * Resolve user/group names while the unit is loaded, before PID 1 forks anything.
 * A missing or malformed database entry is a unit error: the unit is marked failed
 * and never runs as root by accident. The passwd/group strings are copied because
 * the libc lookups return static storage that the next lookup may reuse. A lookup
 * that finds nothing leaves errno alone (POSIX, D-075), so errno is cleared first
 * to tell "no such account" from a database that cannot be read.
 */
static int resolve_identity(struct service *svc, const char *path,
                            struct service_table *table)
{
    struct passwd *pw;
    struct group *gr;
    size_t home_len;
    size_t shell_len;
    char why[320];

    if (!svc->has_user)
        return 0;
    errno = 0;
    pw = getpwnam(svc->user);
    if (pw == NULL) {
        if (errno == 0)
            set_error(table, "%s: user '%s' does not exist", path, svc->user);
        else
            set_error(table, "%s: user '%s' cannot be resolved: %s", path,
                      svc->user, lookup_failure(why, sizeof why, errno));
        svc->state = SERVICE_FAILED;
        return -1;
    }
    home_len = strlen(pw->pw_dir);
    shell_len = strlen(pw->pw_shell);
    if (home_len >= sizeof svc->home || shell_len >= sizeof svc->shell) {
        set_error(table, "%s: user '%s' has an over-long home or shell", path,
                  svc->user);
        svc->state = SERVICE_FAILED;
        return -1;
    }
    memcpy(svc->home, pw->pw_dir, home_len + 1);
    memcpy(svc->shell, pw->pw_shell, shell_len + 1);
    svc->uid = pw->pw_uid;
    svc->gid = pw->pw_gid;
    if (svc->has_group) {
        errno = 0;
        gr = getgrnam(svc->group);
        if (gr == NULL) {
            if (errno == 0)
                set_error(table, "%s: group '%s' does not exist", path, svc->group);
            else
                set_error(table, "%s: group '%s' cannot be resolved: %s", path,
                          svc->group, lookup_failure(why, sizeof why, errno));
            svc->state = SERVICE_FAILED;
            return -1;
        }
        svc->gid = gr->gr_gid;
    }
    svc->group_count = slop_getgrouplist_checked_file(
        "/etc/group", svc->user, svc->gid, svc->groups,
        sizeof svc->groups / sizeof svc->groups[0]);
    /* Preserve the per-unit failure path and its journal diagnostic (D-050). */
    if (svc->group_count < 0) {
        int error = errno;

        svc->group_error = error;
        if (slop_userdb_error(svc->group_error_reason,
                              sizeof svc->group_error_reason) != 0)
            (void)snprintf(svc->group_error_reason,
                           sizeof svc->group_error_reason, "%s", strerror(error));
    } else {
        sort_supplementary_groups(svc);
    }
    return 0;
}

struct unit_parser {
    struct service *svc;
    struct service_table *table;
    int saw_exec;
    int saw_type;
    int saw_restart;
    int saw_delay;
    int saw_stop;
    int saw_start_timeout;
    int saw_ready_timeout;
    int saw_workdir;
    int saw_user;
    int saw_group;
    int saw_console;
    int saw_tty;
};

static int parse_unit_line(void *context, const struct slop_config_entry *entry)
{
    struct unit_parser *parser = context;
    struct service *svc = parser->svc;
    struct service_table *table = parser->table;
    const char *path = entry->path;
    size_t line = entry->line;
    const char *key = entry->key;
    char *value = entry->value;

    if (strcmp(key, "description") == 0) {
        (void)snprintf(svc->description, sizeof svc->description, "%s", value);
    } else if (strcmp(key, "exec") == 0) {
        if (parser->saw_exec++) {
            set_error(table, "%s:%zu: duplicate exec", path, line);
            return 1;
        }
        if (value[0] != '/' || strlen(value) >= sizeof svc->exec) {
            set_error(table, "%s:%zu: exec must be an absolute path", path, line);
            return 1;
        }
        (void)snprintf(svc->exec, sizeof svc->exec, "%s", value);
    } else if (strcmp(key, "arg") == 0) {
        if (svc->arg_count >= SLOP_ARG_MAX) {
            set_error(table, "%s:%zu: too many args", path, line);
            return 1;
        }
        if (strlen(value) >= sizeof svc->args[0]) {
            set_error(table, "%s:%zu: arg too long", path, line);
            return 1;
        }
        (void)snprintf(svc->args[svc->arg_count], sizeof svc->args[0], "%s",
                       value);
        svc->arg_count++;
    } else if (strcmp(key, "type") == 0) {
        if (parser->saw_type++) {
            set_error(table, "%s:%zu: duplicate type", path, line);
            return 1;
        }
        if (strcmp(value, "simple") == 0)
            svc->type = SERVICE_SIMPLE;
        else if (strcmp(value, "oneshot") == 0)
            svc->type = SERVICE_ONESHOT;
        else if (strcmp(value, "notify") == 0)
            svc->type = SERVICE_NOTIFY;
        else {
            set_error(table, "%s:%zu: type must be simple, oneshot or notify",
                      path, line);
            return 1;
        }
    } else if (strcmp(key, "restart") == 0) {
        if (parser->saw_restart++) {
            set_error(table, "%s:%zu: duplicate restart", path, line);
            return 1;
        }
        if (strcmp(value, "no") == 0)
            svc->restart = RESTART_NO;
        else if (strcmp(value, "on-failure") == 0)
            svc->restart = RESTART_ON_FAILURE;
        else if (strcmp(value, "always") == 0)
            svc->restart = RESTART_ALWAYS;
        else {
            set_error(table, "%s:%zu: restart must be no, on-failure or always",
                      path, line);
            return 1;
        }
    } else if (strcmp(key, "restart_delay") == 0) {
        if (parser->saw_delay++ ||
            parse_seconds(value, &svc->restart_delay_ms) != 0) {
            set_error(table, "%s:%zu: invalid restart_delay", path, line);
            return 1;
        }
    } else if (strcmp(key, "stop_timeout") == 0) {
        if (parser->saw_stop++ ||
            parse_seconds(value, &svc->stop_timeout_ms) != 0) {
            set_error(table, "%s:%zu: invalid stop_timeout", path, line);
            return 1;
        }
    } else if (strcmp(key, "start_timeout") == 0) {
        if (parser->saw_start_timeout++ ||
            parse_seconds(value, &svc->start_timeout_ms) != 0) {
            set_error(table, "%s:%zu: invalid start_timeout", path, line);
            return 1;
        }
    } else if (strcmp(key, "ready_timeout") == 0) {
        if (parser->saw_ready_timeout++ ||
            parse_seconds(value, &svc->ready_timeout_ms) != 0 ||
            svc->ready_timeout_ms == 0) {
            /* No "wait forever": PID 1 is synchronous while a unit starts. */
            set_error(table, "%s:%zu: invalid ready_timeout", path, line);
            return 1;
        }
    } else if (strcmp(key, "workdir") == 0) {
        if (parser->saw_workdir++ || value[0] != '/' ||
            strlen(value) >= sizeof svc->workdir) {
            set_error(table, "%s:%zu: workdir must be an absolute path", path,
                      line);
            return 1;
        }
        (void)snprintf(svc->workdir, sizeof svc->workdir, "%s", value);
    } else if (strcmp(key, "user") == 0) {
        if (parser->saw_user++) {
            set_error(table, "%s:%zu: duplicate user", path, line);
            return 1;
        }
        if (!valid_account_name(value)) {
            set_error(table, "%s:%zu: invalid user name", path, line);
            return 1;
        }
        (void)snprintf(svc->user, sizeof svc->user, "%s", value);
        svc->has_user = 1;
    } else if (strcmp(key, "group") == 0) {
        if (parser->saw_group++) {
            set_error(table, "%s:%zu: duplicate group", path, line);
            return 1;
        }
        if (!valid_account_name(value)) {
            set_error(table, "%s:%zu: invalid group name", path, line);
            return 1;
        }
        (void)snprintf(svc->group, sizeof svc->group, "%s", value);
        svc->has_group = 1;
    } else if (strcmp(key, "console") == 0) {
        if (parser->saw_console++) {
            set_error(table, "%s:%zu: duplicate console", path, line);
            return 1;
        }
        if (strcmp(value, "interactive") == 0) {
            svc->console = SERVICE_CONSOLE_INTERACTIVE;
        } else if (parse_bool(value, &svc->console) != 0) {
            set_error(table, "%s:%zu: console must be yes, no or interactive",
                      path, line);
            return 1;
        }
    } else if (strcmp(key, "tty") == 0) {
        if (parser->saw_tty++) {
            set_error(table, "%s:%zu: duplicate tty", path, line);
            return 1;
        }
        if (!valid_tty_name(value)) {
            set_error(table, "%s:%zu: tty must be tty1..tty63 or ttyS0..ttyS3",
                      path, line);
            return 1;
        }
        (void)snprintf(svc->tty, sizeof svc->tty, "%s", value);
        svc->has_tty = 1;
    } else if (strcmp(key, "after") == 0) {
        if (parse_deps(svc->after, &svc->after_count, value) != 0) {
            set_error(table, "%s:%zu: invalid after list", path, line);
            return 1;
        }
    } else if (strcmp(key, "requires") == 0) {
        if (parse_deps(svc->requires, &svc->requires_count, value) != 0) {
            set_error(table, "%s:%zu: invalid requires list", path, line);
            return 1;
        }
    } else {
        set_error(table, "%s:%zu: unknown key '%s'", path, line, key);
        return 1;
    }
    return 0;
}

static int parse_unit(struct service *svc, const char *path,
                      struct service_table *table)
{
    struct unit_parser parser = {.svc = svc, .table = table};
    char error[SLOP_PATH_MAX + 128];
    int result;

    error[0] = '\0';
    result = slop_config_parse_file(path, parse_unit_line, &parser, error,
                                    sizeof error);
    if (result < 0) {
        set_error(table, "%s", error);
        return -1;
    }
    if (result > 0)
        return -1;

    if (!parser.saw_exec) {
        set_error(table, "%s: exec is required", path);
        return -1;
    }
    if (svc->type != SERVICE_SIMPLE &&
        svc->console == SERVICE_CONSOLE_INTERACTIVE) {
        /* Boot waits for a oneshot/notify unit; an interactive one would hold PID 1. */
        set_error(table, "%s: console = interactive is only valid for simple services",
                  path);
        return -1;
    }
    if (svc->has_tty && svc->console != SERVICE_CONSOLE_INTERACTIVE) {
        set_error(table, "%s: tty requires console = interactive", path);
        return -1;
    }
    if (svc->type == SERVICE_ONESHOT) {
        if (parser.saw_restart && svc->restart != RESTART_NO) {
            set_error(table, "%s: oneshot services cannot use restart other than no",
                      path);
            return -1;
        }
        svc->restart = RESTART_NO;
        if (!parser.saw_start_timeout)
            svc->start_timeout_ms = 30000;
    } else if (parser.saw_start_timeout) {
        set_error(table, "%s: start_timeout is only valid for oneshot services",
                  path);
        return -1;
    }
    if (svc->type != SERVICE_NOTIFY) {
        if (parser.saw_ready_timeout) {
            set_error(table, "%s: ready_timeout is only valid for notify services",
                      path);
            return -1;
        }
    } else if (!parser.saw_ready_timeout) {
        svc->ready_timeout_ms = 30000;
    }
    if (svc->has_group && !svc->has_user) {
        set_error(table, "%s: group requires user", path);
        return -1;
    }
    if (resolve_identity(svc, path, table) != 0)
        return -1;

    return 0;
}

void service_build_argv(struct service *svc)
{
    int i;

    svc->argv[0] = svc->exec;
    for (i = 0; i < svc->arg_count; i++)
        svc->argv[i + 1] = svc->args[i];
    svc->argv[svc->arg_count + 1] = NULL;
}

static int add_unit(struct service_table *table, const char *name,
                    const char *path)
{
    struct service *svc;

    if (table->count >= SLOP_MAX_SERVICES) {
        set_error(table, "too many services (max %d)", SLOP_MAX_SERVICES);
        return -1;
    }
    if (service_find(table, name) >= 0) {
        set_error(table, "%s: duplicate service name", path);
        return -1;
    }
    svc = &table->services[table->count++];
    init_service(svc, name);
    if (parse_unit(svc, path, table) != 0) {
        svc->config_error = 1;
        return -1;
    }
    return 0;
}

static int load_available(struct service_table *table, const char *directory)
{
    DIR *dir;
    struct dirent *entry;

    dir = opendir(directory);
    if (dir == NULL) {
        if (errno == ENOENT)
            return 0;
        set_error(table, "%s: cannot open: errno %d", directory, errno);
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char name[SLOP_NAME_MAX];
        char path[SLOP_PATH_MAX];
        size_t len;

        if (entry->d_name[0] == '.')
            continue;
        if (!has_suffix(entry->d_name, ".conf"))
            continue;
        len = strlen(entry->d_name) - 5;
        if (len == 0 || len >= sizeof name) {
            set_error(table, "%s: invalid unit file name", entry->d_name);
            continue;
        }
        memcpy(name, entry->d_name, len);
        name[len] = '\0';
        if (!slop_valid_name(name)) {
            set_error(table, "%s: invalid service name", name);
            continue;
        }
        if (snprintf(path, sizeof path, "%s/%s", directory, entry->d_name) >=
            (int)sizeof path) {
            set_error(table, "%s: path too long", entry->d_name);
            continue;
        }
        if (add_unit(table, name, path) != 0)
            continue;
    }
    (void)closedir(dir);
    return 0;
}

static void sort_units(struct service_table *table)
{
    int i;

    for (i = 1; i < table->count; i++) {
        struct service current = table->services[i];
        int j = i - 1;

        while (j >= 0 && strcmp(table->services[j].name, current.name) > 0) {
            table->services[j + 1] = table->services[j];
            j--;
        }
        table->services[j + 1] = current;
    }
}

void service_sort(struct service_table *table)
{
    sort_units(table);
}

static int load_enabled(struct service_table *table, const char *directory)
{
    DIR *dir;
    struct dirent *entry;

    dir = opendir(directory);
    if (dir == NULL) {
        if (errno == ENOENT)
            return 0;
        set_error(table, "%s: cannot open: errno %d", directory, errno);
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char name[SLOP_NAME_MAX];
        char path[SLOP_PATH_MAX];
        char target[SLOP_PATH_MAX];
        char expected[SLOP_PATH_MAX];
        struct stat st;
        ssize_t len;
        size_t name_len;
        int index;

        if (entry->d_name[0] == '.')
            continue;
        if (!has_suffix(entry->d_name, ".conf"))
            continue;
        name_len = strlen(entry->d_name) - 5;
        if (name_len == 0 || name_len >= sizeof name) {
            set_error(table, "%s: invalid enabled unit name", entry->d_name);
            continue;
        }
        memcpy(name, entry->d_name, name_len);
        name[name_len] = '\0';
        index = service_find(table, name);
        if (index < 0) {
            set_error(table, "%s: enabled unit has no available definition", name);
            continue;
        }
        if (snprintf(path, sizeof path, "%s/%s", directory, entry->d_name) >=
            (int)sizeof path) {
            set_error(table, "%s: enabled path too long", name);
            continue;
        }
        if (lstat(path, &st) != 0 || !S_ISLNK(st.st_mode)) {
            set_error(table, "%s: enabled entry is not a symlink", path);
            continue;
        }
        len = readlink(path, target, sizeof target - 1);
        if (len < 0 || (size_t)len >= sizeof target - 1) {
            set_error(table, "%s: cannot read the enabled symlink", path);
            continue;
        }
        target[len] = '\0';
        (void)snprintf(expected, sizeof expected, "../available/%s.conf", name);
        if (strcmp(target, expected) == 0) {
            table->services[index].enabled = 1;
        } else {
            set_error(table, "%s: symlink must point at ../available/%s.conf",
                      path, name);
        }
    }
    (void)closedir(dir);
    return 0;
}

/* Two enabled interactive units must not fight over one terminal. The active console
 * of a unit without `tty` is resolved only at start time, so this check covers the
 * explicit `tty` values; the default images use either none or one each. */
static void check_duplicate_ttys(struct service_table *table)
{
    int i;
    int j;

    for (i = 0; i < table->count; i++) {
        struct service *first = &table->services[i];

        if (!first->enabled || first->config_error ||
            first->console != SERVICE_CONSOLE_INTERACTIVE || !first->has_tty)
            continue;
        for (j = i + 1; j < table->count; j++) {
            struct service *second = &table->services[j];

            if (second->enabled && !second->config_error &&
                second->console == SERVICE_CONSOLE_INTERACTIVE && second->has_tty &&
                strcmp(first->tty, second->tty) == 0) {
                second->config_error = 1;
                set_error(table, "%s: tty %s is already used by enabled unit %s",
                          second->name, second->tty, first->name);
            }
        }
    }
}

int service_load(struct service_table *table, const char *available,
                 const char *enabled)
{
    int i;
    int result = 0;

    memset(table, 0, sizeof *table);
    if (load_available(table, available) != 0)
        result = -1;
    sort_units(table);
    for (i = 0; i < table->count; i++)
        service_build_argv(&table->services[i]);
    if (load_enabled(table, enabled) != 0)
        result = -1;
    check_duplicate_ttys(table);
    return result == 0 ? table->count : -1;
}

int service_find(const struct service_table *table, const char *name)
{
    int i;

    for (i = 0; i < table->count; i++) {
        if (strcmp(table->services[i].name, name) == 0)
            return i;
    }
    return -1;
}

static int dependency_count(const struct service *svc, const char *name)
{
    int count = 0;
    int i;

    for (i = 0; i < svc->after_count; i++) {
        if (strcmp(svc->after[i], name) == 0)
            count++;
    }
    for (i = 0; i < svc->requires_count; i++) {
        if (strcmp(svc->requires[i], name) == 0)
            count++;
    }
    return count;
}

int service_order(struct service_table *table, int *order, int max)
{
    int indegree[SLOP_MAX_SERVICES];
    int used[SLOP_MAX_SERVICES];
    int count = 0;
    int i;

    if (table->count > SLOP_MAX_SERVICES || table->count > max)
        return -1;
    memset(indegree, 0, sizeof indegree);
    memset(used, 0, sizeof used);

    for (i = 0; i < table->count; i++) {
        struct service *svc = &table->services[i];
        int d;

        svc->cycle = 0;
        for (d = 0; d < svc->after_count; d++) {
            if (service_find(table, svc->after[d]) < 0) {
                set_error(table, "%s: after refers to unknown service '%s'",
                          svc->name, svc->after[d]);
                svc->config_error = 1;
            } else {
                indegree[i]++;
            }
        }
        for (d = 0; d < svc->requires_count; d++) {
            if (service_find(table, svc->requires[d]) < 0) {
                set_error(table, "%s: requires refers to unknown service '%s'",
                          svc->name, svc->requires[d]);
                svc->config_error = 1;
            } else {
                indegree[i]++;
            }
        }
    }

    for (;;) {
        int pick = -1;

        for (i = 0; i < table->count; i++) {
            if (!used[i] && indegree[i] == 0 && !table->services[i].cycle) {
                pick = i;
                break;
            }
        }
        if (pick < 0)
            break;
        used[pick] = 1;
        order[count++] = pick;
        for (i = 0; i < table->count; i++) {
            if (!used[i])
                indegree[i] -= dependency_count(&table->services[i],
                                                table->services[pick].name);
        }
    }

    if (count < table->count) {
        for (i = 0; i < table->count; i++) {
            if (!used[i]) {
                table->services[i].cycle = 1;
                table->services[i].config_error = 1;
                set_error(table, "%s: dependency cycle", table->services[i].name);
            }
        }
    }
    return count;
}

int service_is_active(const struct service *svc)
{
    if (svc->pid > 0)
        return 1;
    return svc->state == SERVICE_RUNNING || svc->state == SERVICE_STARTING ||
           svc->state == SERVICE_STOPPING || svc->state == SERVICE_RESTARTING;
}

static int deps_equal(const char a[SLOP_DEP_MAX][SLOP_NAME_MAX], int a_count,
                      const char b[SLOP_DEP_MAX][SLOP_NAME_MAX], int b_count)
{
    int i;

    if (a_count != b_count)
        return 0;
    for (i = 0; i < a_count; i++) {
        if (strcmp(a[i], b[i]) != 0)
            return 0;
    }
    return 1;
}

int service_definition_equal(const struct service *a, const struct service *b)
{
    int i;

    if (strcmp(a->name, b->name) != 0 ||
        strcmp(a->description, b->description) != 0 ||
        strcmp(a->exec, b->exec) != 0 ||
        strcmp(a->workdir, b->workdir) != 0 ||
        a->has_user != b->has_user ||
        (a->has_user &&
         (strcmp(a->user, b->user) != 0 ||
          strcmp(a->home, b->home) != 0 ||
          strcmp(a->shell, b->shell) != 0)) ||
        a->has_group != b->has_group ||
        (a->has_group && strcmp(a->group, b->group) != 0) ||
        a->uid != b->uid || a->gid != b->gid ||
        a->group_error != b->group_error || a->group_count != b->group_count ||
        (a->group_count > 0 && memcmp(a->groups, b->groups,
                                      (size_t)a->group_count * sizeof(gid_t)) != 0) ||
        a->type != b->type || a->restart != b->restart ||
        a->restart_delay_ms != b->restart_delay_ms ||
        a->stop_timeout_ms != b->stop_timeout_ms ||
        a->start_timeout_ms != b->start_timeout_ms ||
        a->ready_timeout_ms != b->ready_timeout_ms ||
        a->console != b->console || a->has_tty != b->has_tty ||
        (a->has_tty && strcmp(a->tty, b->tty) != 0) ||
        a->config_error != b->config_error || a->cycle != b->cycle ||
        a->arg_count != b->arg_count)
        return 0;
    for (i = 0; i < a->arg_count; i++) {
        if (strcmp(a->args[i], b->args[i]) != 0)
            return 0;
    }
    return deps_equal(a->after, a->after_count, b->after, b->after_count) &&
           deps_equal(a->requires, a->requires_count, b->requires,
                      b->requires_count);
}

const char *service_state_name(enum service_state state)
{
    switch (state) {
    case SERVICE_STOPPED:
        return "stopped";
    case SERVICE_STARTING:
        return "starting";
    case SERVICE_RUNNING:
        return "running";
    case SERVICE_STOPPING:
        return "stopping";
    case SERVICE_EXITED:
        return "exited";
    case SERVICE_FAILED:
        return "failed";
    case SERVICE_RESTARTING:
        return "restarting";
    }
    return "unknown";
}
