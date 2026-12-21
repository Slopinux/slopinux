/*
 * slopuser: account administration (Stage 6 #3).
 *
 * Root-only commands: add/del users, add/del groups, lock/unlock an account, set a
 * root-chosen password, check the databases and repair what an interrupted edit left.
 * The test build additionally accepts --root and is not root-only.
 */

#include <errno.h>
#include <fcntl.h>
#include <slopuserdb.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "attempts.h"
#include "auth.h"
#include "db.h"
#include "slopcrypto.h"

static const char *program = "slopuser";

static int attempts_allow_owner(void)
{
#ifdef SLOPUSER_TEST
    return 1;
#else
    return 0;
#endif
}

static const char *attempt_error_text(int error)
{
    if (error == EINVAL)
        return "malformed state";
    if (error == EPERM)
        return "unsafe state file";
    if (error == E2BIG)
        return "state file too large";
    return strerror(error);
}

static void usage(void)
{
    fprintf(stderr,
            "usage: slopuser add NAME [UID GID]\n"
            "       slopuser del NAME\n"
            "       slopuser passwd NAME\n"
            "       slopuser lock NAME\n"
            "       slopuser unlock NAME\n"
            "       slopuser groupadd NAME [GID]\n"
            "       slopuser groupdel NAME\n"
            "       slopuser check\n"
            "       slopuser repair\n"
            "exit status: 0 done, 1 failed, 2 usage error; 143 (SIGTERM) when a SIGTERM\n"
            "arrived during a locked edit: the edit was completed before slopuser ended\n");
}

static void print_problem(void *context, const char *path, unsigned long line,
                          const char *reason)
{
    (void)context;
    if (line > 0)
        (void)printf("%s:%lu: %s\n", path, line, reason);
    else
        (void)printf("%s: %s\n", path, reason);
}

static void print_leftover(void *context, const char *path, const char *reason)
{
    print_problem(context, path, 0, reason);
}

/* Tell the administrator what taking the lock repaired (D-083). */
static void report_recovery(const struct db_recovery *recovery, FILE *stream,
                            const char *prefix)
{
    if (recovery->published > 0)
        (void)fprintf(stream,
                      "%s: %scompleted an interrupted account change (%lu file(s) "
                      "published)\n", program, prefix, recovery->published);
    else if (recovery->record_removed)
        (void)fprintf(stream,
                      "%s: %sremoved the record of an account change that was already "
                      "complete\n", program, prefix);
    if (recovery->removed > 0)
        (void)fprintf(stream, "%s: %sremoved %lu stale temporary file(s)\n", program,
                      prefix, recovery->removed);
}

/*
 * Read passwd, group and shadow exactly as the libc lookups do and print one line per
 * problem ("FILE:LINE: REASON", or "FILE: REASON" for a file that cannot be used).
 * Exit status 0 means every lookup can read all three files (D-077) and no edit was
 * interrupted (D-083). It takes only a shared lock, so it never reports a running
 * edit, and writes nothing, so it also works on a read-only root.
 */
static int command_check(const char *root, int argc)
{
    static const struct {
        const char *name;
        int kind;
    } files[] = {
        { "passwd", SLOP_USERDB_PASSWD },
        { "group", SLOP_USERDB_GROUP },
        { "shadow", SLOP_USERDB_SHADOW }
    };
    long total = 0;
    size_t i;

    if (argc != 1) {
        usage();
        return 2;
    }
    if (db_lock_shared(root) != 0) {
        fprintf(stderr, "%s: cannot lock the database: %s\n", program,
                db_strerror(errno));
        return 1;
    }
    for (i = 0; i < sizeof files / sizeof files[0]; i++) {
        char path[4096];
        long problems;

        if (db_etc_path(path, sizeof path, root, files[i].name) != 0) {
            fprintf(stderr, "%s: database path too long\n", program);
            return 1;
        }
        problems = slop_userdb_check_file(files[i].kind, path, print_problem, NULL);
        if (problems < 0) {
            fprintf(stderr, "%s: cannot check %s: %s\n", program, path,
                    strerror(errno));
            total++;
            continue;
        }
        total += problems;
    }
    {
        long leftovers = db_check_leftovers(root, print_leftover, NULL);

        if (leftovers < 0) {
            fprintf(stderr, "%s: cannot look for interrupted edits in %s: %s\n",
                    program, root, strerror(errno));
            total++;
        } else {
            total += leftovers;
        }
    }
    db_unlock();
    if (fflush(stdout) != 0) {
        fprintf(stderr, "%s: cannot write the report: %s\n", program,
                strerror(errno));
        return 1;
    }
    if (total > 0) {
        fprintf(stderr, "%s: check: %ld problem(s) found\n", program, total);
        return 1;
    }
    printf("%s: check: passwd, group and shadow are valid\n", program);
    return 0;
}

static int parse_id(const char *text, unsigned long max, unsigned long *value)
{
    unsigned long result = 0;

    if (*text == '\0')
        return -1;
    for (; *text != '\0'; text++) {
        unsigned long digit;

        if (*text < '0' || *text > '9')
            return -1;
        digit = (unsigned long)(*text - '0');
        if (result > (max - digit) / 10)
            return -1;
        result = result * 10 + digit;
    }
    *value = result;
    return 0;
}

static int command_add(const char *root, int argc, char **argv)
{
    const char *name;
    uid_t uid;
    gid_t gid;
    char home[512];

    if (argc != 2 && argc != 4) {
        usage();
        return 2;
    }
    name = argv[1];
    if (argc == 4) {
        unsigned long value;

        if (parse_id(argv[2], 4294967294UL, &value) != 0) {
            fprintf(stderr, "%s: invalid uid: %s\n", program, argv[2]);
            return 2;
        }
        uid = (uid_t)value;
        if (parse_id(argv[3], 4294967294UL, &value) != 0) {
            fprintf(stderr, "%s: invalid gid: %s\n", program, argv[3]);
            return 2;
        }
        gid = (gid_t)value;
    } else {
        if (db_next_uid(root, &uid) != 0 || db_next_gid(root, &gid) != 0) {
            fprintf(stderr, "%s: cannot choose uid/gid: %s\n", program,
                    strerror(errno));
            return 1;
        }
    }
#ifdef SLOPUSER_TEST
    if (snprintf(home, sizeof home, "%s/home/%s", root, name) < 0) {
#else
    if (snprintf(home, sizeof home, "/home/%s", name) < 0) {
#endif
        fprintf(stderr, "%s: name too long\n", program);
        return 2;
    }
    if (db_add_user(root, name, uid, gid, name, home, "/bin/slopsh") != 0) {
        fprintf(stderr, "%s: cannot add %s: %s\n", program, name, db_strerror(errno));
        return 1;
    }
    printf("added %s (uid %lu, gid %lu)\n", name, (unsigned long)uid,
           (unsigned long)gid);
    return 0;
}

static int command_del(const char *root, int argc, char **argv)
{
    if (argc != 2) {
        usage();
        return 2;
    }
    if (strcmp(argv[1], "root") == 0) {
        fprintf(stderr, "%s: refusing to delete root\n", program);
        return 1;
    }
    if (db_del_user(root, argv[1]) != 0) {
        fprintf(stderr, "%s: cannot delete %s: %s\n", program, argv[1],
                db_strerror(errno));
        return 1;
    }
    printf("deleted %s\n", argv[1]);
    return 0;
}

/* The password is read and hashed before the lock is taken, so an unanswered prompt
 * never blocks another edit (D-083). */
static int command_passwd(const char *root, int argc, char **argv)
{
    char hash[AUTH_HASH_MAX];
    struct db_recovery recovery;
    int result = 1;

    if (argc != 2) {
        usage();
        return 2;
    }
    if (!db_user_exists(root, argv[1])) {
        fprintf(stderr, "%s: user %s does not exist\n", program, argv[1]);
        return 1;
    }
    /* The plaintext never leaves auth_read_new_password(); only the hash is kept, and
     * it is wiped on the way out (D-082). */
    switch (auth_read_new_password(0, hash, sizeof hash)) {
    case AUTH_NEW_OK:
        if (db_lock(root, &recovery) != 0) {
            fprintf(stderr, "%s: cannot lock the database: %s\n", program,
                    db_strerror(errno));
            break;
        }
        report_recovery(&recovery, stderr, "");
        if (auth_attempt_validate(root, argv[1], attempts_allow_owner()) != 0) {
            fprintf(stderr, "%s: cannot reset the attempt state: %s\n", program,
                    attempt_error_text(errno));
            db_unlock();
            break;
        }
        if (db_set_shadow(root, argv[1], hash) != 0) {
            fprintf(stderr, "%s: cannot update %s: %s\n", program, argv[1],
                    db_strerror(errno));
            db_unlock();
            break;
        }
        if (auth_attempt_reset(root, argv[1], attempts_allow_owner()) != 0) {
            int saved = errno;
            db_unlock();
            fprintf(stderr, "%s: password updated, cannot reset the attempt state: %s\n",
                    program, attempt_error_text(saved));
            break;
        }
        db_unlock();
        printf("password updated for %s\n", argv[1]);
        result = 0;
        break;
    case AUTH_NEW_EMPTY:
    case AUTH_NEW_MISMATCH:
        fprintf(stderr, "%s: passwords do not match or are empty\n", program);
        break;
    case AUTH_NEW_UNHASHED:
        fprintf(stderr, "%s: cannot hash password: %s\n", program, strerror(errno));
        break;
    default:
        fprintf(stderr, "%s: cannot read password\n", program);
        break;
    }
    slop_wipe(hash, sizeof hash);
    return result;
}

static int command_lock(const char *root, int argc, char **argv, int lock)
{
    if (argc != 2) {
        usage();
        return 2;
    }
    if ((lock ? db_lock_user(root, argv[1]) : db_unlock_user(root, argv[1])) != 0) {
        fprintf(stderr, "%s: cannot %s %s: %s\n", program,
                lock ? "lock" : "unlock", argv[1], db_strerror(errno));
        return 1;
    }
    printf("%s %s\n", lock ? "locked" : "unlocked", argv[1]);
    return 0;
}

static int command_groupadd(const char *root, int argc, char **argv)
{
    gid_t gid;

    if (argc != 2 && argc != 3) {
        usage();
        return 2;
    }
    if (argc == 3) {
        unsigned long value;

        if (parse_id(argv[2], 4294967294UL, &value) != 0) {
            fprintf(stderr, "%s: invalid gid: %s\n", program, argv[2]);
            return 2;
        }
        gid = (gid_t)value;
    } else if (db_next_gid(root, &gid) != 0) {
        fprintf(stderr, "%s: cannot choose gid: %s\n", program, strerror(errno));
        return 1;
    }
    if (db_add_group(root, argv[1], gid) != 0) {
        fprintf(stderr, "%s: cannot add group %s: %s\n", program, argv[1],
                db_strerror(errno));
        return 1;
    }
    printf("added group %s (gid %lu)\n", argv[1], (unsigned long)gid);
    return 0;
}

static int command_groupdel(const char *root, int argc, char **argv)
{
    if (argc != 2) {
        usage();
        return 2;
    }
    if (db_del_group(root, argv[1]) != 0) {
        fprintf(stderr, "%s: cannot delete group %s: %s\n", program, argv[1],
                db_strerror(errno));
        return 1;
    }
    printf("deleted group %s\n", argv[1]);
    return 0;
}

int main(int argc, char **argv)
{
    const char *root = "/etc";
    const char *command;
    struct db_recovery recovery;
    int index = 1;
    int result;

#ifdef SLOPUSER_TEST
    /* The scratch databases belong to the test user (D-076). */
    if (slop_userdb_require_trusted(geteuid()) != 0) {
        fprintf(stderr, "%s: cannot enable trusted database reads: %s\n", program,
                strerror(errno));
        return 1;
    }
    if (argc >= 3 && strcmp(argv[1], "--root") == 0) {
        root = argv[2];
        index = 3;
    } else if (argc > 1) {
        /* Never fall back to the real /etc: a test run as root would edit it. */
        fprintf(stderr, "%s: the test build requires --root DIR\n", program);
        return 2;
    }
#else
    if (slop_userdb_require_trusted(0) != 0) {
        fprintf(stderr, "%s: cannot enable trusted database reads: %s\n", program,
                strerror(errno));
        return 1;
    }
    if (geteuid() != 0) {
        fprintf(stderr, "%s: must be run as root\n", program);
        return 1;
    }
#endif
    if (index >= argc) {
        usage();
        return 2;
    }
    command = argv[index];
    if (strcmp(command, "check") == 0)
        return command_check(root, argc - index);
    if (strcmp(command, "passwd") == 0)
        return command_passwd(root, argc - index, argv + index);
    if (strcmp(command, "repair") == 0 && argc - index != 1) {
        usage();
        return 2;
    }
    if (db_lock(root, &recovery) != 0) {
        fprintf(stderr, "%s: cannot lock the database: %s\n", program,
                db_strerror(errno));
        return 1;
    }
    if (strcmp(command, "repair") == 0) {
        /* Taking the lock did the repair; say what it was. */
        db_unlock();
        if (recovery.published == 0 && !recovery.record_removed &&
            recovery.removed == 0)
            printf("%s: repair: nothing to repair\n", program);
        report_recovery(&recovery, stdout, "repair: ");
        return 0;
    }
    report_recovery(&recovery, stderr, "");
    if (strcmp(command, "add") == 0) {
        /* Shift the command line so the helpers see the command at argv[0]. */
        result = command_add(root, argc - index, argv + index);
    } else if (strcmp(command, "del") == 0) {
        result = command_del(root, argc - index, argv + index);
    } else if (strcmp(command, "lock") == 0) {
        result = command_lock(root, argc - index, argv + index, 1);
    } else if (strcmp(command, "unlock") == 0) {
        result = command_lock(root, argc - index, argv + index, 0);
    } else if (strcmp(command, "groupadd") == 0) {
        result = command_groupadd(root, argc - index, argv + index);
    } else if (strcmp(command, "groupdel") == 0) {
        result = command_groupdel(root, argc - index, argv + index);
    } else {
        db_unlock();
        usage();
        return 2;
    }
    db_unlock();
    return result;
}
