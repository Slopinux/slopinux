/*
 * Stage 6 #2: user, group and shadow database parsers.
 *
 * The public lookups read the real /etc files, which differ between the host and the
 * QEMU image, so these tests use the internal path-taking variants on files created in
 * the current directory. The host runner gives each run a fresh directory under build/.
 */

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <shadow.h>
#include <slopuserdb.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "libc-test.h"
#include "thread.h"
#include "userdb.h"

#define PASSWD_FILE "slop-userdb-passwd"
#define GROUP_FILE "slop-userdb-group"
#define SHADOW_FILE "slop-userdb-shadow"

static int write_bytes(const char *path, const void *data, size_t length)
{
    const char *bytes = data;
    size_t done = 0;
    int fd;

    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    while (done < length) {
        ssize_t written = write(fd, bytes + done, length - done);

        if (written <= 0) {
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

static int write_repeated(const char *path, int byte, size_t length)
{
    char buffer[4096];
    size_t done = 0;
    int fd;

    memset(buffer, byte, sizeof buffer);
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    while (done < length) {
        size_t chunk = length - done;
        ssize_t written;

        if (chunk > sizeof buffer)
            chunk = sizeof buffer;
        written = write(fd, buffer, chunk);
        if (written <= 0) {
            (void)close(fd);
            return -1;
        }
        done += (size_t)written;
    }
    return close(fd);
}

static void remove_files(void)
{
    (void)unlink(PASSWD_FILE);
    (void)unlink(GROUP_FILE);
    (void)unlink(SHADOW_FILE);
}

static void test_passwd(void)
{
    static const char passwd[] =
        "# a comment is ignored\n"
        "\n"
        "root:x:0:0:root:/root:/bin/sh\n"
        "alice:x:1000:1001:Alice Example:/home/alice:/bin/slopsh\n"
        "bob::1002:1002::/home/bob:\n";
    struct passwd *pw;

    expect(write_text(PASSWD_FILE, passwd) == 0, "userdb: write passwd file");

    errno = 0;
    pw = slop_getpwnam_file(PASSWD_FILE, "alice");
    expect(pw != NULL, "userdb: getpwnam finds alice");
    if (pw != NULL) {
        expect(strcmp(pw->pw_name, "alice") == 0, "userdb: passwd name");
        expect(strcmp(pw->pw_passwd, "x") == 0, "userdb: passwd password field");
        expect(pw->pw_uid == 1000, "userdb: passwd uid");
        expect(pw->pw_gid == 1001, "userdb: passwd gid");
        expect(strcmp(pw->pw_gecos, "Alice Example") == 0, "userdb: passwd gecos");
        expect(strcmp(pw->pw_dir, "/home/alice") == 0, "userdb: passwd home");
        expect(strcmp(pw->pw_shell, "/bin/slopsh") == 0, "userdb: passwd shell");
    }

    pw = slop_getpwuid_file(PASSWD_FILE, 1002);
    expect(pw != NULL, "userdb: getpwuid finds bob");
    if (pw != NULL) {
        expect(strcmp(pw->pw_name, "bob") == 0, "userdb: uid lookup name");
        expect(pw->pw_passwd[0] == '\0', "userdb: empty password field accepted");
        expect(pw->pw_gecos[0] == '\0', "userdb: empty gecos accepted");
        expect(pw->pw_shell[0] == '\0', "userdb: empty shell accepted");
    }

    /* POSIX: a lookup that finds nothing returns NULL and leaves errno alone, so
     * the portable "errno = 0; p = getpwnam(x); if (!p && errno == 0)" works. */
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "nobody") == NULL,
           "userdb: missing name returns NULL");
    expect(errno == 0, "userdb: missing name leaves errno 0");
    errno = EBADF;
    expect(slop_getpwnam_file(PASSWD_FILE, "nobody") == NULL,
           "userdb: missing name returns NULL with errno preset");
    expect(errno == EBADF, "userdb: missing name leaves a preset errno unchanged");
    errno = 0;
    expect(slop_getpwuid_file(PASSWD_FILE, 9999) == NULL,
           "userdb: missing uid returns NULL");
    expect(errno == 0, "userdb: missing uid leaves errno 0");
    errno = EBADF;
    expect(slop_getpwuid_file(PASSWD_FILE, 9999) == NULL,
           "userdb: missing uid returns NULL with errno preset");
    expect(errno == EBADF, "userdb: missing uid leaves a preset errno unchanged");

    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, NULL) == NULL,
           "userdb: NULL name returns NULL");
    expect(errno == EINVAL, "userdb: NULL name sets EINVAL");
    errno = 0;
    expect(slop_getpwnam_file(NULL, "alice") == NULL,
           "userdb: NULL path returns NULL");
    expect(errno == EINVAL, "userdb: NULL path sets EINVAL");
    errno = 0;
    expect(slop_getpwnam_file("slop-userdb-missing", "alice") == NULL,
           "userdb: missing file returns NULL");
    expect(errno == ENOENT, "userdb: missing file sets ENOENT");
}

static void test_passwd_malformed(void)
{
    static const char *const bad[] = {
        "alice:x:1000\n",                       /* too few fields */
        "alice:x:abc:1000::/home/alice:/bin/sh\n", /* non-numeric uid */
        "alice:x:4294967295:1000::/home:/bin/sh\n", /* reserved uid */
        "alice:x:1000:4294967295::/home:/bin/sh\n", /* reserved gid */
        "alice:x:1000:1000::home:/bin/sh\n",    /* relative home */
        "alice:x:1000:1000::/home:bin/sh\n",    /* relative shell */
        "alice:x:1000:1000::/home:/bin/sh:extra\n", /* too many fields */
        "bad/name:x:1000:1000::/home:/bin/sh\n" /* invalid account name */
    };
    size_t i;

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        expect(write_text(PASSWD_FILE, bad[i]) == 0, "userdb: write malformed passwd");
        errno = 0;
        expect(slop_getpwnam_file(PASSWD_FILE, "alice") == NULL,
               "userdb: malformed passwd returns NULL");
        expect(errno == EINVAL, "userdb: malformed passwd sets EINVAL");
    }

    /* A line longer than the 4 KiB limit fails before parsing. */
    {
        char long_line[4099];

        memset(long_line, 'a', sizeof long_line - 2);
        long_line[sizeof long_line - 2] = '\n';
        long_line[sizeof long_line - 1] = '\0';
        expect(write_text(PASSWD_FILE, long_line) == 0, "userdb: write long line");
        errno = 0;
        expect(slop_getpwnam_file(PASSWD_FILE, "alice") == NULL,
               "userdb: over-long line returns NULL");
        expect(errno == EOVERFLOW, "userdb: over-long line sets EOVERFLOW");
    }

    /* Embedded NUL bytes are not valid text. */
    {
        static const char with_nul[] = {'a', ':', 'x', ':', '1', ':', '1', ':', ':',
                                        '/', ':', '/', '\0', 'x', '\n'};

        expect(write_bytes(PASSWD_FILE, with_nul, sizeof with_nul) == 0,
               "userdb: write NUL-containing passwd");
        errno = 0;
        expect(slop_getpwnam_file(PASSWD_FILE, "a") == NULL,
               "userdb: NUL-containing line returns NULL");
        expect(errno == EINVAL, "userdb: NUL-containing line sets EINVAL");
    }
}

static void test_group(void)
{
    static const char groups[] =
        "root:x:0:\n"
        "users:x:100:alice,bob\n"
        "empty:x:200:\n";
    struct group *gr;

    expect(write_text(GROUP_FILE, groups) == 0, "userdb: write group file");

    gr = slop_getgrnam_file(GROUP_FILE, "users");
    expect(gr != NULL, "userdb: getgrnam finds users");
    if (gr != NULL) {
        expect(strcmp(gr->gr_name, "users") == 0, "userdb: group name");
        expect(strcmp(gr->gr_passwd, "x") == 0, "userdb: group password field");
        expect(gr->gr_gid == 100, "userdb: group gid");
        expect(gr->gr_mem[0] != NULL && strcmp(gr->gr_mem[0], "alice") == 0,
               "userdb: first group member");
        expect(gr->gr_mem[1] != NULL && strcmp(gr->gr_mem[1], "bob") == 0,
               "userdb: second group member");
        expect(gr->gr_mem[2] == NULL, "userdb: group member list terminated");
    }

    gr = slop_getgrgid_file(GROUP_FILE, 200);
    expect(gr != NULL, "userdb: getgrgid finds empty");
    if (gr != NULL)
        expect(gr->gr_mem[0] == NULL, "userdb: empty member list accepted");

    errno = 0;
    expect(slop_getgrnam_file(GROUP_FILE, "nobody") == NULL,
           "userdb: missing group returns NULL");
    expect(errno == 0, "userdb: missing group leaves errno 0");
    errno = EBADF;
    expect(slop_getgrnam_file(GROUP_FILE, "nobody") == NULL,
           "userdb: missing group returns NULL with errno preset");
    expect(errno == EBADF, "userdb: missing group leaves a preset errno unchanged");
    errno = 0;
    expect(slop_getgrgid_file(GROUP_FILE, 9999) == NULL,
           "userdb: missing gid returns NULL");
    expect(errno == 0, "userdb: missing gid leaves errno 0");
    errno = 0;
    expect(slop_getgrnam_file("slop-userdb-missing", "users") == NULL,
           "userdb: missing group file returns NULL");
    expect(errno == ENOENT, "userdb: missing group file sets ENOENT");

    expect(write_text(GROUP_FILE, "bad:x:not-a-gid:alice\n") == 0,
           "userdb: write malformed group");
    errno = 0;
    expect(slop_getgrnam_file(GROUP_FILE, "bad") == NULL,
           "userdb: malformed gid returns NULL");
    expect(errno == EINVAL, "userdb: malformed gid sets EINVAL");

    expect(write_text(GROUP_FILE, "bad:x:100:alice,,bob\n") == 0,
           "userdb: write empty group member");
    errno = 0;
    expect(slop_getgrnam_file(GROUP_FILE, "bad") == NULL,
           "userdb: empty group member returns NULL");
    expect(errno == EINVAL, "userdb: empty group member sets EINVAL");
}

static void test_shadow(void)
{
    static const char shadow[] =
        "alice:$6$salt$hash:19000:0:99999:7:14:20000:\n"
        "bob:!:19001::::::\n";
    struct spwd *sp;

    expect(write_text(SHADOW_FILE, shadow) == 0, "userdb: write shadow file");

    sp = slop_getspnam_file(SHADOW_FILE, "alice");
    expect(sp != NULL, "userdb: getspnam finds alice");
    if (sp != NULL) {
        expect(strcmp(sp->sp_namp, "alice") == 0, "userdb: shadow name");
        expect(strcmp(sp->sp_pwdp, "$6$salt$hash") == 0, "userdb: shadow hash");
        expect(sp->sp_lstchg == 19000, "userdb: shadow last change");
        expect(sp->sp_min == 0, "userdb: shadow minimum");
        expect(sp->sp_max == 99999, "userdb: shadow maximum");
        expect(sp->sp_warn == 7, "userdb: shadow warning");
        expect(sp->sp_inact == 14, "userdb: shadow inactivity");
        expect(sp->sp_expire == 20000, "userdb: shadow expiry");
        expect(sp->sp_flag == -1, "userdb: empty shadow flag is -1");
    }

    sp = slop_getspnam_file(SHADOW_FILE, "bob");
    expect(sp != NULL, "userdb: getspnam finds bob");
    if (sp != NULL) {
        expect(sp->sp_lstchg == 19001, "userdb: second shadow entry");
        expect(sp->sp_min == -1 && sp->sp_max == -1,
               "userdb: empty shadow fields are -1");
    }

    errno = 0;
    expect(slop_getspnam_file(SHADOW_FILE, "nobody") == NULL,
           "userdb: missing shadow entry returns NULL");
    expect(errno == 0, "userdb: missing shadow entry leaves errno 0");
    errno = EBADF;
    expect(slop_getspnam_file(SHADOW_FILE, "nobody") == NULL,
           "userdb: missing shadow entry returns NULL with errno preset");
    expect(errno == EBADF, "userdb: missing shadow entry leaves a preset errno unchanged");
    errno = 0;
    expect(slop_getspnam_file("slop-userdb-missing", "alice") == NULL,
           "userdb: missing shadow file returns NULL");
    expect(errno == ENOENT, "userdb: missing shadow file sets ENOENT");

    expect(write_text(SHADOW_FILE, "alice:!:x::::::\n") == 0,
           "userdb: write malformed shadow");
    errno = 0;
    expect(slop_getspnam_file(SHADOW_FILE, "alice") == NULL,
           "userdb: malformed shadow returns NULL");
    expect(errno == EINVAL, "userdb: malformed shadow sets EINVAL");
}

static void test_lifetime_and_alias(void)
{
    static const char passwd[] =
        "alice:x:1000:1001:Alice:/home/alice:/bin/slopsh\n";
    static const char groups[] = "users:x:100:alice\n";
    static const char shadow[] = "alice:!:19000::::::\n";
    struct passwd *pw;
    struct passwd *pw2;
    struct group *gr;
    struct spwd *sp;

    expect(write_text(PASSWD_FILE, passwd) == 0, "userdb: write alias passwd");
    expect(write_text(GROUP_FILE, groups) == 0, "userdb: write alias group");
    expect(write_text(SHADOW_FILE, shadow) == 0, "userdb: write alias shadow");

    pw = slop_getpwnam_file(PASSWD_FILE, "alice");
    expect(pw != NULL, "userdb: alias passwd lookup");
    if (pw == NULL)
        return;

    /* The lookup name points into passwd_data; the shadow lookup must copy it. */
    sp = slop_getspnam_file(SHADOW_FILE, pw->pw_name);
    expect(sp != NULL && strcmp(sp->sp_namp, "alice") == 0,
           "userdb: a lookup name may alias another database's buffer");
    expect(strcmp(pw->pw_dir, "/home/alice") == 0,
           "userdb: a shadow lookup keeps the passwd result valid");

    gr = slop_getgrnam_file(GROUP_FILE, "users");
    expect(gr != NULL, "userdb: alias group lookup");
    if (gr != NULL) {
        expect(strcmp(gr->gr_mem[0], "alice") == 0,
               "userdb: group member list is complete");
    }
    expect(strcmp(pw->pw_dir, "/home/alice") == 0,
           "userdb: a group lookup keeps the passwd result valid");

    /* A lookup in the same database may free the old buffer, but must copy the name. */
    pw2 = slop_getpwnam_file(PASSWD_FILE, pw->pw_name);
    expect(pw2 != NULL && strcmp(pw2->pw_name, "alice") == 0,
           "userdb: a lookup name may alias its own database's buffer");
}

static void test_parser_bounds(void)
{
    struct passwd *pw;
    struct group *gr;
    struct spwd *sp;
    char members[4096];
    size_t pos;
    int i;

    /* A directory is an input error, not a blocking or empty file. */
    (void)rmdir("slop-userdb-dir");
    expect(mkdir("slop-userdb-dir", 0700) == 0, "userdb: make a directory");
    errno = 0;
    expect(slop_getpwnam_file("slop-userdb-dir", "alice") == NULL,
           "userdb: a directory path fails");
    expect(errno == EISDIR, "userdb: a directory path sets EISDIR");
    expect(rmdir("slop-userdb-dir") == 0, "userdb: remove the directory");

    /* A FIFO opened without a writer must not block; it is rejected as non-regular. */
    (void)unlink("slop-userdb-fifo");
    expect(mknod("slop-userdb-fifo", S_IFIFO | 0600, 0) == 0,
           "userdb: make a FIFO");
    errno = 0;
    expect(slop_getpwnam_file("slop-userdb-fifo", "alice") == NULL,
           "userdb: a FIFO path fails");
    expect(errno == EINVAL, "userdb: a FIFO path sets EINVAL");
    expect(unlink("slop-userdb-fifo") == 0, "userdb: remove the FIFO");

    /* A symlink to a regular file is followed. */
    expect(write_text(PASSWD_FILE,
                      "alice:x:1000:1000::/home/alice:/bin/sh\n") == 0,
           "userdb: write passwd for a symlink");
    (void)unlink("slop-userdb-link");
    expect(symlink(PASSWD_FILE, "slop-userdb-link") == 0,
           "userdb: make a database symlink");
    pw = slop_getpwnam_file("slop-userdb-link", "alice");
    expect(pw != NULL && strcmp(pw->pw_name, "alice") == 0,
           "userdb: a symlink to a regular database is followed");
    expect(unlink("slop-userdb-link") == 0, "userdb: remove the symlink");

    /* Exactly 1 MiB is accepted; one byte more is E2BIG. */
    expect(write_repeated(PASSWD_FILE, '\n', 1024UL * 1024UL) == 0,
           "userdb: write an exactly 1 MiB file");
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "alice") == NULL,
           "userdb: an exactly 1 MiB file is parsed");
    expect(errno == 0, "userdb: an exactly 1 MiB file has no entries");

    /* A 4 KiB line is accepted; 4 KiB + 1 is EOVERFLOW. */
    {
        char line[4096 + 64];
        const char alice[] = "alice:x:1000:1000::/home/alice:/bin/sh\n";

        line[0] = '#';
        memset(line + 1, 'a', 4094);
        line[4095] = '\n';
        memcpy(line + 4096, alice, sizeof alice - 1);
        expect(write_bytes(PASSWD_FILE, line, 4096 + sizeof alice - 1) == 0,
               "userdb: write a 4 KiB comment line");
        pw = slop_getpwnam_file(PASSWD_FILE, "alice");
        expect(pw != NULL, "userdb: a 4 KiB line is accepted");
    }

    /* The largest accepted uid/gid is one below the reserved (uid_t)-1. */
    expect(write_text(PASSWD_FILE,
                      "max:x:4294967294:4294967294::/home/max:/bin/sh\n") == 0,
           "userdb: write maximum ids");
    pw = slop_getpwnam_file(PASSWD_FILE, "max");
    expect(pw != NULL && pw->pw_uid == (uid_t)4294967294UL &&
           pw->pw_gid == (gid_t)4294967294UL,
           "userdb: maximum uid and gid are accepted");

    /* A file above the 1 MiB limit fails before it is read into memory. */
    expect(write_repeated(PASSWD_FILE, 'a', (1024UL * 1024UL) + 1) == 0,
           "userdb: write an over-large file");
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "alice") == NULL,
           "userdb: an over-large file fails");
    expect(errno == E2BIG, "userdb: an over-large file sets E2BIG");

    /* Exactly 4 KiB is accepted; the malformed-line test rejects one byte more. */
    {
        static const char prefix[] = "alice:x:1000:1000::/";
        static const char suffix[] = ":/bin/sh";
        char line[4099];
        size_t prefix_length = strlen(prefix);
        size_t suffix_length = strlen(suffix);
        size_t fill = 4096 - prefix_length - suffix_length;

        memcpy(line, prefix, prefix_length);
        memset(line + prefix_length, 'a', fill);
        memcpy(line + prefix_length + fill, suffix, suffix_length);
        line[4096] = '\n';
        line[4097] = '\0';
        expect(write_text(PASSWD_FILE, line) == 0,
               "userdb: write an exactly 4 KiB passwd line");
        pw = slop_getpwnam_file(PASSWD_FILE, "alice");
        expect(pw != NULL && strlen(pw->pw_dir) == 1 + fill,
               "userdb: an exactly 4 KiB line is accepted");
    }

    /* 256 group members are accepted; the 257th is rejected. */
    pos = (size_t)snprintf(members, sizeof members, "many:x:500:");
    for (i = 0; i < 256; i++)
        pos += (size_t)snprintf(members + pos, sizeof members - pos, "%su%d",
                                i == 0 ? "" : ",", i);
    pos += (size_t)snprintf(members + pos, sizeof members - pos, "\n");
    expect(write_text(GROUP_FILE, members) == 0, "userdb: write 256 group members");
    gr = slop_getgrnam_file(GROUP_FILE, "many");
    expect(gr != NULL, "userdb: 256 group members are accepted");
    if (gr != NULL) {
        int count = 0;

        while (gr->gr_mem[count] != NULL)
            count++;
        expect(count == 256, "userdb: all 256 group members are returned");
    }

    pos = (size_t)snprintf(members, sizeof members, "many:x:500:");
    for (i = 0; i < 257; i++)
        pos += (size_t)snprintf(members + pos, sizeof members - pos, "%su%d",
                                i == 0 ? "" : ",", i);
    pos += (size_t)snprintf(members + pos, sizeof members - pos, "\n");
    expect(write_text(GROUP_FILE, members) == 0, "userdb: write 257 group members");
    errno = 0;
    expect(slop_getgrnam_file(GROUP_FILE, "many") == NULL,
           "userdb: 257 group members are rejected");
    expect(errno == EINVAL, "userdb: 257 group members set EINVAL");

    /* Shadow day fields: the maximum and -1 are accepted, overflow and -2 are not. */
    expect(write_text(SHADOW_FILE,
                      "max:!:2147483647:-1:2147483647:-1:-1:-1:-1\n") == 0,
           "userdb: write maximum shadow values");
    sp = slop_getspnam_file(SHADOW_FILE, "max");
    expect(sp != NULL && sp->sp_lstchg == 2147483647 &&
           sp->sp_min == -1 && sp->sp_max == 2147483647,
           "userdb: shadow maximum and -1 are accepted");
    expect(write_text(SHADOW_FILE, "bad:!:2147483648::::::\n") == 0,
           "userdb: write shadow overflow");
    errno = 0;
    expect(slop_getspnam_file(SHADOW_FILE, "bad") == NULL,
           "userdb: shadow overflow is rejected");
    expect(errno == EINVAL, "userdb: shadow overflow sets EINVAL");
    expect(write_text(SHADOW_FILE, "bad:!:-2::::::\n") == 0,
           "userdb: write shadow negative value");
    errno = 0;
    expect(slop_getspnam_file(SHADOW_FILE, "bad") == NULL,
           "userdb: shadow -2 is rejected");
    expect(errno == EINVAL, "userdb: shadow -2 sets EINVAL");

    /* CRLF, comments and blank lines are accepted in all databases. */
    expect(write_text(PASSWD_FILE,
                      "# comment\r\n\r\nalice:x:1000:1000::/home/alice:/bin/sh\r\n") == 0,
           "userdb: write CRLF passwd file");
    pw = slop_getpwnam_file(PASSWD_FILE, "alice");
    expect(pw != NULL && strcmp(pw->pw_dir, "/home/alice") == 0,
           "userdb: CRLF passwd file parses");
    expect(write_text(GROUP_FILE,
                      "# comment\r\n\r\nusers:x:100:alice,bob\r\n") == 0,
           "userdb: write CRLF group file");
    gr = slop_getgrnam_file(GROUP_FILE, "users");
    expect(gr != NULL && strcmp(gr->gr_mem[0], "alice") == 0,
           "userdb: CRLF group file parses");
    expect(write_text(SHADOW_FILE,
                      "# comment\r\n\r\nalice:!:19000::::::\r\n") == 0,
           "userdb: write CRLF shadow file");
    sp = slop_getspnam_file(SHADOW_FILE, "alice");
    expect(sp != NULL && sp->sp_lstchg == 19000,
           "userdb: CRLF shadow file parses");

    /* A malformed line after the match still fails the whole lookup. */
    expect(write_text(PASSWD_FILE,
                      "alice:x:1000:1000::/home/alice:/bin/sh\nmalformed\n") == 0,
           "userdb: write passwd with a malformed tail");
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "alice") == NULL,
           "userdb: a malformed tail fails the passwd lookup");
    expect(errno == EINVAL, "userdb: a malformed tail sets EINVAL");

    /* Invalid paths and names are rejected. */
    expect(write_text(PASSWD_FILE,
                      "alice:x:1000:1000::/home/../root:/bin/sh\n") == 0,
           "userdb: write a path with ..");
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "alice") == NULL,
           "userdb: a path with .. is rejected");
    expect(errno == EINVAL, "userdb: a path with .. sets EINVAL");
    expect(write_text(PASSWD_FILE,
                      "alice:x:1000:1000::/home/\t:/bin/sh\n") == 0,
           "userdb: write a path with a control byte");
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "alice") == NULL,
           "userdb: a path with a control byte is rejected");
    expect(errno == EINVAL, "userdb: a control byte sets EINVAL");

    /* A 256-byte name is accepted; 257 bytes and a leading . or - are rejected. */
    {
        char name[258];
        char line[512];

        memset(name, 'a', 256);
        name[256] = '\0';
        snprintf(line, sizeof line, "%s:x:1000:1000::/home:/bin/sh\n", name);
        expect(write_text(PASSWD_FILE, line) == 0, "userdb: write a 256-byte name");
        pw = slop_getpwnam_file(PASSWD_FILE, name);
        expect(pw != NULL && strlen(pw->pw_name) == 256,
               "userdb: a 256-byte name is accepted");
        name[256] = 'a';
        name[257] = '\0';
        snprintf(line, sizeof line, "%s:x:1000:1000::/home:/bin/sh\n", name);
        expect(write_text(PASSWD_FILE, line) == 0, "userdb: write a 257-byte name");
        errno = 0;
        expect(slop_getpwnam_file(PASSWD_FILE, name) == NULL,
               "userdb: a 257-byte name is rejected");
        expect(errno == EINVAL, "userdb: a 257-byte name sets EINVAL");
        expect(write_text(PASSWD_FILE,
                          ".alice:x:1000:1000::/home:/bin/sh\n") == 0,
               "userdb: write a leading-dot name");
        errno = 0;
        expect(slop_getpwnam_file(PASSWD_FILE, ".alice") == NULL,
               "userdb: a leading-dot name is rejected");
        expect(errno == EINVAL, "userdb: a leading-dot name sets EINVAL");
        expect(write_text(PASSWD_FILE,
                          "-alice:x:1000:1000::/home:/bin/sh\n") == 0,
               "userdb: write a leading-dash name");
        errno = 0;
        expect(slop_getpwnam_file(PASSWD_FILE, "-alice") == NULL,
               "userdb: a leading-dash name is rejected");
        expect(errno == EINVAL, "userdb: a leading-dash name sets EINVAL");
    }

    errno = 0;
    expect(slop_getgrnam_file(GROUP_FILE, NULL) == NULL,
           "userdb: NULL group name returns NULL");
    expect(errno == EINVAL, "userdb: NULL group name sets EINVAL");
    errno = 0;
    expect(slop_getspnam_file(SHADOW_FILE, NULL) == NULL,
           "userdb: NULL shadow name returns NULL");
    expect(errno == EINVAL, "userdb: NULL shadow name sets EINVAL");
}


static void test_grouplist(void)
{
    static const char groups[] =
        "root:x:0:\n"
        "users:x:100:alice,bob\n"
        "guest:x:200:alice\n";
    gid_t list[8];
    int count;

    expect(write_text(GROUP_FILE, groups) == 0, "userdb: write grouplist file");
    count = slop_getgrouplist_file(GROUP_FILE, "alice", 1000, list, 8);
    expect(count == 3, "userdb: grouplist includes base and matching groups");
    if (count == 3) {
        expect(list[0] == 1000, "userdb: grouplist base is first");
        expect((list[1] == 100 && list[2] == 200) ||
               (list[1] == 200 && list[2] == 100),
               "userdb: grouplist has both matching groups");
    }
    count = slop_getgrouplist_file(GROUP_FILE, "alice", 100, list, 8);
    expect(count == 2 && list[0] == 100 && list[1] == 200,
           "userdb: grouplist does not duplicate the base gid");
    count = slop_getgrouplist_file(GROUP_FILE, "nobody", 1000, list, 8);
    expect(count == 1 && list[0] == 1000,
           "userdb: grouplist without memberships is just the base");
    errno = 0;
    expect(slop_getgrouplist_file(GROUP_FILE, "alice", 1000, list, 1) == -1,
           "userdb: grouplist rejects a too-small list");
    expect(errno == E2BIG, "userdb: grouplist too small sets E2BIG");
    errno = 0;
    expect(slop_getgrouplist_file("slop-userdb-missing", "alice", 1000, list, 8) == -1,
           "userdb: grouplist missing file fails");
    expect(errno == ENOENT, "userdb: grouplist missing file sets ENOENT");
    errno = 0;
    expect(slop_getgrouplist_file(GROUP_FILE, "bad/name", 1000, list, 8) == -1,
           "userdb: grouplist rejects an invalid name");
    expect(errno == EINVAL, "userdb: grouplist invalid name sets EINVAL");
}

struct problem_log {
    int count;
    unsigned long lines[4];
    char reasons[4][64];
    char path[64];
};

static void log_problem(void *context, const char *path, unsigned long line,
                        const char *reason)
{
    struct problem_log *log = context;

    if (log->count < 4) {
        log->lines[log->count] = line;
        (void)snprintf(log->reasons[log->count], sizeof log->reasons[0], "%s", reason);
    }
    (void)snprintf(log->path, sizeof log->path, "%s", path);
    log->count++;
}

static int error_is(const char *expected)
{
    char text[512];

    return slop_userdb_error(text, sizeof text) == 0 && strcmp(text, expected) == 0;
}

static int run_reader(void *(*read_db)(void *))
{
    struct slop_thread t = {0};
    void *result = NULL;
    if (slop_thread_start(&t, read_db, &t) != 0)
        return 0;
    if (slop_thread_join(&t, &result) != 0)
        _exit(1);
    return result == &t;
}

static void *read_bob(void *arg)
{
    char text[128];
    int fresh = slop_userdb_error(text, sizeof text) == -1 && text[0] == '\0';
    struct passwd *pw = slop_getpwuid_file(PASSWD_FILE, 1002);
    struct group *gr = slop_getgrgid_file(GROUP_FILE, 102);
    struct spwd *sp = slop_getspnam_file(SHADOW_FILE, "bob");
    if (pw == NULL || gr == NULL || sp == NULL || strcmp(pw->pw_name, "bob") != 0 ||
        strcmp(gr->gr_name, "other") != 0 || gr->gr_mem[0] == NULL ||
        strcmp(gr->gr_mem[0], "bob") != 0 || gr->gr_mem[1] != NULL ||
        strcmp(sp->sp_namp, "bob") != 0)
        return NULL;
    if (slop_userdb_validate(SLOP_USERDB_PASSWD, "worker", "bad", 3, NULL, NULL) != 1 ||
        !error_is("worker:1: expected 7 colon-separated fields"))
        return NULL;
    return fresh ? arg : NULL;
}

static void *read_oversized_passwd(void *arg)
{
    return slop_getpwnam_file(PASSWD_FILE, "alice") == NULL && errno == EOVERFLOW
               ? arg : NULL;
}

static void *read_oversized_group(void *arg)
{
    return slop_getgrgid_file(GROUP_FILE, 0) == NULL && errno == EOVERFLOW
               ? arg : NULL;
}

static void *read_oversized_shadow(void *arg)
{
    return slop_getspnam_file(SHADOW_FILE, "alice") == NULL && errno == EOVERFLOW
               ? arg : NULL;
}

static void test_reader_isolation(void)
{
    if (write_text(PASSWD_FILE, "alice:x:1001:101::/:/bin/sh\nbob:x:1002:102::/:/bin/sh\n") ||
        write_text(GROUP_FILE, "users:x:101:alice,bob\nother:x:102:bob\n") ||
        write_text(SHADOW_FILE, "alice:!:19000::::::\nbob:!:19001::::::\n")) {
        expect(0, "userdb: write worker fixtures");
        return;
    }
    struct passwd *pw = slop_getpwnam_file(PASSWD_FILE, "alice");
    struct group *gr = slop_getgrnam_file(GROUP_FILE, "users");
    struct spwd *sp = slop_getspnam_file(SHADOW_FILE, "alice");
    expect(slop_userdb_validate(SLOP_USERDB_PASSWD, "creator", "bad", 3, NULL, NULL) == 1,
           "userdb: seed creator diagnostic");
    expect(run_reader(read_bob), "userdb: worker starts without inherited diagnostics");
    expect(pw != NULL && pw->pw_uid == 1001 && strcmp(pw->pw_name, "alice") == 0,
           "userdb: worker preserves creator passwd");
    expect(gr != NULL && gr->gr_gid == 101 && gr->gr_mem[0] != NULL &&
           strcmp(gr->gr_mem[0], "alice") == 0 && gr->gr_mem[1] != NULL &&
           strcmp(gr->gr_mem[1], "bob") == 0 && gr->gr_mem[2] == NULL,
           "userdb: worker preserves creator group members");
    expect(sp != NULL && sp->sp_lstchg == 19000 && strcmp(sp->sp_namp, "alice") == 0,
           "userdb: worker preserves creator shadow");
    expect(error_is("creator:1: expected 7 colon-separated fields"),
           "userdb: worker preserves creator diagnostic");

    if (libc_test_malloc_limited) {
        /* Each database has its own thread-local buffer. 40 workers of one kind leak
         * more than the 32 MiB address-space limit if its cleanup free is missing. */
        int ok = write_repeated(PASSWD_FILE, 'x', 1024 * 1024) == 0 &&
                 write_repeated(GROUP_FILE, 'x', 1024 * 1024) == 0 &&
                 write_repeated(SHADOW_FILE, 'x', 1024 * 1024) == 0;
        for (int i = 0; ok && i < 40; i++)
            ok = run_reader(read_oversized_passwd);
        for (int i = 0; ok && i < 40; i++)
            ok = run_reader(read_oversized_group);
        for (int i = 0; ok && i < 40; i++)
            ok = run_reader(read_oversized_shadow);
        expect(ok, "userdb: worker exit releases passwd, group and shadow storage after parse failure");
    }
}

/* D-077: the location of the first problem, the validator and the file check. */
static void test_diagnostics(void)
{
    static const char two_bad[] =
        "root:x:0:0:root:/root:/bin/sh\n"
        "mallory:x:1001\n"
        "# a comment keeps its line number\n"
        "bob:x:abc:1::/:/bin/sh\n";
    char text[512];
    struct problem_log log;
    struct passwd *pw;
    struct group *gr;

    expect(write_text(PASSWD_FILE,
                      "root:x:0:0:root:/root:/bin/sh\n\nmallory:x:1001\n") == 0,
           "userdb: write passwd with a truncated third line");
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "root") == NULL && errno == EINVAL,
           "userdb: a truncated line fails the lookup with EINVAL");
    expect(error_is(PASSWD_FILE ":3: expected 7 colon-separated fields"),
           "userdb: the failure names FILE:LINE and the reason");

    expect(write_text(PASSWD_FILE, "root:x:0:0:root:/root:/bin/sh\n") == 0,
           "userdb: write a valid passwd");
    expect(slop_getpwnam_file(PASSWD_FILE, "root") != NULL,
           "userdb: a valid passwd is read");
    text[0] = 'x';
    expect(slop_userdb_error(text, sizeof text) == -1 && text[0] == '\0',
           "userdb: a successful lookup clears the failure record");
    expect(write_text(PASSWD_FILE, "mallory:x:1001\n") == 0,
           "userdb: write a malformed passwd again");
    (void)slop_getpwnam_file(PASSWD_FILE, "root");
    expect(write_text(PASSWD_FILE, "root:x:0:0:root:/root:/bin/sh\n") == 0,
           "userdb: write a valid passwd again");
    expect(slop_getpwnam_file(PASSWD_FILE, "nobody") == NULL,
           "userdb: a missing entry is not found");
    expect(slop_userdb_error(text, sizeof text) == -1,
           "userdb: not found is not a failure and clears the record");

    expect(slop_getpwnam_file("slop-userdb-missing", "root") == NULL,
           "userdb: a missing file fails");
    expect(error_is("slop-userdb-missing: No such file or directory"),
           "userdb: a missing file is reported without a line");

    {
        char long_line[4099];

        memset(long_line, 'a', sizeof long_line - 2);
        long_line[sizeof long_line - 2] = '\n';
        long_line[sizeof long_line - 1] = '\0';
        expect(write_text(SHADOW_FILE, long_line) == 0, "userdb: write a long shadow line");
        expect(slop_getspnam_file(SHADOW_FILE, "alice") == NULL,
               "userdb: an over-long shadow line fails");
        expect(error_is(SHADOW_FILE ":1: line longer than 4096 bytes"),
               "userdb: an over-long line is reported with its line");
    }
    expect(write_text(GROUP_FILE, "root:x:0:\nusers:x:100:alice,,bob\n") == 0,
           "userdb: write a group with an empty member");
    expect(slop_getgrgid_file(GROUP_FILE, 0) == NULL,
           "userdb: an empty member fails the gid lookup");
    expect(error_is(GROUP_FILE ":2: invalid member name"),
           "userdb: a bad member is reported with its line");
    expect(write_text(SHADOW_FILE, "alice:!:19000:0:x::::\n") == 0,
           "userdb: write a shadow line with a bad maximum");
    expect(slop_getspnam_file(SHADOW_FILE, "alice") == NULL,
           "userdb: a bad shadow field fails");
    expect(error_is(SHADOW_FILE ":1: invalid maximum age"),
           "userdb: the shadow field is named");
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "bad/name") == NULL && errno == EINVAL,
           "userdb: an invalid lookup name is EINVAL");
    expect(error_is(PASSWD_FILE ": invalid lookup name"),
           "userdb: an invalid lookup name is reported against the file");

    /* The validator checks every line and reports each problem. */
    memset(&log, 0, sizeof log);
    expect(slop_userdb_validate(SLOP_USERDB_PASSWD, "/etc/passwd", two_bad,
                                sizeof two_bad - 1, log_problem, &log) == 2,
           "userdb: the validator counts two problems");
    expect(log.count == 2 && log.lines[0] == 2 && log.lines[1] == 4,
           "userdb: the validator reports both line numbers");
    expect(strcmp(log.reasons[0], "expected 7 colon-separated fields") == 0 &&
               strcmp(log.reasons[1], "invalid uid") == 0,
           "userdb: the validator reports both reasons");
    expect(strcmp(log.path, "/etc/passwd") == 0,
           "userdb: the validator reports the given file name");
    expect(error_is("/etc/passwd:2: expected 7 colon-separated fields"),
           "userdb: the validator records the first problem");
    expect(slop_userdb_validate(SLOP_USERDB_PASSWD, "/etc/passwd", two_bad, 30, NULL,
                                NULL) == 0,
           "userdb: the valid first line alone validates");
    expect(slop_userdb_validate(SLOP_USERDB_GROUP, "/etc/group", NULL, 0, NULL,
                                NULL) == 0,
           "userdb: an empty file validates");
    expect(slop_userdb_validate(SLOP_USERDB_SHADOW, "/etc/shadow",
                                "a:b:1:2:3:4:5:6:7\nb:c\n", 20, NULL, NULL) == 1,
           "userdb: a short shadow line fails validation");
    errno = 0;
    expect(slop_userdb_validate(0, "/etc/passwd", "", 0, NULL, NULL) == -1 &&
               errno == EINVAL,
           "userdb: an unknown kind is EINVAL");
    {
        static const char nul_line[] = "a:x:1:1::/:/\0\nb:x:2:2::/:/\n";

        memset(&log, 0, sizeof log);
        expect(slop_userdb_validate(SLOP_USERDB_PASSWD, "p", nul_line,
                                    sizeof nul_line - 1, log_problem, &log) == 1 &&
                   log.lines[0] == 1 && strcmp(log.reasons[0], "NUL byte in line") == 0,
               "userdb: the validator reports an embedded NUL and goes on");
    }

    /* Validation must not disturb earlier lookup results. */
    expect(write_text(PASSWD_FILE, "alice:x:1000:1000::/home/alice:/bin/sh\n") == 0,
           "userdb: write passwd for the lifetime check");
    expect(write_text(GROUP_FILE, "users:x:100:alice,bob\n") == 0,
           "userdb: write group for the lifetime check");
    pw = slop_getpwnam_file(PASSWD_FILE, "alice");
    gr = slop_getgrnam_file(GROUP_FILE, "users");
    expect(pw != NULL && gr != NULL, "userdb: lifetime lookups succeed");
    (void)slop_userdb_validate(SLOP_USERDB_GROUP, "g", "x:x:1:carol,dave\n", 17, NULL,
                               NULL);
    (void)slop_userdb_validate(SLOP_USERDB_PASSWD, "p", "zed:x:9:9::/z:/z\n", 17, NULL,
                               NULL);
    expect(pw != NULL && strcmp(pw->pw_name, "alice") == 0 &&
               strcmp(pw->pw_dir, "/home/alice") == 0,
           "userdb: validation keeps the passwd result");
    expect(gr != NULL && strcmp(gr->gr_mem[0], "alice") == 0 &&
               strcmp(gr->gr_mem[1], "bob") == 0 && gr->gr_mem[2] == NULL,
           "userdb: validation keeps the group member list");

    /* The file check reads like a lookup and reports like the validator. */
    expect(slop_userdb_check_file(SLOP_USERDB_PASSWD, PASSWD_FILE, NULL, NULL) == 0,
           "userdb: a valid file checks clean");
    expect(write_text(PASSWD_FILE, two_bad) == 0, "userdb: write two bad lines");
    memset(&log, 0, sizeof log);
    expect(slop_userdb_check_file(SLOP_USERDB_PASSWD, PASSWD_FILE, log_problem,
                                  &log) == 2 &&
               log.lines[0] == 2 && log.lines[1] == 4,
           "userdb: the file check reports every bad line");
    memset(&log, 0, sizeof log);
    expect(slop_userdb_check_file(SLOP_USERDB_SHADOW, "slop-userdb-missing",
                                  log_problem, &log) == 1 &&
               log.lines[0] == 0 &&
               strcmp(log.reasons[0], "No such file or directory") == 0,
           "userdb: a missing file is one problem without a line");
}

/*
 * D-076, as root (run-test-libc in QEMU): every lookup is trusted, so root-owned
 * scratch files with unsafe permissions, links or ownership are refused with EPERM.
 */
static void test_trust_as_root(void)
{
    static const char root_line[] = "root:x:0:0:root:/root:/bin/sh\n";

    if (geteuid() != 0)
        return;
    expect(write_text(PASSWD_FILE, root_line) == 0 && chmod(PASSWD_FILE, 0644) == 0,
           "userdb: write a root-owned 0644 passwd");
    expect(slop_getpwnam_file(PASSWD_FILE, "root") != NULL,
           "userdb: root reads a root-owned 0644 passwd");
    expect(chmod(PASSWD_FILE, 0664) == 0, "userdb: make passwd group-writable");
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "root") == NULL && errno == EPERM,
           "userdb: root refuses a group-writable passwd with EPERM");
    expect(error_is(PASSWD_FILE ": untrusted file: writable by group or others"),
           "userdb: a group-writable passwd is reported as untrusted");
    expect(chmod(PASSWD_FILE, 0646) == 0, "userdb: make passwd world-writable");
    errno = 0;
    expect(slop_getpwuid_file(PASSWD_FILE, 0) == NULL && errno == EPERM,
           "userdb: root refuses a world-writable passwd");
    expect(chmod(PASSWD_FILE, 0644) == 0, "userdb: restore passwd mode");
    (void)unlink("slop-userdb-hardlink");
    expect(link(PASSWD_FILE, "slop-userdb-hardlink") == 0,
           "userdb: give passwd a second hard link");
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "root") == NULL && errno == EPERM,
           "userdb: root refuses a hard-linked passwd");
    expect(error_is(PASSWD_FILE ": untrusted file: more than one hard link"),
           "userdb: a hard-linked passwd is reported");
    expect(unlink("slop-userdb-hardlink") == 0, "userdb: remove the second link");
    expect(chown(PASSWD_FILE, 1000, 0) == 0, "userdb: give passwd to uid 1000");
    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "root") == NULL && errno == EPERM,
           "userdb: root refuses a passwd not owned by root");
    expect(error_is(PASSWD_FILE ": untrusted file: not owned by root"),
           "userdb: a non-root-owned passwd is reported");
    expect(slop_userdb_check_file(SLOP_USERDB_PASSWD, PASSWD_FILE, NULL, NULL) == 1,
           "userdb: the file check counts an untrusted file as one problem");
    expect(chown(PASSWD_FILE, 0, 0) == 0, "userdb: give passwd back to root");
    expect(slop_getpwnam_file(PASSWD_FILE, "root") != NULL,
           "userdb: the restored passwd is read again");

    expect(write_text(GROUP_FILE, "root:x:0:\n") == 0 && chmod(GROUP_FILE, 0666) == 0,
           "userdb: write a world-writable group");
    errno = 0;
    expect(slop_getgrnam_file(GROUP_FILE, "root") == NULL && errno == EPERM,
           "userdb: root refuses a world-writable group");

    expect(write_text(SHADOW_FILE, "root:!:19000::::::\n") == 0 &&
               chmod(SHADOW_FILE, 0600) == 0,
           "userdb: write a 0600 shadow");
    expect(slop_getspnam_file(SHADOW_FILE, "root") != NULL,
           "userdb: root reads a 0600 shadow");
    expect(chmod(SHADOW_FILE, 0640) == 0, "userdb: make shadow group-readable");
    errno = 0;
    expect(slop_getspnam_file(SHADOW_FILE, "root") == NULL && errno == EPERM,
           "userdb: root refuses a group-readable shadow");
    expect(error_is(SHADOW_FILE ": untrusted file: shadow is accessible by group or others"),
           "userdb: a group-readable shadow is reported");
    expect(chmod(SHADOW_FILE, 0604) == 0, "userdb: make shadow world-readable");
    errno = 0;
    expect(slop_getspnam_file(SHADOW_FILE, "root") == NULL && errno == EPERM,
           "userdb: root refuses a world-readable shadow");
    expect(chmod(SHADOW_FILE, 0400) == 0, "userdb: make shadow 0400");
    expect(slop_getspnam_file(SHADOW_FILE, "root") != NULL,
           "userdb: root reads a 0400 shadow");
    expect(chmod(SHADOW_FILE, 0600) == 0, "userdb: restore shadow mode");
}


/*
 * The explicit switch: an unprivileged process reads without the check until it opts
 * in; then the same rules apply with its own uid as the owner. Run in a child because
 * the switch is process-wide and cannot be turned off. Root can never relax the owner.
 */
static void *check_trust(void *arg)
{
    errno = 0;
    if (slop_getpwuid_file(PASSWD_FILE, 0) != NULL || errno != EPERM ||
        !error_is(PASSWD_FILE ": untrusted file: writable by group or others"))
        return NULL;
    return arg;
}

static void test_trust_switch(void)
{
    pid_t pid;
    int status = 0;

    if (geteuid() == 0) {
        errno = 0;
        expect(slop_userdb_require_trusted(1000) == -1 && errno == EPERM,
               "userdb: root cannot relax the trusted owner");
        expect(write_text(PASSWD_FILE, "root:x:0:0:root:/root:/bin/sh\n") == 0 &&
                   chown(PASSWD_FILE, 1000, 0) == 0,
               "userdb: write a passwd owned by uid 1000");
        errno = 0;
        expect(slop_getpwnam_file(PASSWD_FILE, "root") == NULL && errno == EPERM,
               "userdb: a refused relaxation keeps root as the owner");
        expect(chown(PASSWD_FILE, 0, 0) == 0, "userdb: give passwd back to root");
        return;
    }
    expect(write_text(PASSWD_FILE, "root:x:0:0:root:/root:/bin/sh\n") == 0 &&
               chmod(PASSWD_FILE, 0664) == 0,
           "userdb: write a group-writable passwd as a user");
    expect(slop_getpwnam_file(PASSWD_FILE, "root") != NULL,
           "userdb: an unprivileged reader does not check trust by default");
    pid = fork();
    expect(pid >= 0, "userdb: fork for the trust switch");
    if (pid == 0) {
        if (slop_userdb_require_trusted(geteuid()) != 0)
            _exit(1);
        if (!run_reader(check_trust))
            _exit(15);
        errno = 0;
        if (slop_getpwnam_file(PASSWD_FILE, "root") != NULL || errno != EPERM)
            _exit(2);
        if (!error_is(PASSWD_FILE ": untrusted file: writable by group or others"))
            _exit(3);
        if (chmod(PASSWD_FILE, 0644) != 0 ||
            slop_getpwnam_file(PASSWD_FILE, "root") == NULL)
            _exit(4);
        (void)unlink("slop-userdb-hardlink");
        if (link(PASSWD_FILE, "slop-userdb-hardlink") != 0)
            _exit(5);
        errno = 0;
        if (slop_getpwuid_file(PASSWD_FILE, 0) != NULL || errno != EPERM)
            _exit(6);
        if (unlink("slop-userdb-hardlink") != 0)
            _exit(7);
        if (write_text(SHADOW_FILE, "root:!:19000::::::\n") != 0 ||
            chmod(SHADOW_FILE, 0640) != 0)
            _exit(8);
        errno = 0;
        if (slop_getspnam_file(SHADOW_FILE, "root") != NULL || errno != EPERM)
            _exit(9);
        if (chmod(SHADOW_FILE, 0600) != 0 ||
            slop_getspnam_file(SHADOW_FILE, "root") == NULL)
            _exit(10);
        if (slop_userdb_check_file(SLOP_USERDB_SHADOW, SHADOW_FILE, NULL, NULL) != 0)
            _exit(11);
        if (slop_userdb_require_trusted(geteuid() + 1) != 0)
            _exit(12);
        errno = 0;
        if (slop_getpwnam_file(PASSWD_FILE, "root") != NULL || errno != EPERM)
            _exit(13);
        if (!error_is(PASSWD_FILE ": untrusted file: not owned by the trusted owner"))
            _exit(14);
        _exit(0);
    }
    if (pid > 0) {
        if (waitpid(pid, &status, 0) != pid)
            status = -1;
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
            (void)fprintf(stderr, "userdb: trust switch child status %d\n", status);
        expect(WIFEXITED(status) && WEXITSTATUS(status) == 0,
               "userdb: the trust switch applies the owner, mode and link rules");
    }
}

void test_userdb(void)
{
    remove_files();
    test_passwd();
    test_passwd_malformed();
    test_group();
    test_shadow();
    test_lifetime_and_alias();
    test_parser_bounds();
    test_grouplist();
    test_diagnostics();
    test_reader_isolation();
    test_trust_as_root();
    test_trust_switch();
    remove_files();
}
