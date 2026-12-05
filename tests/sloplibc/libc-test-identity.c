/*
 * Stage 6 #2b: identity syscalls and terminal helpers.
 *
 * Real credential changes run in forked children so the libc-test process (PID 1 in
 * QEMU) keeps its own credentials. The supplementary-group parser is tested through the
 * path-taking internal API on a file under build/.
 */

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "libc-test.h"
#include "userdb.h"

#define GROUP_FILE "slop-identity-group"

static int write_text(const char *path, const char *text)
{
    size_t length = strlen(text);
    size_t done = 0;
    int fd;

    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    while (done < length) {
        ssize_t written = write(fd, text + done, length - done);

        if (written <= 0) {
            (void)close(fd);
            return -1;
        }
        done += (size_t)written;
    }
    return close(fd);
}

static int child_status(pid_t pid)
{
    int status = 0;

    if (waitpid(pid, &status, 0) != pid)
        return -1;
    if (!WIFEXITED(status))
        return -1;
    return WEXITSTATUS(status);
}

static void test_current_identity(void)
{
    uid_t ruid = (uid_t)-1;
    uid_t euid = (uid_t)-1;
    uid_t suid = (uid_t)-1;
    gid_t rgid = (gid_t)-1;
    gid_t egid = (gid_t)-1;
    gid_t sgid = (gid_t)-1;

    expect(geteuid() == getuid(), "identity: effective uid starts as real uid");
    expect(getegid() == getgid(), "identity: effective gid starts as real gid");
    expect(getresuid(&ruid, &euid, &suid) == 0, "identity: getresuid succeeds");
    expect(ruid == getuid() && euid == geteuid() && suid == getuid(),
           "identity: getresuid matches the starting ids");
    expect(getresgid(&rgid, &egid, &sgid) == 0, "identity: getresgid succeeds");
    expect(rgid == getgid() && egid == getegid() && sgid == getgid(),
           "identity: getresgid matches the starting ids");

    expect(setuid(getuid()) == 0, "identity: setuid to the current uid is a no-op");
    expect(setgid(getgid()) == 0, "identity: setgid to the current gid is a no-op");
    expect(seteuid(geteuid()) == 0, "identity: seteuid to the current uid is a no-op");
    expect(setegid(getegid()) == 0, "identity: setegid to the current gid is a no-op");
    expect(setreuid((uid_t)-1, (uid_t)-1) == 0, "identity: setreuid no-op");
    expect(setregid((gid_t)-1, (gid_t)-1) == 0, "identity: setregid no-op");
    expect(setresuid((uid_t)-1, (uid_t)-1, (uid_t)-1) == 0,
           "identity: setresuid no-op");
    expect(setresgid((gid_t)-1, (gid_t)-1, (gid_t)-1) == 0,
           "identity: setresgid no-op");

    errno = 0;
    expect(getresuid(NULL, NULL, NULL) == -1, "identity: getresuid NULL fails");
    expect(errno == EFAULT, "identity: getresuid NULL sets EFAULT");
    errno = 0;
    expect(getgroups(-1, NULL) == -1, "identity: getgroups with a negative size fails");
    expect(errno == EINVAL, "identity: getgroups negative size sets EINVAL");
}

static void test_groups(void)
{
    gid_t groups[256];
    int count;

    count = getgroups(0, NULL);
    expect(count >= 0, "identity: getgroups size query succeeds");
    expect(getgroups(0, groups) == count, "identity: size 0 is a size query even with a buffer");
    if (count > 0) {
        if (count <= (int)(sizeof groups / sizeof groups[0])) {
            expect(getgroups((int)(sizeof groups / sizeof groups[0]), groups) == count,
                   "identity: getgroups returns the same count");
        }
        /* With one group, count - 1 is 0: a size query, not a too-small buffer. */
        if (count > 1 && count <= (int)(sizeof groups / sizeof groups[0])) {
            errno = 0;
            expect(getgroups(count - 1, groups) == -1,
                   "identity: a too-small group buffer fails");
            expect(errno == EINVAL, "identity: a too-small group buffer sets EINVAL");
        }
    }
}

static void test_credential_children(void)
{
    pid_t pid;

    pid = fork();
    expect(pid >= 0, "identity: fork for setuid test");
    if (pid == 0) {
        if (geteuid() == 0) {
            if (setuid(65534) != 0)
                _exit(1);
            if (getuid() != 65534 || geteuid() != 65534)
                _exit(2);
            errno = 0;
            if (setuid(0) != -1 || errno != EPERM)
                _exit(3);
            _exit(0);
        }
        errno = 0;
        if (setuid(0) != -1 || errno != EPERM)
            _exit(4);
        _exit(0);
    }
    if (pid > 0)
        expect(child_status(pid) == 0, "identity: setuid child follows the privilege rules");

    pid = fork();
    expect(pid >= 0, "identity: fork for setgroups test");
    if (pid == 0) {
        gid_t one = getgid();

        errno = 0;
        if (geteuid() == 0) {
            if (setgroups(1, &one) != 0)
                _exit(11);
            if (getgroups(0, NULL) != 1)
                _exit(12);
            if (setgroups(0, NULL) != 0)
                _exit(13);
            if (getgroups(0, NULL) != 0)
                _exit(14);
        } else if (setgroups(1, &one) != -1 || errno != EPERM) {
            _exit(5);
        }
        _exit(0);
    }
    if (pid > 0) {
        int rc = child_status(pid);
        if (rc != 0)
            fprintf(stderr, "identity: setgroups child exit %d\n", rc);
        expect(rc == 0, "identity: setgroups child follows the privilege rules");
    }

    pid = fork();
    expect(pid >= 0, "identity: fork for setgid family test");
    if (pid == 0) {
        if (geteuid() == 0) {
            if (setgid(65534) != 0 || getgid() != 65534 || getegid() != 65534)
                _exit(1);
            if (setgid(0) != 0 || getgid() != 0 || getegid() != 0)
                _exit(2);
            if (setresgid(65534, 65534, 65534) != 0)
                _exit(3);
            {
                gid_t r, e, s;

                if (getresgid(&r, &e, &s) != 0 ||
                    r != 65534 || e != 65534 || s != 65534)
                    _exit(4);
            }
            if (setresgid(0, 0, 0) != 0 ||
                getgid() != 0 || getegid() != 0)
                _exit(5);
        } else {
            errno = 0;
            if (setgid(0) != -1 || errno != EPERM)
                _exit(6);
            errno = 0;
            if (setresgid(0, 0, 0) != -1 || errno != EPERM)
                _exit(7);
        }
        _exit(0);
    }
    if (pid > 0) {
        int rc = child_status(pid);
        if (rc != 0)
            fprintf(stderr, "identity: setgid family child exit %d\n", rc);
        expect(rc == 0, "identity: setgid family follows the privilege rules");
    }

    pid = fork();
    expect(pid >= 0, "identity: fork for seteuid/setreuid test");
    if (pid == 0) {
        if (geteuid() == 0) {
            if (seteuid(65534) != 0 || geteuid() != 65534)
                _exit(1);
            if (seteuid(0) != 0 || geteuid() != 0)
                _exit(2);
            if (setreuid(65534, 65534) != 0 ||
                getuid() != 65534 || geteuid() != 65534)
                _exit(3);
            errno = 0;
            if (setreuid(0, 0) != -1 || errno != EPERM)
                _exit(4);
            if (setresuid(65534, 65534, 65534) != 0)
                _exit(5);
            {
                uid_t r, e, s;

                if (getresuid(&r, &e, &s) != 0 ||
                    r != 65534 || e != 65534 || s != 65534)
                    _exit(6);
            }
            errno = 0;
            if (setresuid(0, 0, 0) != -1 || errno != EPERM)
                _exit(7);
        } else {
            errno = 0;
            if (seteuid(0) != -1 || errno != EPERM)
                _exit(8);
            errno = 0;
            if (setreuid(0, 0) != -1 || errno != EPERM)
                _exit(9);
            errno = 0;
            if (setresuid(0, 0, 0) != -1 || errno != EPERM)
                _exit(10);
        }
        _exit(0);
    }
    if (pid > 0) {
        int rc = child_status(pid);
        if (rc != 0)
            fprintf(stderr, "identity: uid family child exit %d\n", rc);
        expect(rc == 0, "identity: uid family follows the privilege rules");
    }

    pid = fork();
    expect(pid >= 0, "identity: fork for initgroups test");
    if (pid == 0) {
        gid_t list[8];
        int count;

        errno = 0;
        if (geteuid() == 0) {
            if (access("/etc/group", F_OK) == 0) {
                if (initgroups("root", 0) != 0)
                    _exit(21);
                if (getgroups(0, NULL) < 1)
                    _exit(22);
            } else if (initgroups("root", 0) != -1 || errno != ENOENT) {
                _exit(23);
            }
        } else if (initgroups("root", 0) != -1 || errno != EPERM) {
            _exit(24);
        }

        /* The path-taking variant is checked and does not depend on /etc/group. */
        if (write_text(GROUP_FILE,
                       "users:x:100:alice\nbase:x:200:\n") != 0)
            _exit(31);
        if (geteuid() == 0) {
            count = slop_getgrouplist_checked_file(GROUP_FILE, "alice", 1000, list, 8);
            if (count != 2)
                _exit(32);
            if (slop_initgroups_file(GROUP_FILE, "alice", 1000) != 0)
                _exit(33);
            if (getgroups(0, NULL) != 2)
                _exit(34);
        } else {
            errno = 0;
            if (slop_getgrouplist_checked_file(GROUP_FILE, "alice", 1000, list, 8) != -1 ||
                errno != EPERM)
                _exit(35);
        }
        errno = 0;
        if (slop_initgroups_file("slop-identity-missing", "alice", 1000) != -1 ||
            errno != ENOENT)
            _exit(36);
        (void)chmod(GROUP_FILE, 0666);
        errno = 0;
        if (slop_initgroups_file(GROUP_FILE, "alice", 1000) != -1 || errno != EPERM)
            _exit(37);
        (void)chmod(GROUP_FILE, 0600);
        (void)unlink("slop-identity-link");
        if (link(GROUP_FILE, "slop-identity-link") != 0)
            _exit(38);
        errno = 0;
        if (slop_initgroups_file(GROUP_FILE, "alice", 1000) != -1 || errno != EPERM)
            _exit(39);
        (void)unlink("slop-identity-link");
        (void)unlink(GROUP_FILE);
        _exit(0);
    }
    if (pid > 0) {
        int rc = child_status(pid);
        if (rc != 0)
            fprintf(stderr, "identity: initgroups child exit %d\n", rc);
        expect(rc == 0, "identity: initgroups child follows the privilege rules");
    }
}

static void test_grouplist_parser(void)
{
    static const char groups[] =
        "root:x:0:\n"
        "users:x:100:alice,bob\n"
        "guest:x:200:alice\n"
        "base:x:300:\n";
    gid_t list[8];
    int count;

    expect(write_text(GROUP_FILE, groups) == 0, "identity: write group list file");
    count = slop_getgrouplist_file(GROUP_FILE, "alice", 1000, list, 8);
    expect(count == 3, "identity: grouplist count includes base and both groups");
    if (count == 3) {
        expect(list[0] == 1000, "identity: grouplist starts with the base gid");
        expect((list[1] == 100 && list[2] == 200) ||
               (list[1] == 200 && list[2] == 100),
               "identity: grouplist contains both matching groups");
    }

    count = slop_getgrouplist_file(GROUP_FILE, "alice", 100, list, 8);
    expect(count == 2, "identity: grouplist does not duplicate the base gid");
    if (count == 2)
        expect(list[0] == 100 && list[1] == 200,
               "identity: grouplist base comes first, then the other group");

    count = slop_getgrouplist_file(GROUP_FILE, "nobody", 1000, list, 8);
    expect(count == 1 && list[0] == 1000,
           "identity: a user with no memberships gets only the base gid");

    errno = 0;
    expect(slop_getgrouplist_file(GROUP_FILE, "alice", 1000, list, 1) == -1,
           "identity: grouplist rejects a list that is too small");
    expect(errno == E2BIG, "identity: grouplist too small sets E2BIG");

    errno = 0;
    expect(slop_getgrouplist_file("slop-identity-missing", "alice", 1000, list, 8) == -1,
           "identity: missing group file fails");
    expect(errno == ENOENT, "identity: missing group file sets ENOENT");

    expect(write_text(GROUP_FILE, "bad:x:not-a-gid:alice\n") == 0,
           "identity: write malformed group list");
    errno = 0;
    expect(slop_getgrouplist_file(GROUP_FILE, "alice", 1000, list, 8) == -1,
           "identity: malformed group file fails");
    expect(errno == EINVAL, "identity: malformed group file sets EINVAL");

    (void)unlink(GROUP_FILE);
}

static void test_grouplist_limit(void)
{
    char groups[8192];
    gid_t list[257];
    size_t position;
    int i;
    int count;

    /* 255 matching groups plus the base gid fill the 256-entry initgroups limit. */
    position = 0;
    for (i = 0; i < 255; i++)
        position += (size_t)snprintf(groups + position, sizeof groups - position,
                                     "g%d:x:%d:alice\n", i, 1000 + i);
    expect(write_text(GROUP_FILE, groups) == 0, "identity: write 255 groups");
    count = slop_getgrouplist_file(GROUP_FILE, "alice", 5000, list, 256);
    expect(count == 256, "identity: 255 groups and the base gid fill the limit");

    position = 0;
    for (i = 0; i < 256; i++)
        position += (size_t)snprintf(groups + position, sizeof groups - position,
                                     "g%d:x:%d:alice\n", i, 1000 + i);
    expect(write_text(GROUP_FILE, groups) == 0, "identity: write 256 groups");
    errno = 0;
    expect(slop_getgrouplist_file(GROUP_FILE, "alice", 5000, list, 256) == -1,
           "identity: 256 groups plus the base gid exceed the limit");
    expect(errno == E2BIG, "identity: the group-list limit sets E2BIG");

    count = slop_getgrouplist_file(GROUP_FILE, "alice", 5000, list, 257);
    expect(count == 257, "identity: 256 groups plus the base gid fit 257 entries");

    position = 0;
    for (i = 0; i < 257; i++)
        position += (size_t)snprintf(groups + position, sizeof groups - position,
                                     "g%d:x:%d:alice\n", i, 1000 + i);
    expect(write_text(GROUP_FILE, groups) == 0, "identity: write 257 groups");
    errno = 0;
    expect(slop_getgrouplist_file(GROUP_FILE, "alice", 5000, list, 257) == -1,
           "identity: 257 groups plus the base gid exceed 257 entries");
    expect(errno == E2BIG, "identity: the 257-group limit sets E2BIG");

    (void)unlink(GROUP_FILE);
}

static void test_terminal_helpers(void)
{
    struct winsize ws;
    pid_t pid;
    int pipefd[2];

    memset(&ws, 0, sizeof ws);

    {
        int rc = pipe(pipefd);

        expect(rc == 0, "identity: create a pipe for isatty");
        if (rc != 0)
            return;
    }

    errno = 0;
    expect(isatty(pipefd[0]) == 0, "identity: a pipe is not a terminal");
    expect(errno == ENOTTY, "identity: isatty on a pipe sets ENOTTY");

    errno = 0;
    expect(ioctl(pipefd[0], TIOCGWINSZ, &ws) == -1,
           "identity: TIOCGWINSZ on a pipe fails");
    expect(errno == ENOTTY, "identity: TIOCGWINSZ on a pipe sets ENOTTY");

    errno = 0;
    expect(ioctl(-1, TIOCGWINSZ, &ws) == -1, "identity: ioctl on a bad fd fails");
    expect(errno == EBADF, "identity: ioctl on a bad fd sets EBADF");

    expect(close(pipefd[0]) == 0, "identity: close the read end");
    expect(close(pipefd[1]) == 0, "identity: close the write end");

    /* A real PTY exercises isatty, TIOCGWINSZ and TIOCSCTTY. The QEMU initramfs has
     * no devpts, so this is host-only. */
    if (!libc_test_is_init) {
        int master;
        int unlock = 0;
        unsigned int number = 0;

        master = open("/dev/ptmx", O_RDWR | O_NOCTTY | O_CLOEXEC);
        if (master >= 0) {
            if (ioctl(master, TIOCSPTLCK, &unlock) == 0 &&
                ioctl(master, TIOCGPTN, &number) == 0) {
                char path[64];
                int slave;

                snprintf(path, sizeof path, "/dev/pts/%u", number);
                slave = open(path, O_RDWR | O_NOCTTY | O_CLOEXEC);
                if (slave >= 0) {
                    struct winsize size;

                    memset(&size, 0, sizeof size);
                    expect(isatty(slave) == 1, "identity: a PTY is a terminal");
                    expect(ioctl(slave, TIOCGWINSZ, &size) == 0,
                           "identity: TIOCGWINSZ succeeds on a PTY");
                    size.ws_row = 24;
                    size.ws_col = 80;
                    expect(ioctl(slave, TIOCSWINSZ, &size) == 0,
                           "identity: TIOCSWINSZ succeeds on a PTY");

                    pid = fork();
                    expect(pid >= 0, "identity: fork for TIOCSCTTY");
                    if (pid == 0) {
                        if (setsid() < 0)
                            _exit(1);
                        if (ioctl(slave, TIOCSCTTY, NULL) != 0)
                            _exit(2);
                        _exit(0);
                    }
                    if (pid > 0)
                        expect(child_status(pid) == 0,
                               "identity: TIOCSCTTY succeeds after setsid");
                    expect(close(slave) == 0, "identity: close the PTY slave");
                }
            }
            expect(close(master) == 0, "identity: close the PTY master");
        }
    }
}

void test_identity(void)
{
    test_current_identity();
    test_groups();
    test_credential_children();
    test_grouplist_parser();
    test_grouplist_limit();
    test_terminal_helpers();
}
