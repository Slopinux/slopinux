/*
 * Host unit tests for the slopinit unit parser and dependency ordering (D-019).
 * Run in a fresh directory: the test creates its own available/ and enabled/ trees.
 */

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "reload.h"
#include "service.h"
#include "supervise.h"

#define AVAILABLE "slopinit-unit-available"
#define ENABLED "slopinit-unit-enabled"

static int failures;
static int checks;

static void check(int condition, const char *what)
{
    checks++;
    if (condition) {
        (void)printf("slopinit-test: PASS: %s\n", what);
    } else {
        failures++;
        (void)fprintf(stderr, "slopinit-test: FAIL: %s\n", what);
    }
}

static void write_text(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);

    if (fd < 0) {
        (void)fprintf(stderr, "slopinit-test: cannot create %s: errno %d\n",
                      path, errno);
        return;
    }
    if (write(fd, text, strlen(text)) != (ssize_t)strlen(text))
        (void)fprintf(stderr, "slopinit-test: cannot write %s\n", path);
    (void)close(fd);
}

static void clear_tree(void)
{
    static const char *const names[] = {
        AVAILABLE "/alpha.conf", AVAILABLE "/beta.conf", AVAILABLE "/gamma.conf",
        AVAILABLE "/bad.conf", AVAILABLE "/cycle-a.conf", AVAILABLE "/cycle-b.conf",
        AVAILABLE "/missing.conf", AVAILABLE "/oneshot-restart.conf",
        AVAILABLE "/simple-timeout.conf", AVAILABLE "/oneshot-console.conf",
        AVAILABLE "/bad-console.conf", AVAILABLE "/root-user.conf",
        AVAILABLE "/root-user-only.conf", AVAILABLE "/missing-user.conf",
        AVAILABLE "/missing-group.conf", AVAILABLE "/group-only.conf",
        AVAILABLE "/duplicate-user.conf", AVAILABLE "/duplicate-group.conf",
        AVAILABLE "/bad-user.conf", AVAILABLE "/bad-group.conf",
        AVAILABLE "/long-user.conf", AVAILABLE "/syntax.conf",
        AVAILABLE "/duplicate-exec.conf", AVAILABLE "/crlf.conf",
        AVAILABLE "/notify.conf", AVAILABLE "/notify-default.conf",
        AVAILABLE "/ready-simple.conf", AVAILABLE "/notify-bad.conf",
        AVAILABLE "/notify-dup.conf", AVAILABLE "/notify-zero.conf",
        AVAILABLE "/notify-interactive.conf",
        AVAILABLE "/notify-start-timeout.conf", AVAILABLE "/type-bad.conf",
        AVAILABLE "/same.conf",
        AVAILABLE "/tty-valid.conf", AVAILABLE "/tty-last.conf",
        AVAILABLE "/tty-no-console.conf", AVAILABLE "/tty-zero.conf",
        AVAILABLE "/tty-high.conf", AVAILABLE "/tty-serial-valid.conf",
        AVAILABLE "/tty-serial-high.conf", AVAILABLE "/tty-serial-zero.conf",
        AVAILABLE "/tty-empty.conf", AVAILABLE "/tty-dup.conf",
        AVAILABLE "/tty-console-no.conf",
        AVAILABLE "/tty-conflict-a.conf", AVAILABLE "/tty-conflict-b.conf",
        AVAILABLE "/tty-conflict-c.conf",
        AVAILABLE "/keep.conf", AVAILABLE "/change.conf", AVAILABLE "/drop.conf",
        AVAILABLE "/disable.conf", AVAILABLE "/dependent.conf",
        AVAILABLE "/dependent2.conf", AVAILABLE "/gone.conf",
        AVAILABLE "/enable-me.conf", AVAILABLE "/newunit.conf",
        ENABLED "/alpha.conf", ENABLED "/beta.conf", ENABLED "/gamma.conf",
        ENABLED "/tty-conflict-a.conf", ENABLED "/tty-conflict-b.conf",
        ENABLED "/tty-conflict-c.conf",
        ENABLED "/notify.conf", ENABLED "/notify-default.conf",
        ENABLED "/same.conf", ENABLED "/keep.conf", ENABLED "/change.conf",
        ENABLED "/drop.conf", ENABLED "/disable.conf", ENABLED "/dependent.conf",
        ENABLED "/dependent2.conf", ENABLED "/gone.conf",
        ENABLED "/enable-me.conf", ENABLED "/newunit.conf"
    };
    size_t i;

    for (i = 0; i < sizeof names / sizeof names[0]; i++)
        (void)unlink(names[i]);
    (void)rmdir(AVAILABLE);
    (void)rmdir(ENABLED);
}

static void make_tree(void)
{
    (void)mkdir(AVAILABLE, 0755);
    (void)mkdir(ENABLED, 0755);
}

static void link_unit(const char *name)
{
    char target[128];
    char path[128];

    (void)snprintf(target, sizeof target, "../available/%s.conf", name);
    (void)snprintf(path, sizeof path, "%s/%s.conf", ENABLED, name);
    (void)unlink(path);
    if (symlink(target, path) != 0)
        (void)fprintf(stderr, "slopinit-test: symlink %s failed: errno %d\n",
                      path, errno);
}

static void test_valid_units(void)
{
    struct service_table table;
    int order[SLOP_MAX_SERVICES];
    int count;
    int index;

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/alpha.conf",
               "# alpha\n"
               "description = Alpha service\n"
               "exec = /bin/alpha\n"
               "arg = --one\n"
               "arg = two words\n"
               "type = simple\n"
               "restart = always\n"
               "restart_delay = 2\n"
               "stop_timeout = 7\n"
               "after = beta\n"
               "requires = beta\n"
               "console = no\n");
    write_text(AVAILABLE "/beta.conf",
               "exec = /bin/beta\n"
               "type = oneshot\n"
               "start_timeout = 3\n");
    link_unit("alpha");
    link_unit("beta");

    count = service_load(&table, AVAILABLE, ENABLED);
    check(count == 2, "two units load");
    check(table.errors == 0, "valid units have no errors");
    check(strcmp(table.services[0].name, "alpha") == 0, "units are sorted (alpha)");
    check(strcmp(table.services[1].name, "beta") == 0, "units are sorted (beta)");

    index = service_find(&table, "alpha");
    check(index == 0, "service_find finds alpha");
    if (index >= 0) {
        struct service *svc = &table.services[index];

        check(svc->enabled == 1, "alpha is enabled by its symlink");
        check(strcmp(svc->description, "Alpha service") == 0,
              "description is parsed");
        check(strcmp(svc->exec, "/bin/alpha") == 0, "exec is parsed");
        check(svc->arg_count == 2, "two args are parsed");
        check(strcmp(svc->args[1], "two words") == 0,
              "an arg keeps its spaces");
        check(svc->argv[0] == svc->exec && svc->argv[1] == svc->args[0] &&
                  svc->argv[3] == NULL,
              "argv is built from exec and args");
        check(svc->type == SERVICE_SIMPLE, "simple type");
        check(svc->restart == RESTART_ALWAYS, "restart policy");
        check(svc->restart_delay_ms == 2000, "restart_delay seconds to ms");
        check(svc->stop_timeout_ms == 7000, "stop_timeout seconds to ms");
        check(svc->after_count == 1 && strcmp(svc->after[0], "beta") == 0,
              "after is parsed");
        check(svc->requires_count == 1 &&
                  strcmp(svc->requires[0], "beta") == 0,
              "requires is parsed");
        check(svc->console == 0, "console=no is parsed");
    }
    index = service_find(&table, "beta");
    if (index >= 0) {
        check(table.services[index].type == SERVICE_ONESHOT, "oneshot type");
        check(table.services[index].restart == RESTART_NO,
              "oneshot defaults to restart=no");
        check(table.services[index].start_timeout_ms == 3000,
              "start_timeout seconds to ms");
    }

    count = service_order(&table, order, SLOP_MAX_SERVICES);
    check(count == 2, "both units order");
    check(service_find(&table, table.services[order[0]].name) >= 0 &&
              strcmp(table.services[order[0]].name, "beta") == 0,
          "requires/after puts beta before alpha");
    check(strcmp(table.services[order[1]].name, "alpha") == 0,
          "alpha comes second");
}

static void test_disabled_and_invalid(void)
{
    struct service_table table;
    int count;
    int index;

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/alpha.conf",
               "exec = /bin/alpha\n");
    write_text(AVAILABLE "/gamma.conf",
               "exec = /bin/gamma\n");
    write_text(AVAILABLE "/bad.conf",
               "exec = relative/path\n");
    write_text(AVAILABLE "/missing.conf",
               "exec = /bin/missing\n"
               "requires = nowhere\n");
    write_text(AVAILABLE "/oneshot-restart.conf",
               "exec = /bin/oneshot\n"
               "type = oneshot\n"
               "restart = always\n");
    write_text(AVAILABLE "/simple-timeout.conf",
               "exec = /bin/simple\n"
               "type = simple\n"
               "start_timeout = 1\n");
    write_text(AVAILABLE "/oneshot-console.conf",
               "exec = /bin/oneshot\n"
               "type = oneshot\n"
               "console = interactive\n");
    write_text(AVAILABLE "/bad-console.conf",
               "exec = /bin/simple\n"
               "console = maybe\n");
    link_unit("alpha");

    count = service_load(&table, AVAILABLE, ENABLED);
    check(count == 8, "all available units load, even invalid ones");
    {
        int order[SLOP_MAX_SERVICES];

        (void)service_order(&table, order, SLOP_MAX_SERVICES);
    }
    check(table.errors >= 6, "invalid units are reported");
    index = service_find(&table, "alpha");
    check(index >= 0 && table.services[index].enabled == 1, "alpha enabled");
    index = service_find(&table, "gamma");
    check(index >= 0 && table.services[index].enabled == 0, "gamma disabled");
    index = service_find(&table, "bad");
    check(index >= 0 && table.services[index].config_error == 1,
          "a relative exec marks the unit invalid");
    index = service_find(&table, "missing");
    check(index >= 0 && table.services[index].config_error == 1,
          "an unknown requires marks the unit invalid");
    index = service_find(&table, "oneshot-restart");
    check(index >= 0 && table.services[index].config_error == 1,
          "a oneshot with restart=always is invalid");
    index = service_find(&table, "simple-timeout");
    check(index >= 0 && table.services[index].config_error == 1,
          "start_timeout on a simple unit is invalid");
    index = service_find(&table, "oneshot-console");
    check(index >= 0 && table.services[index].config_error == 1,
          "console=interactive on a oneshot is invalid");
    index = service_find(&table, "bad-console");
    check(index >= 0 && table.services[index].config_error == 1,
          "an unknown console value is invalid");

    /* A broken enabled link must not enable the unit. */
    clear_tree();
    make_tree();
    write_text(AVAILABLE "/alpha.conf", "exec = /bin/alpha\n");
    write_text(AVAILABLE "/beta.conf", "exec = /bin/beta\n");
    (void)symlink("../available/beta.conf", ENABLED "/alpha.conf");
    count = service_load(&table, AVAILABLE, ENABLED);
    check(count == 2, "broken enabled link still loads available units");
    index = service_find(&table, "alpha");
    check(index >= 0 && table.services[index].enabled == 0,
          "a wrong enabled target does not enable the unit");
    check(table.errors > 0, "a wrong enabled target is reported");

    /* A cycle is detected and excluded from the order. */
    clear_tree();
    make_tree();
    write_text(AVAILABLE "/cycle-a.conf",
               "exec = /bin/a\n"
               "after = cycle-b\n");
    write_text(AVAILABLE "/cycle-b.conf",
               "exec = /bin/b\n"
               "after = cycle-a\n");
    count = service_load(&table, AVAILABLE, ENABLED);
    check(count == 2, "cycle units load");
    {
        int order[SLOP_MAX_SERVICES];
        int ordered = service_order(&table, order, SLOP_MAX_SERVICES);

        check(ordered == 0, "a two-unit cycle has no order");
        check(table.services[0].cycle == 1 && table.services[1].cycle == 1,
              "every unit in the cycle is marked");
        check(table.errors > 0, "the cycle is reported");
    }
}

static void test_service_identity(void)
{
    struct service_table table;
    struct passwd *root;
    struct group *root_group;
    char long_text[512];
    int count;
    int index;

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/root-user.conf",
               "exec = /bin/true\n"
               "group = root\n"
               "user = root\n");
    write_text(AVAILABLE "/root-user-only.conf",
               "exec = /bin/true\n"
               "user = root\n");
    write_text(AVAILABLE "/missing-user.conf",
               "exec = /bin/true\n"
               "user = slopinit-no-such-user\n");
    write_text(AVAILABLE "/missing-group.conf",
               "exec = /bin/true\n"
               "user = root\n"
               "group = slopinit-no-such-group\n");
    write_text(AVAILABLE "/group-only.conf",
               "exec = /bin/true\n"
               "group = root\n");
    write_text(AVAILABLE "/duplicate-user.conf",
               "exec = /bin/true\n"
               "user = root\n"
               "user = root\n");
    write_text(AVAILABLE "/duplicate-group.conf",
               "exec = /bin/true\n"
               "user = root\n"
               "group = root\n"
               "group = root\n");
    write_text(AVAILABLE "/bad-user.conf",
               "exec = /bin/true\n"
               "user = bad/name\n");
    write_text(AVAILABLE "/bad-group.conf",
               "exec = /bin/true\n"
               "user = root\n"
               "group = -bad\n");
    (void)snprintf(long_text, sizeof long_text,
                   "exec = /bin/true\nuser = %0*d\n", 300, 0);
    write_text(AVAILABLE "/long-user.conf", long_text);

    count = service_load(&table, AVAILABLE, ENABLED);
    check(count == 10, "identity units load");
    check(table.errors == 8, "eight invalid identity units are reported");
    root = getpwnam("root");
    root_group = getgrnam("root");
    check(root != NULL && root_group != NULL,
          "the host identity databases have root");

    index = service_find(&table, "root-user");
    check(index >= 0 && table.services[index].config_error == 0 &&
              table.services[index].has_user == 1 &&
              table.services[index].has_group == 1,
          "user and group keys are parsed");
    if (index >= 0 && root != NULL && root_group != NULL) {
        struct service *svc = &table.services[index];

        check(strcmp(svc->user, "root") == 0 && strcmp(svc->group, "root") == 0,
              "user and group names are kept");
        check(svc->uid == root->pw_uid && svc->gid == root_group->gr_gid,
              "user and group resolve to numeric ids");
        check(strcmp(svc->home, root->pw_dir) == 0 &&
                  strcmp(svc->shell, root->pw_shell) == 0,
              "home and shell come from the passwd entry");
    }
    index = service_find(&table, "root-user-only");
    check(index >= 0 && table.services[index].config_error == 0 &&
              table.services[index].has_user == 1 &&
              table.services[index].has_group == 0,
          "user without group is valid");
    if (index >= 0 && root != NULL)
        check(table.services[index].gid == root->pw_gid,
              "user without group uses the passwd gid");

    index = service_find(&table, "missing-user");
    check(index >= 0 && table.services[index].config_error == 1 &&
              table.services[index].state == SERVICE_FAILED,
          "a missing user marks the unit failed");
    index = service_find(&table, "missing-group");
    check(index >= 0 && table.services[index].config_error == 1 &&
              table.services[index].state == SERVICE_FAILED,
          "a missing group marks the unit failed");
    index = service_find(&table, "group-only");
    check(index >= 0 && table.services[index].config_error == 1,
          "group without user is invalid");
    index = service_find(&table, "duplicate-user");
    check(index >= 0 && table.services[index].config_error == 1,
          "duplicate user is invalid");
    index = service_find(&table, "duplicate-group");
    check(index >= 0 && table.services[index].config_error == 1,
          "duplicate group is invalid");
    index = service_find(&table, "bad-user");
    check(index >= 0 && table.services[index].config_error == 1,
          "a user name with a slash is invalid");
    index = service_find(&table, "bad-group");
    check(index >= 0 && table.services[index].config_error == 1,
          "a group name starting with '-' is invalid");
    index = service_find(&table, "long-user");
    check(index >= 0 && table.services[index].config_error == 1,
          "a user name over 256 bytes is invalid");
}

static void test_interactive_console(void)
{
    struct service_table table;
    int index;

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/gamma.conf",
               "exec = /bin/slopsh\n"
               "restart = always\n"
               "console = interactive\n");
    (void)service_load(&table, AVAILABLE, ENABLED);
    index = service_find(&table, "gamma");
    check(index >= 0 && table.services[index].console == SERVICE_CONSOLE_INTERACTIVE &&
              table.services[index].config_error == 0 && table.errors == 0,
          "console=interactive is parsed for a simple unit");
}

static void test_tty_units(void)
{
    struct service_table table;
    int count;
    int index;

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/tty-valid.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = tty1\n");
    write_text(AVAILABLE "/tty-last.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = tty63\n");
    write_text(AVAILABLE "/tty-no-console.conf",
               "exec = /bin/console\n"
               "tty = tty1\n");
    write_text(AVAILABLE "/tty-zero.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = tty0\n");
    write_text(AVAILABLE "/tty-high.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = tty64\n");
    write_text(AVAILABLE "/tty-serial-valid.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = ttyS0\n");
    write_text(AVAILABLE "/tty-serial-high.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = ttyS4\n");
    write_text(AVAILABLE "/tty-serial-zero.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = ttyS00\n");
    write_text(AVAILABLE "/tty-empty.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty =\n");
    write_text(AVAILABLE "/tty-dup.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = tty1\n"
               "tty = tty2\n");
    write_text(AVAILABLE "/tty-console-no.conf",
               "exec = /bin/console\n"
               "console = no\n"
               "tty = tty1\n");

    count = service_load(&table, AVAILABLE, ENABLED);
    check(count == 11, "all tty test units load, even invalid ones");
    check(table.errors == 8, "every invalid tty unit is reported");

    index = service_find(&table, "tty-valid");
    check(index >= 0 && table.services[index].config_error == 0 &&
              table.services[index].has_tty == 1 &&
              strcmp(table.services[index].tty, "tty1") == 0 &&
              table.services[index].console == SERVICE_CONSOLE_INTERACTIVE,
          "console=interactive with tty=tty1 is valid");
    index = service_find(&table, "tty-last");
    check(index >= 0 && table.services[index].config_error == 0 &&
              strcmp(table.services[index].tty, "tty63") == 0,
          "tty=tty63 is the highest valid virtual terminal");
    index = service_find(&table, "tty-no-console");
    check(index >= 0 && table.services[index].config_error == 1,
          "tty without console=interactive is invalid");
    index = service_find(&table, "tty-zero");
    check(index >= 0 && table.services[index].config_error == 1,
          "tty=tty0 is invalid");
    index = service_find(&table, "tty-high");
    check(index >= 0 && table.services[index].config_error == 1,
          "tty=tty64 is invalid");
    index = service_find(&table, "tty-serial-valid");
    check(index >= 0 && table.services[index].config_error == 0 &&
              table.services[index].has_tty == 1 &&
              strcmp(table.services[index].tty, "ttyS0") == 0,
          "tty=ttyS0 is a valid serial terminal");
    index = service_find(&table, "tty-serial-high");
    check(index >= 0 && table.services[index].config_error == 1,
          "tty=ttyS4 is invalid");
    index = service_find(&table, "tty-serial-zero");
    check(index >= 0 && table.services[index].config_error == 1,
          "tty=ttyS00 is invalid");
    index = service_find(&table, "tty-empty");
    check(index >= 0 && table.services[index].config_error == 1,
          "an empty tty is invalid");
    index = service_find(&table, "tty-dup");
    check(index >= 0 && table.services[index].config_error == 1,
          "a duplicate tty is invalid");
    index = service_find(&table, "tty-console-no");
    check(index >= 0 && table.services[index].config_error == 1,
          "tty with console=no is invalid");
}

static void test_tty_conflicts(void)
{
    struct service_table table;
    int index;

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/tty-conflict-a.conf",
               "exec = /bin/console-a\n"
               "console = interactive\n"
               "tty = tty1\n");
    write_text(AVAILABLE "/tty-conflict-b.conf",
               "exec = /bin/console-b\n"
               "console = interactive\n"
               "tty = tty1\n");
    write_text(AVAILABLE "/tty-conflict-c.conf",
               "exec = /bin/console-c\n"
               "console = interactive\n"
               "tty = tty2\n");
    link_unit("tty-conflict-a");
    link_unit("tty-conflict-b");
    (void)service_load(&table, AVAILABLE, ENABLED);
    index = service_find(&table, "tty-conflict-a");
    check(index >= 0 && table.services[index].config_error == 0,
          "the first unit keeps its explicit tty");
    index = service_find(&table, "tty-conflict-b");
    check(index >= 0 && table.services[index].config_error == 1,
          "a second enabled unit with the same tty is rejected");
    check(table.errors == 1, "the duplicate tty is one configuration error");

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/tty-conflict-a.conf",
               "exec = /bin/console-a\n"
               "console = interactive\n"
               "tty = tty1\n");
    write_text(AVAILABLE "/tty-conflict-c.conf",
               "exec = /bin/console-c\n"
               "console = interactive\n"
               "tty = tty2\n");
    link_unit("tty-conflict-a");
    link_unit("tty-conflict-c");
    (void)service_load(&table, AVAILABLE, ENABLED);
    index = service_find(&table, "tty-conflict-a");
    check(index >= 0 && table.services[index].config_error == 0,
          "different explicit ttys are allowed (first)");
    index = service_find(&table, "tty-conflict-c");
    check(index >= 0 && table.services[index].config_error == 0,
          "different explicit ttys are allowed (second)");
    check(table.errors == 0, "different explicit ttys have no errors");

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/tty-conflict-a.conf",
               "exec = /bin/console-a\n"
               "console = interactive\n"
               "tty = tty1\n");
    write_text(AVAILABLE "/tty-conflict-b.conf",
               "exec = /bin/console-b\n"
               "console = interactive\n"
               "tty = tty1\n");
    link_unit("tty-conflict-a");
    (void)service_load(&table, AVAILABLE, ENABLED);
    index = service_find(&table, "tty-conflict-b");
    check(index >= 0 && table.services[index].config_error == 0,
          "a disabled duplicate tty is ignored");
}

static void test_unit_diagnostics(void)
{
    struct service_table table;
    int index;

    /* The shared parser reports syntax errors as file:line. */
    clear_tree();
    make_tree();
    write_text(AVAILABLE "/syntax.conf", "exec = /bin/syntax\nnot a pair\n");
    (void)service_load(&table, AVAILABLE, ENABLED);
    index = service_find(&table, "syntax");
    check(index >= 0 && table.services[index].config_error == 1,
          "a line without = marks the unit invalid");
    check(strstr(table.last_error, "syntax.conf:2: expected key = value") != NULL,
          "a unit syntax error has file:line");

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/duplicate-exec.conf",
               "exec = /bin/one\nexec = /bin/two\n");
    (void)service_load(&table, AVAILABLE, ENABLED);
    index = service_find(&table, "duplicate-exec");
    check(index >= 0 && table.services[index].config_error == 1,
          "a duplicate exec marks the unit invalid");
    check(strstr(table.last_error, "duplicate-exec.conf:2: duplicate exec") != NULL,
          "a semantic unit error carries the line number");

    /* A missing account is "does not exist", not an errno from the lookup (D-075). */
    clear_tree();
    make_tree();
    write_text(AVAILABLE "/missing-user.conf",
               "exec = /bin/true\n"
               "user = slopinit-no-such-user\n");
    (void)service_load(&table, AVAILABLE, ENABLED);
    check(strstr(table.last_error,
                 "missing-user.conf: user 'slopinit-no-such-user' does not exist") != NULL,
          "a missing user is reported as not existing");
    clear_tree();
    make_tree();
    write_text(AVAILABLE "/missing-group.conf",
               "exec = /bin/true\n"
               "user = root\n"
               "group = slopinit-no-such-group\n");
    (void)service_load(&table, AVAILABLE, ENABLED);
    check(strstr(table.last_error,
                 "missing-group.conf: group 'slopinit-no-such-group' does not exist") !=
              NULL,
          "a missing group is reported as not existing");

    /* CRLF and surrounding blanks were accepted before the migration; keep them. */
    clear_tree();
    make_tree();
    write_text(AVAILABLE "/crlf.conf",
               "  # comment\r\n"
               "description = CRLF\r\n"
               "exec = /bin/crlf\r\n"
               "arg = one\r\n");
    check(service_load(&table, AVAILABLE, ENABLED) == 1,
          "a CRLF unit loads");
    index = service_find(&table, "crlf");
    check(index >= 0 && table.services[index].config_error == 0 &&
              table.errors == 0,
          "a CRLF unit is valid");
    check(index >= 0 && strcmp(table.services[index].description, "CRLF") == 0 &&
              table.services[index].arg_count == 1 &&
              strcmp(table.services[index].args[0], "one") == 0,
          "CRLF values lose the trailing CR");
}

static void test_missing_directories(void)
{
    struct service_table table;

    clear_tree();
    check(service_load(&table, AVAILABLE, ENABLED) == 0,
          "missing directories load zero units");
    check(table.errors == 0, "missing directories are not an error");
}

static void test_state_names(void)
{
    check(strcmp(service_state_name(SERVICE_RUNNING), "running") == 0,
          "state name running");
    check(strcmp(service_state_name(SERVICE_FAILED), "failed") == 0,
          "state name failed");
    check(strcmp(service_state_name(SERVICE_RESTARTING), "restarting") == 0,
          "state name restarting");
}

static void test_notify_units(void)
{
    struct service_table table;
    int index;

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/notify.conf",
               "exec = /bin/notify\n"
               "type = notify\n"
               "ready_timeout = 5\n"
               "restart = always\n");
    write_text(AVAILABLE "/notify-default.conf",
               "exec = /bin/notify\n"
               "type = notify\n");
    write_text(AVAILABLE "/ready-simple.conf",
               "exec = /bin/simple\n"
               "ready_timeout = 1\n");
    write_text(AVAILABLE "/notify-bad.conf",
               "exec = /bin/notify\n"
               "type = notify\n"
               "ready_timeout = soon\n");
    write_text(AVAILABLE "/notify-dup.conf",
               "exec = /bin/notify\n"
               "type = notify\n"
               "ready_timeout = 1\n"
               "ready_timeout = 2\n");
    write_text(AVAILABLE "/notify-zero.conf",
               "exec = /bin/notify\n"
               "type = notify\n"
               "ready_timeout = 0\n");
    write_text(AVAILABLE "/notify-interactive.conf",
               "exec = /bin/notify\n"
               "type = notify\n"
               "console = interactive\n");
    write_text(AVAILABLE "/notify-start-timeout.conf",
               "exec = /bin/notify\n"
               "type = notify\n"
               "start_timeout = 1\n");
    write_text(AVAILABLE "/type-bad.conf",
               "exec = /bin/bad\n"
               "type = socket\n");
    link_unit("notify");
    link_unit("notify-default");

    check(service_load(&table, AVAILABLE, ENABLED) == 9,
          "all notify test units load");
    index = service_find(&table, "notify");
    check(index >= 0 && table.services[index].type == SERVICE_NOTIFY &&
              table.services[index].ready_timeout_ms == 5000 &&
              table.services[index].restart == RESTART_ALWAYS &&
              table.services[index].config_error == 0,
          "type=notify parses ready_timeout and restart");
    index = service_find(&table, "notify-default");
    check(index >= 0 && table.services[index].ready_timeout_ms == 30000,
          "notify defaults to a 30-second ready_timeout");
    index = service_find(&table, "ready-simple");
    check(index >= 0 && table.services[index].config_error == 1,
          "ready_timeout is rejected on a simple unit");
    index = service_find(&table, "notify-bad");
    check(index >= 0 && table.services[index].config_error == 1,
          "a non-numeric ready_timeout is rejected");
    index = service_find(&table, "notify-dup");
    check(index >= 0 && table.services[index].config_error == 1,
          "a duplicate ready_timeout is rejected");
    index = service_find(&table, "notify-zero");
    check(index >= 0 && table.services[index].config_error == 1,
          "ready_timeout = 0 (wait forever) is rejected");
    index = service_find(&table, "notify-interactive");
    check(index >= 0 && table.services[index].config_error == 1,
          "console=interactive is rejected on a notify unit");
    index = service_find(&table, "notify-start-timeout");
    check(index >= 0 && table.services[index].config_error == 1,
          "start_timeout is rejected on a notify unit");
    index = service_find(&table, "type-bad");
    check(index >= 0 && table.services[index].config_error == 1,
          "an unknown unit type is rejected");
    check(table.errors >= 6, "every invalid notify unit is reported");
}

static void test_definition_equality(void)
{
    struct service_table first;
    struct service_table second;
    int index;

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/same.conf",
               "description = Same\n"
               "exec = /bin/same\n"
               "arg = one\n"
               "after = beta\n"
               "requires = beta\n");
    write_text(AVAILABLE "/beta.conf", "exec = /bin/beta\n");
    link_unit("same");
    link_unit("beta");
    check(service_load(&first, AVAILABLE, ENABLED) == 2, "first copy loads");
    check(service_load(&second, AVAILABLE, ENABLED) == 2, "second copy loads");
    index = service_find(&first, "same");
    check(index >= 0 &&
              service_definition_equal(&first.services[index],
                                       &second.services[service_find(&second,
                                                                     "same")]),
          "two identical loads have equal definitions");
    first.services[index].pid = 42;
    first.services[index].state = SERVICE_RUNNING;
    first.services[index].enabled = 0;
    check(service_definition_equal(&first.services[index],
                                   &second.services[service_find(&second, "same")]),
          "definition equality ignores pid, state and enabled");

    write_text(AVAILABLE "/same.conf",
               "description = Same\n"
               "exec = /bin/same\n"
               "arg = one\n"
               "arg = two\n"
               "after = beta\n"
               "requires = beta\n");
    check(service_load(&second, AVAILABLE, ENABLED) == 2, "changed copy loads");
    check(!service_definition_equal(&first.services[index],
                                    &second.services[service_find(&second, "same")]),
          "a different arg is a definition change");

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/same\n"
               "type = notify\n"
               "ready_timeout = 1\n");
    link_unit("same");
    check(service_load(&first, AVAILABLE, ENABLED) == 1, "notify copy one loads");
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/same\n"
               "type = notify\n"
               "ready_timeout = 2\n");
    check(service_load(&second, AVAILABLE, ENABLED) == 1, "notify copy two loads");
    check(!service_definition_equal(&first.services[0], &second.services[0]),
          "a different ready_timeout is a definition change");

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = tty1\n");
    link_unit("same");
    check(service_load(&first, AVAILABLE, ENABLED) == 1, "tty copy one loads");
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = tty2\n");
    check(service_load(&second, AVAILABLE, ENABLED) == 1, "tty copy two loads");
    check(!service_definition_equal(&first.services[0], &second.services[0]),
          "a different tty is a definition change");
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/console\n"
               "console = interactive\n"
               "tty = tty1\n");
    check(service_load(&second, AVAILABLE, ENABLED) == 1, "tty copy three loads");
    check(service_definition_equal(&first.services[0], &second.services[0]),
          "the same tty is not a definition change");
}

static void expect_action(struct reload_plan *plan, const char *name,
                          enum reload_action action, const char *what)
{
    struct reload_entry *entry = reload_plan_find(plan, name);

    check(entry != NULL && entry->action == action && !entry->failed, what);
}

static void expect_identity_restart(const struct service *base,
                                    const struct service *changed,
                                    const char *what)
{
    struct service_table old;
    struct service_table fresh;
    struct reload_plan plan;
    struct reload_entry *entry;
    char error[128];
    char label[192];

    (void)snprintf(label, sizeof label,
                   "changed %s is a definition change", what);
    check(!service_definition_equal(base, changed), label);

    memset(&old, 0, sizeof old);
    memset(&fresh, 0, sizeof fresh);
    old.count = 1;
    old.services[0] = *base;
    old.services[0].state = SERVICE_RUNNING;
    old.services[0].pid = 4242;
    fresh.count = 1;
    fresh.services[0] = *changed;
    entry = NULL;
    if (reload_plan_one(&old, &fresh, base->name, &plan, error,
                        sizeof error) == 0)
        entry = reload_plan_find(&plan, base->name);
    (void)snprintf(label, sizeof label,
                   "changed %s restarts a running unit on reload", what);
    check(entry != NULL && entry->action == RELOAD_RESTART, label);
}

static void test_identity_definition(void)
{
    struct service_table first;
    struct service_table second;
    struct service base;
    struct service changed;

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/id\n"
               "user = root\n"
               "group = root\n");
    link_unit("same");
    check(service_load(&first, AVAILABLE, ENABLED) == 1,
          "identity unit copy one loads");
    check(service_load(&second, AVAILABLE, ENABLED) == 1,
          "identity unit copy two loads");
    base = first.services[0];
    check(base.has_user && base.has_group && base.config_error == 0 &&
              service_definition_equal(&base, &second.services[0]),
          "identical resolved identities are equal");

    changed = base;
    (void)snprintf(changed.user, sizeof changed.user, "slopinit-other-user");
    expect_identity_restart(&base, &changed, "user name");

    changed = base;
    changed.has_user = 0;
    expect_identity_restart(&base, &changed, "user presence");

    changed = base;
    (void)snprintf(changed.group, sizeof changed.group, "slopinit-other-group");
    expect_identity_restart(&base, &changed, "group name");

    changed = base;
    changed.has_group = 0;
    expect_identity_restart(&base, &changed, "group presence");

    changed = base;
    changed.uid = base.uid + 1;
    expect_identity_restart(&base, &changed, "resolved uid");

    changed = base;
    base.group_count = 2;
    base.groups[1] = 1234;
    changed = base;
    changed.groups[1]++;
    expect_identity_restart(&base, &changed, "supplementary group membership");
    changed = base;
    changed.group_count--;
    expect_identity_restart(&base, &changed, "supplementary group removal");

    changed = base;
    changed.gid = base.gid + 1;
    expect_identity_restart(&base, &changed, "resolved gid");

    changed = base;
    (void)snprintf(changed.home, sizeof changed.home, "/home/slopinit-other");
    expect_identity_restart(&base, &changed, "resolved home");

    changed = base;
    (void)snprintf(changed.shell, sizeof changed.shell, "/bin/slopinit-other");
    expect_identity_restart(&base, &changed, "resolved shell");

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/id\n"
               "user = slopinit-no-such-user-a\n");
    link_unit("same");
    check(service_load(&first, AVAILABLE, ENABLED) == 1,
          "an unresolved user unit copy one loads");
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/id\n"
               "user = slopinit-no-such-user-b\n");
    check(service_load(&second, AVAILABLE, ENABLED) == 1,
          "an unresolved user unit copy two loads");
    check(first.services[0].has_user && second.services[0].has_user &&
              first.services[0].config_error &&
              second.services[0].config_error &&
              strcmp(first.services[0].user, second.services[0].user) != 0,
          "the unresolved-user units differ only in the user name");
    check(!service_definition_equal(&first.services[0], &second.services[0]),
          "a changed user in a unit is a definition change");

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/id\n"
               "user = root\n"
               "group = slopinit-no-such-group-a\n");
    link_unit("same");
    check(service_load(&first, AVAILABLE, ENABLED) == 1,
          "an unresolved group unit copy one loads");
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/id\n"
               "user = root\n"
               "group = slopinit-no-such-group-b\n");
    check(service_load(&second, AVAILABLE, ENABLED) == 1,
          "an unresolved group unit copy two loads");
    check(first.services[0].has_group && second.services[0].has_group &&
              first.services[0].config_error &&
              second.services[0].config_error &&
              strcmp(first.services[0].group, second.services[0].group) != 0,
          "the unresolved-group units differ only in the group name");
    check(!service_definition_equal(&first.services[0], &second.services[0]),
          "a changed group in a unit is a definition change");
}

struct kept_callback_log {
    int calls;
    char name[SLOP_NAME_MAX];
    char reason[SLOP_PATH_MAX + 128];
};

static void record_kept_group_snapshot(void *context, const char *name,
                                       const char *reason)
{
    struct kept_callback_log *log = context;

    log->calls++;
    (void)snprintf(log->name, sizeof log->name, "%s", name);
    (void)snprintf(log->reason, sizeof log->reason, "%s", reason);
}

static void test_group_snapshot_reload(void)
{
    struct service_table old;
    struct service_table fresh;
    struct reload_plan plan;
    struct kept_callback_log log;
    char error[128];

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/same.conf",
               "exec = /bin/id\n"
               "user = root\n"
               "group = root\n");
    link_unit("same");
    check(service_load(&old, AVAILABLE, ENABLED) == 1,
          "the group snapshot unit loads");
    old.services[0].state = SERVICE_RUNNING;
    old.services[0].pid = 4242;
    old.services[0].group_error = 0;
    old.services[0].group_count = 3;
    old.services[0].groups[0] = old.services[0].gid;
    old.services[0].groups[1] = 1234;
    old.services[0].groups[2] = 2345;
    old.services[0].group_error_reason[0] = '\0';

    fresh = old;
    fresh.services[0].state = SERVICE_STOPPED;
    fresh.services[0].pid = 0;
    fresh.services[0].group_count = -1;
    fresh.services[0].group_error = EINVAL;
    (void)snprintf(fresh.services[0].group_error_reason,
                   sizeof fresh.services[0].group_error_reason,
                   "/etc/group:3: invalid gid");
    memset(&log, 0, sizeof log);
    check(reload_keep_running_groups(&fresh, &old, "other",
                                     record_kept_group_snapshot, &log) == 0 &&
              log.calls == 0,
          "the group snapshot pass ignores units other than the named one");
    check(reload_keep_running_groups(&fresh, &old, "same",
                                     record_kept_group_snapshot, &log) == 1,
          "a running unit keeps its valid group snapshot when the new lookup fails");
    check(log.calls == 1 && strcmp(log.name, "same") == 0 &&
              strstr(log.reason, "/etc/group:3: invalid gid") != NULL,
          "the kept group snapshot reports the new lookup failure reason");
    check(fresh.services[0].group_count == 3 &&
              fresh.services[0].group_error == 0 &&
              fresh.services[0].groups[0] == old.services[0].groups[0] &&
              fresh.services[0].groups[1] == 1234 &&
              fresh.services[0].groups[2] == 2345 &&
              fresh.services[0].group_error_reason[0] == '\0',
          "the fresh definition adopts the running group snapshot");
    check(reload_plan_all(&old, &fresh, &plan) == 0,
          "a plan builds after keeping the running group snapshot");
    expect_action(&plan, "same", RELOAD_UNCHANGED,
                  "a group lookup failure on a running unit plans unchanged");
    check(reload_plan_one(&old, &fresh, "same", &plan, error,
                          sizeof error) == 0,
          "a named plan builds after keeping the running group snapshot");
    expect_action(&plan, "same", RELOAD_UNCHANGED,
                  "a named reload plans unchanged after keeping the group list");

    fresh = old;
    fresh.services[0].state = SERVICE_STOPPED;
    fresh.services[0].pid = 0;
    fresh.services[0].group_count = -1;
    fresh.services[0].group_error = E2BIG;
    memset(&log, 0, sizeof log);
    check(reload_keep_running_groups(&fresh, &old, NULL,
                                     record_kept_group_snapshot, &log) == 0 &&
              log.calls == 0 && fresh.services[0].group_count == -1 &&
              fresh.services[0].group_error == E2BIG,
          "an E2BIG group lookup failure is not hidden by the running snapshot");
    check(reload_plan_one(&old, &fresh, "same", &plan, error,
                          sizeof error) == 0,
          "a plan builds with an E2BIG group lookup failure");
    expect_action(&plan, "same", RELOAD_RESTART,
                  "an E2BIG group lookup failure still changes the definition");

    fresh = old;
    fresh.services[0].state = SERVICE_STOPPED;
    fresh.services[0].pid = 0;
    fresh.services[0].group_count = -1;
    fresh.services[0].group_error = EINVAL;
    fresh.services[0].gid++;
    check(reload_keep_running_groups(&fresh, &old, NULL, NULL, NULL) == 0 &&
              fresh.services[0].group_count == -1,
          "a failed lookup for another primary gid keeps the failure");
    fresh = old;
    fresh.services[0].state = SERVICE_STOPPED;
    fresh.services[0].pid = 0;
    fresh.services[0].group_count = -1;
    fresh.services[0].group_error = EINVAL;
    (void)snprintf(fresh.services[0].user, sizeof fresh.services[0].user,
                   "slopinit-other-user");
    check(reload_keep_running_groups(&fresh, &old, NULL, NULL, NULL) == 0 &&
              fresh.services[0].group_count == -1,
          "a failed lookup for another user keeps the failure");

    old.services[0].state = SERVICE_STOPPED;
    old.services[0].pid = 0;
    fresh = old;
    fresh.services[0].group_count = -1;
    fresh.services[0].group_error = EINVAL;
    check(reload_keep_running_groups(&fresh, &old, NULL, NULL, NULL) == 0 &&
              fresh.services[0].group_count == -1,
          "a stopped unit does not adopt the old group snapshot after a lookup failure");
    clear_tree();
}

static void test_reload_planning(void)
{
    struct service_table old;
    struct service_table fresh;
    struct reload_plan plan;
    int order[SLOP_MAX_SERVICES];
    char error[128];
    int i;

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/keep.conf", "exec = /bin/keep\ntype = simple\n");
    write_text(AVAILABLE "/change.conf", "exec = /bin/change\n");
    write_text(AVAILABLE "/drop.conf", "exec = /bin/drop\n");
    write_text(AVAILABLE "/disable.conf", "exec = /bin/disable\n");
    write_text(AVAILABLE "/dependent.conf",
               "exec = /bin/dependent\n"
               "requires = change\n");
    write_text(AVAILABLE "/dependent2.conf",
               "exec = /bin/dependent2\n"
               "requires = disable\n");
    write_text(AVAILABLE "/gone.conf", "exec = /bin/gone\n");
    write_text(AVAILABLE "/enable-me.conf", "exec = /bin/enable-me\n");
    link_unit("keep");
    link_unit("change");
    link_unit("drop");
    link_unit("disable");
    link_unit("dependent");
    link_unit("dependent2");
    link_unit("gone");
    check(service_load(&old, AVAILABLE, ENABLED) == 8, "old tree loads");
    (void)service_order(&old, order, SLOP_MAX_SERVICES);
    for (i = 0; i < old.count; i++) {
        if (strcmp(old.services[i].name, "enable-me") == 0)
            continue;
        old.services[i].state = SERVICE_RUNNING;
        old.services[i].pid = 100 + i;
    }
    check(!old.services[service_find(&old, "enable-me")].enabled,
          "enable-me starts disabled and stopped");

    clear_tree();
    make_tree();
    write_text(AVAILABLE "/keep.conf", "exec = /bin/keep\ntype = simple\n");
    write_text(AVAILABLE "/change.conf", "exec = /bin/change\narg = extra\n");
    write_text(AVAILABLE "/disable.conf", "exec = /bin/disable\n");
    write_text(AVAILABLE "/dependent.conf",
               "exec = /bin/dependent\n"
               "requires = change\n");
    write_text(AVAILABLE "/dependent2.conf",
               "exec = /bin/dependent2\n"
               "requires = disable\n");
    write_text(AVAILABLE "/enable-me.conf", "exec = /bin/enable-me\n");
    write_text(AVAILABLE "/newunit.conf", "exec = /bin/newunit\n");
    link_unit("keep");
    link_unit("change");
    link_unit("dependent");
    link_unit("dependent2");
    link_unit("enable-me");
    link_unit("newunit");
    check(service_load(&fresh, AVAILABLE, ENABLED) == 7, "fresh tree loads");
    (void)service_order(&fresh, order, SLOP_MAX_SERVICES);

    check(reload_plan_all(&old, &fresh, &plan) == 0, "full reload plan builds");
    check(plan.count == 9, "the plan lists every fresh and removed unit");
    expect_action(&plan, "keep", RELOAD_UNCHANGED,
                  "an unchanged running unit is left alone");
    expect_action(&plan, "change", RELOAD_RESTART,
                  "a changed running unit is restarted");
    expect_action(&plan, "dependent", RELOAD_RESTART,
                  "a dependent of a restarted unit is restarted");
    expect_action(&plan, "disable", RELOAD_STOP,
                  "a newly disabled unit is stopped");
    expect_action(&plan, "dependent2", RELOAD_STOP,
                  "a dependent of a disabled unit is stopped");
    expect_action(&plan, "enable-me", RELOAD_START,
                  "a newly enabled stopped unit is started");
    expect_action(&plan, "newunit", RELOAD_START,
                  "a new enabled unit is started");
    expect_action(&plan, "drop", RELOAD_STOP, "a removed running unit is stopped");
    expect_action(&plan, "gone", RELOAD_STOP, "a second removed unit is stopped");

    old.services[service_find(&old, "change")].pid = 0;
    old.services[service_find(&old, "change")].state = SERVICE_STOPPED;
    check(reload_plan_all(&old, &fresh, &plan) == 0,
          "plan builds with a stopped changed unit");
    expect_action(&plan, "change", RELOAD_UNCHANGED,
                  "a changed but stopped unit only updates its definition");
    expect_action(&plan, "dependent", RELOAD_UNCHANGED,
                  "stopping the changed unit removes its restart cascade");
    old.services[service_find(&old, "change")].state = SERVICE_RUNNING;
    old.services[service_find(&old, "change")].pid = 101;

    check(reload_plan_one(&old, &fresh, "change", &plan, error,
                          sizeof error) == 0,
          "a one-unit plan builds");
    check(plan.count == 1, "a one-unit plan has one entry");
    expect_action(&plan, "change", RELOAD_RESTART,
                  "RELOAD NAME restarts a changed unit");
    check(reload_plan_one(&old, &fresh, "keep", &plan, error,
                          sizeof error) == 0,
          "RELOAD NAME accepts an unchanged unit");
    expect_action(&plan, "keep", RELOAD_UNCHANGED,
                  "RELOAD NAME leaves an unchanged unit alone");
    check(reload_plan_one(&old, &fresh, "newunit", &plan, error,
                          sizeof error) == 0,
          "RELOAD NAME accepts a new enabled unit");
    expect_action(&plan, "newunit", RELOAD_START,
                  "RELOAD NAME starts a new enabled unit");
    check(reload_plan_one(&old, &fresh, "disable", &plan, error,
                          sizeof error) == -1 &&
              strstr(error, "disabled") != NULL,
          "RELOAD NAME rejects a disabled unit");
    check(reload_plan_one(&old, &fresh, "gone", &plan, error,
                          sizeof error) == -1 &&
              strstr(error, "unknown") != NULL,
          "RELOAD NAME rejects an unknown unit");
    check(strcmp(reload_action_name(RELOAD_RESTART), "restart") == 0,
          "reload action names are stable");
}

/*
 * Required-unit recursion (#59) on a hand-built table. fake_start stands in for
 * supervise_start so nothing forks: it marks the unit running and records the order.
 */
static struct service_table dep_table;
static int fake_starts;
static int fake_order[SLOP_MAX_SERVICES];

static int fake_start(struct service_table *table, struct service *svc,
                      int wait_ready)
{
    (void)wait_ready;
    if (fake_starts < SLOP_MAX_SERVICES)
        fake_order[fake_starts] = (int)(svc - table->services);
    fake_starts++;
    svc->state = SERVICE_RUNNING;
    return 0;
}

static void dep_reset(int count)
{
    int i;

    memset(&dep_table, 0, sizeof dep_table);
    dep_table.count = count;
    for (i = 0; i < count; i++) {
        struct service *svc = &dep_table.services[i];

        svc->type = SERVICE_SIMPLE;
        svc->state = SERVICE_STOPPED;
        svc->notify_fd = -1;
        svc->out_fd = -1;
        svc->err_fd = -1;
        svc->stop_timeout_ms = 1000;
    }
    fake_starts = 0;
}

static void dep_name(int index, const char *name)
{
    (void)snprintf(dep_table.services[index].name, SLOP_NAME_MAX, "%s", name);
}

static void dep_require(int index, const char *name)
{
    struct service *svc = &dep_table.services[index];

    (void)snprintf(svc->requires[svc->requires_count], SLOP_NAME_MAX, "%s", name);
    svc->requires_count++;
}

static void test_requires_depth(void)
{
    char name[SLOP_NAME_MAX];
    int ordered = 1;
    int all_running = 1;
    int i;

    /* loop-head -> loop-a -> loop-b -> loop-a, with the cycle flags left clear as if
     * cycle detection had not run (a reload that changed requires). */
    dep_reset(3);
    dep_name(0, "loop-head");
    dep_name(1, "loop-a");
    dep_name(2, "loop-b");
    dep_require(0, "loop-a");
    dep_require(1, "loop-b");
    dep_require(2, "loop-a");
    check(supervise_start_unit_with(&dep_table, 0, 1, fake_start) == -1,
          "a requires loop without cycle flags fails the start");
    check(fake_starts == 0, "no unit of a requires loop is started");
    check(dep_table.services[0].state == SERVICE_FAILED &&
              dep_table.services[1].state == SERVICE_FAILED &&
              dep_table.services[2].state == SERVICE_FAILED,
          "every unit on the looping requires chain is failed");

    dep_reset(1);
    dep_name(0, "self");
    dep_require(0, "self");
    check(supervise_start_unit_with(&dep_table, 0, 1, fake_start) == -1 &&
              fake_starts == 0 && dep_table.services[0].state == SERVICE_FAILED,
          "a unit that requires itself fails without starting");

    /* The longest legitimate chain: SLOP_MAX_SERVICES units, chain-00 requires
     * chain-01 ... requires chain-63. Starting the head must start all of them,
     * deepest first. */
    dep_reset(SLOP_MAX_SERVICES);
    for (i = 0; i < SLOP_MAX_SERVICES; i++) {
        (void)snprintf(name, sizeof name, "chain-%02d", i);
        dep_name(i, name);
        if (i + 1 < SLOP_MAX_SERVICES) {
            (void)snprintf(name, sizeof name, "chain-%02d", i + 1);
            dep_require(i, name);
        }
    }
    check(supervise_start_unit_with(&dep_table, 0, 1, fake_start) == 0,
          "a chain of SLOP_MAX_SERVICES required units starts");
    check(fake_starts == SLOP_MAX_SERVICES,
          "every unit of the longest chain is started once");
    for (i = 0; i < SLOP_MAX_SERVICES && i < fake_starts; i++) {
        if (fake_order[i] != SLOP_MAX_SERVICES - 1 - i)
            ordered = 0;
    }
    for (i = 0; i < SLOP_MAX_SERVICES; i++) {
        if (dep_table.services[i].state != SERVICE_RUNNING)
            all_running = 0;
    }
    check(ordered && all_running,
          "the longest chain starts deepest first and every unit runs");
}

static int dep_failed(int index)
{
    const struct service *svc = &dep_table.services[index];

    return svc->state == SERVICE_FAILED && svc->manual_stop && !service_is_active(svc);
}

/*
 * A unit that the depth limit fails must take its active dependents down like every
 * other failure path (PR #90 review). The units are "running" with pid 0, so
 * supervise_stop changes only their state. Dependents come after the loop in the
 * table, so a cascade that gives up inside the loop never reaches them.
 */
static void test_requires_depth_dependents(void)
{
    /* loop-a waits for its restart while web (and top, through web) still runs. */
    dep_reset(5);
    dep_name(0, "head");
    dep_name(1, "loop-a");
    dep_name(2, "loop-b");
    dep_name(3, "web");
    dep_name(4, "top");
    dep_require(0, "loop-a");
    dep_require(1, "loop-b");
    dep_require(2, "loop-a");
    dep_require(3, "loop-a");
    dep_require(4, "web");
    dep_table.services[1].state = SERVICE_RESTARTING;
    dep_table.services[3].state = SERVICE_RUNNING;
    dep_table.services[4].state = SERVICE_RUNNING;
    check(supervise_start_unit_with(&dep_table, 0, 1, fake_start) == -1 &&
              fake_starts == 0,
          "a requires loop below a restarting unit fails the start");
    check(dep_table.services[1].state == SERVICE_FAILED,
          "the restarting unit on the loop is failed");
    check(dep_failed(3) && dep_failed(4),
          "running dependents of a unit failed by the depth limit are stopped");

    /* The cascade itself on a loop: web must be reached past loop-b. */
    dep_reset(4);
    dep_name(0, "base");
    dep_name(1, "loop-a");
    dep_name(2, "loop-b");
    dep_name(3, "web");
    dep_require(1, "base");
    dep_require(1, "loop-b");
    dep_require(2, "loop-a");
    dep_require(3, "base");
    dep_table.services[0].state = SERVICE_FAILED;
    dep_table.services[3].state = SERVICE_RUNNING;
    supervise_fail_dependents(&dep_table, "base");
    check(dep_failed(3), "a failure cascade crosses a requires loop and finishes");

    /* A diamond keeps the deepest-first cascade: every dependent is stopped once. */
    dep_reset(4);
    dep_name(0, "base");
    dep_name(1, "mid-a");
    dep_name(2, "mid-b");
    dep_name(3, "top");
    dep_require(1, "base");
    dep_require(2, "base");
    dep_require(3, "mid-a");
    dep_require(3, "mid-b");
    dep_table.services[0].state = SERVICE_FAILED;
    dep_table.services[1].state = SERVICE_RUNNING;
    dep_table.services[2].state = SERVICE_RUNNING;
    dep_table.services[3].state = SERVICE_RUNNING;
    supervise_fail_dependents(&dep_table, "base");
    check(dep_failed(1) && dep_failed(2) && dep_failed(3),
          "a diamond of dependents is failed by one cascade");
}

/*
 * slop_write_all under short writes (#60). slopctl and sloplog send their requests
 * with it. A slow reader child stops and continues this process while it is blocked
 * in write(): Linux then returns the bytes already copied, a real short write.
 */
#define WA_TOTAL (1024 * 1024)
#define WA_CHUNK 4096

static unsigned char wa_data[WA_TOTAL];

static unsigned char wa_byte(size_t i)
{
    return (unsigned char)((i * 131U + (i >> 12)) & 0xffU);
}

static void wa_pause(void)
{
    struct timespec req;

    req.tv_sec = 0;
    req.tv_nsec = 1000000L;
    while (nanosleep(&req, &req) != 0 && errno == EINTR)
        ;
}

/* Child side: wait until PID shows state T (stopped) in /proc/PID/stat. */
static int wa_wait_stopped(pid_t pid)
{
    char path[64];
    int tries;

    if (snprintf(path, sizeof path, "/proc/%d/stat", (int)pid) >= (int)sizeof path)
        return -1;
    for (tries = 0; tries < 5000; tries++) {
        char buffer[512];
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        ssize_t n;
        char *end;

        if (fd < 0)
            return -1;
        n = read(fd, buffer, sizeof buffer - 1);
        (void)close(fd);
        if (n <= 0)
            return -1;
        buffer[n] = '\0';
        end = strrchr(buffer, ')');
        if (end != NULL && end[1] == ' ' && (end[2] == 'T' || end[2] == 't'))
            return 0;
        wa_pause();
    }
    return -1;
}

/*
 * Child: read slowly and check every byte. With stop_every != 0, stop and continue
 * the parent after every stop_every reads. With close_at != 0, exit (closing the
 * read end) once that many bytes arrived. Exit 0 only for a complete, intact stream.
 */
static void wa_reader(int fd, pid_t parent, int stop_every, size_t close_at)
{
    unsigned char chunk[WA_CHUNK];
    size_t total = 0;
    int reads = 0;
    int bad = 0;

    for (;;) {
        ssize_t n = read(fd, chunk, sizeof chunk);
        ssize_t i;

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            _exit(3);
        if (n == 0)
            break;
        for (i = 0; i < n; i++) {
            if (chunk[i] != wa_byte(total + (size_t)i))
                bad = 1;
        }
        total += (size_t)n;
        reads++;
        if (close_at != 0 && total >= close_at)
            _exit(bad ? 4 : 0);
        if (stop_every != 0 && reads % stop_every == 0) {
            int stopped = kill(parent, SIGSTOP) == 0 &&
                          wa_wait_stopped(parent) == 0;

            /* Always continue the parent, or a failure here would hang the test. */
            if (kill(parent, SIGCONT) != 0 || !stopped)
                _exit(5);
        }
        wa_pause();
    }
    _exit(bad ? 4 : total == WA_TOTAL ? 0 : 6);
}

/* Fork a reader on a fresh pipe; returns its pid and the write end in *write_fd. */

static pid_t wa_spawn(int stop_every, size_t close_at, int *write_fd)
{
    pid_t parent = getpid();
    int fds[2];
    pid_t pid;

    *write_fd = -1;
    if (pipe2(fds, O_CLOEXEC) != 0)
        return -1;
    pid = fork();
    if (pid == 0) {
        (void)close(fds[1]);
        wa_reader(fds[0], parent, stop_every, close_at);
    }
    (void)close(fds[0]);
    if (pid < 0) {
        (void)close(fds[1]);
        return -1;
    }
    *write_fd = fds[1];
    return pid;
}

static int wa_reap(pid_t pid)
{
    int status = 0;

    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

static void test_write_all(void)
{
    struct sigaction ignore;
    struct sigaction old;
    ssize_t single;
    size_t i;
    pid_t pid;
    int fd;
    int ret;
    int saved;

    for (i = 0; i < WA_TOTAL; i++)
        wa_data[i] = wa_byte(i);

    /* The failure mode of the old clients: one write() comes back short. */
    pid = wa_spawn(16, 0, &fd);
    check(pid > 0, "write test: reader starts");
    if (pid <= 0) {
        /* fd is -1 after a failed wa_spawn and this close is EBADF, but without it
         * -fanalyzer reports the pipe as leaked on the failure paths. */
        (void)close(fd);
        return;
    }
    single = write(fd, wa_data, WA_TOTAL);
    (void)close(fd);
    (void)wa_reap(pid);
    check(single > 0 && single < WA_TOTAL,
          "a stopped and continued writer sees a short write()");

    /* slop_write_all finishes the buffer across the short writes. */
    pid = wa_spawn(16, 0, &fd);
    if (pid <= 0) {
        (void)close(fd);
        check(0, "write test: second reader starts");
        return;
    }
    ret = slop_write_all(fd, wa_data, WA_TOTAL);
    (void)close(fd);
    check(ret == 0, "slop_write_all succeeds across short writes");
    check(wa_reap(pid) == 0, "the reader receives the whole buffer intact");

    /* The reader goes away part way: the error is the real EPIPE, not a stale errno. */
    memset(&ignore, 0, sizeof ignore);
    ignore.sa_handler = SIG_IGN;
    if (sigaction(SIGPIPE, &ignore, &old) != 0) {
        check(0, "write test: ignore SIGPIPE");
        return;
    }
    pid = wa_spawn(0, 16 * WA_CHUNK, &fd);
    if (pid > 0) {
        errno = ENOTTY;
        ret = slop_write_all(fd, wa_data, WA_TOTAL);
        saved = errno;
        (void)close(fd);
        (void)wa_reap(pid);
        check(ret == -1 && saved == EPIPE,
              "slop_write_all reports EPIPE after a partial write, not a stale errno");
    } else {
        (void)close(fd);
        check(0, "write test: third reader starts");
    }
    (void)sigaction(SIGPIPE, &old, NULL);
}

int main(void)
{
    test_valid_units();
    test_disabled_and_invalid();
    test_service_identity();
    test_interactive_console();
    test_tty_units();
    test_tty_conflicts();
    test_unit_diagnostics();
    test_missing_directories();
    test_state_names();
    test_notify_units();
    test_definition_equality();
    test_identity_definition();
    test_group_snapshot_reload();
    test_reload_planning();
    test_requires_depth();
    test_requires_depth_dependents();
    test_write_all();
    clear_tree();
    if (failures != 0) {
        (void)fprintf(stderr, "slopinit-test: FAIL (%d of %d checks)\n",
                      failures, checks);
        return 1;
    }
    (void)printf("slopinit-test: PASS (%d checks)\n", checks);
    return 0;
}
