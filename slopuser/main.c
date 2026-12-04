/*
 * slopuser: account administration (Stage 6 #3).
 *
 * Root-only commands: add/del users, add/del groups, lock/unlock an account and set a
 * root-chosen password. The test build additionally accepts --root and is not root-only.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "db.h"
#include "slopcrypto.h"

#define MAX_PASSWORD 128

static const char *program = "slopuser";

static void usage(void)
{
    fprintf(stderr,
            "usage: slopuser add NAME [UID GID]\n"
            "       slopuser del NAME\n"
            "       slopuser passwd NAME\n"
            "       slopuser lock NAME\n"
            "       slopuser unlock NAME\n"
            "       slopuser groupadd NAME [GID]\n"
            "       slopuser groupdel NAME\n");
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

static int read_password(const char *prompt, char *out, size_t size)
{
    struct termios old;
    struct termios hidden;
    int restore = 0;
    size_t used = 0;
    int overflow = 0;

    fprintf(stderr, "%s", prompt);
    fflush(stderr);
    if (isatty(0) && tcgetattr(0, &old) == 0) {
        hidden = old;
        hidden.c_lflag &= ~(tcflag_t)ECHO;
        if (tcsetattr(0, TCSAFLUSH, &hidden) == 0)
            restore = 1;
    }
    for (;;) {
        char c;
        ssize_t got = read(0, &c, 1);

        if (got == 0)
            break;
        if (got < 0) {
            if (errno == EINTR)
                continue;
            if (restore)
                (void)tcsetattr(0, TCSAFLUSH, &old);
            return -1;
        }
        if (c == '\n')
            break;
        if (c == '\r')
            continue;
        if (used + 1 >= size) {
            overflow = 1;
            continue;
        }
        out[used++] = c;
    }
    out[used] = '\0';
    if (restore) {
        (void)tcsetattr(0, TCSAFLUSH, &old);
        fputc('\n', stderr);
    }
    if (overflow) {
        errno = E2BIG;
        return -1;
    }
    return 0;
}

static int hex_encode(const unsigned char *input, size_t length, char *out)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;

    for (i = 0; i < length; i++) {
        out[2 * i] = digits[input[i] >> 4];
        out[2 * i + 1] = digits[input[i] & 15];
    }
    out[2 * length] = '\0';
    return 0;
}

static int make_hash(const char *password, char *out, size_t size)
{
    unsigned char salt[SLOP_PBKDF2_SALT_SIZE];
    unsigned char derived[SLOP_SHA256_DIGEST_SIZE];
    char salt_hex[SLOP_PBKDF2_SALT_SIZE * 2 + 1];
    char hash_hex[SLOP_SHA256_DIGEST_SIZE * 2 + 1];
    int length;

    if (slop_getrandom(salt, sizeof salt) != 0)
        return -1;
    if (slop_pbkdf2_sha256((const unsigned char *)password, strlen(password), salt,
                           sizeof salt, 600000UL, derived, sizeof derived) != 0)
        return -1;
    hex_encode(salt, sizeof salt, salt_hex);
    hex_encode(derived, sizeof derived, hash_hex);
    length = snprintf(out, size, "$pbkdf2-sha256$600000$%s$%s", salt_hex, hash_hex);
    return length >= 0 && (size_t)length < size ? 0 : -1;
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
        fprintf(stderr, "%s: cannot add %s: %s\n", program, name, strerror(errno));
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
                strerror(errno));
        return 1;
    }
    printf("deleted %s\n", argv[1]);
    return 0;
}

static int command_passwd(const char *root, int argc, char **argv)
{
    char first[MAX_PASSWORD + 1];
    char second[MAX_PASSWORD + 1];
    char hash[256];

    if (argc != 2) {
        usage();
        return 2;
    }
    if (!db_user_exists(root, argv[1])) {
        fprintf(stderr, "%s: user %s does not exist\n", program, argv[1]);
        return 1;
    }
    if (read_password("New password: ", first, sizeof first) != 0 ||
        read_password("Retype new password: ", second, sizeof second) != 0) {
        fprintf(stderr, "%s: cannot read password\n", program);
        return 1;
    }
    if (first[0] == '\0' || strcmp(first, second) != 0) {
        fprintf(stderr, "%s: passwords do not match or are empty\n", program);
        return 1;
    }
    if (make_hash(first, hash, sizeof hash) != 0) {
        fprintf(stderr, "%s: cannot hash password: %s\n", program, strerror(errno));
        return 1;
    }
    if (db_set_shadow(root, argv[1], hash) != 0) {
        fprintf(stderr, "%s: cannot update %s: %s\n", program, argv[1],
                strerror(errno));
        return 1;
    }
    printf("password updated for %s\n", argv[1]);
    return 0;
}

static int command_lock(const char *root, int argc, char **argv, int lock)
{
    if (argc != 2) {
        usage();
        return 2;
    }
    if ((lock ? db_lock_user(root, argv[1]) : db_unlock_user(root, argv[1])) != 0) {
        fprintf(stderr, "%s: cannot %s %s: %s\n", program,
                lock ? "lock" : "unlock", argv[1], strerror(errno));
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
                strerror(errno));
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
                strerror(errno));
        return 1;
    }
    printf("deleted group %s\n", argv[1]);
    return 0;
}

int main(int argc, char **argv)
{
    const char *root = "/etc";
    const char *command;
    int index = 1;
    int result;

#ifdef SLOPUSER_TEST
    if (argc >= 3 && strcmp(argv[1], "--root") == 0) {
        root = argv[2];
        index = 3;
    }
#else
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
    if (db_lock(root) != 0) {
        fprintf(stderr, "%s: cannot lock the database: %s\n", program,
                strerror(errno));
        return 1;
    }
    if (strcmp(command, "add") == 0) {
        /* Shift the command line so the helpers see the command at argv[0]. */
        result = command_add(root, argc - index, argv + index);
    } else if (strcmp(command, "del") == 0) {
        result = command_del(root, argc - index, argv + index);
    } else if (strcmp(command, "passwd") == 0) {
        result = command_passwd(root, argc - index, argv + index);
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
