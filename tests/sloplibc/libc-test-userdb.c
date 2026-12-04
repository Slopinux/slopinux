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
#include <stddef.h>
#include <string.h>
#include <unistd.h>

#include "libc-test.h"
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

    errno = 0;
    expect(slop_getpwnam_file(PASSWD_FILE, "nobody") == NULL,
           "userdb: missing name returns NULL");
    expect(errno == ENOENT, "userdb: missing name sets ENOENT");
    errno = 0;
    expect(slop_getpwuid_file(PASSWD_FILE, 9999) == NULL,
           "userdb: missing uid returns NULL");
    expect(errno == ENOENT, "userdb: missing uid sets ENOENT");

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
    expect(errno == ENOENT, "userdb: missing group sets ENOENT");
    errno = 0;
    expect(slop_getgrgid_file(GROUP_FILE, 9999) == NULL,
           "userdb: missing gid returns NULL");
    expect(errno == ENOENT, "userdb: missing gid sets ENOENT");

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
    expect(errno == ENOENT, "userdb: missing shadow entry sets ENOENT");

    expect(write_text(SHADOW_FILE, "alice:!:x::::::\n") == 0,
           "userdb: write malformed shadow");
    errno = 0;
    expect(slop_getspnam_file(SHADOW_FILE, "alice") == NULL,
           "userdb: malformed shadow returns NULL");
    expect(errno == EINVAL, "userdb: malformed shadow sets EINVAL");
}

void test_userdb(void)
{
    remove_files();
    test_passwd();
    test_passwd_malformed();
    test_group();
    test_shadow();
    remove_files();
}
