/*
 * Unix socket and poll tests (D-019). Uses abstract-free paths in the current
 * directory; the host script runs the suite in a fresh directory under build/ and the
 * QEMU image's root is writable.
 */

#include <errno.h>
#include <poll.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "libc-test.h"

#define SOCK_PATH "slop-sock-test"
#define SOCK_MISSING "slop-sock-missing"

static socklen_t un_len(const char *path)
{
    return (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(path) + 1);
}

static void fill_un(struct sockaddr_un *addr, const char *path)
{
    memset(addr, 0, sizeof *addr);
    addr->sun_family = AF_UNIX;
    (void)strcpy(addr->sun_path, path);
}

static void test_socketpair(void)
{
    int sv[2];
    char buf[8];
    struct pollfd pfd;

    sv[0] = -1;
    sv[1] = -1;
    expect(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0,
           "socketpair creates a pair");
    if (sv[0] < 0)
        return;

    expect(send(sv[0], "abc", 3, MSG_NOSIGNAL) == 3, "send writes to the pair");
    pfd.fd = sv[1];
    pfd.events = POLLIN;
    pfd.revents = 0;
    expect(poll(&pfd, 1, 1000) == 1, "poll sees data on the pair");
    expect((pfd.revents & POLLIN) != 0, "poll reports POLLIN on the pair");
    memset(buf, 0, sizeof buf);
    expect(recv(sv[1], buf, sizeof buf, 0) == 3, "recv reads from the pair");
    expect(memcmp(buf, "abc", 3) == 0, "recv returns the sent bytes");

    pfd.fd = sv[1];
    pfd.events = POLLIN;
    pfd.revents = 0;
    expect(poll(&pfd, 1, 0) == 0, "poll with no data and zero timeout times out");

    expect(shutdown(sv[0], SHUT_WR) == 0, "shutdown closes the write side");
    expect(recv(sv[1], buf, sizeof buf, 0) == 0, "recv reports EOF after shutdown");

    expect(close(sv[0]) == 0, "close the first pair fd");
    expect(close(sv[1]) == 0, "close the second pair fd");
}

static void test_credentials(void)
{
    int sv[2] = { -1, -1 };
    int enabled = 1;
    char payload[16];
    char received[16];
    union {
        struct cmsghdr align;
        char data[CMSG_SPACE(sizeof(struct ucred))];
    } control;
    struct iovec iov;
    struct msghdr message;
    struct cmsghdr *cmsg;
    int found = 0;

    expect(socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, sv) == 0,
           "socketpair creates a datagram pair");
    if (sv[0] < 0)
        return;
    expect(setsockopt(sv[1], SOL_SOCKET, SO_PASSCRED, &enabled,
                      sizeof enabled) == 0,
           "setsockopt enables SO_PASSCRED");
    errno = 0;
    expect(setsockopt(-1, SOL_SOCKET, SO_PASSCRED, &enabled,
                      sizeof enabled) == -1,
           "setsockopt rejects a bad descriptor");
    expect(errno == EBADF, "a bad setsockopt descriptor sets EBADF");

    (void)strcpy(payload, "cred");
    expect(send(sv[0], payload, 4, MSG_NOSIGNAL) == 4,
           "send delivers a datagram for credentials");

    memset(&message, 0, sizeof message);
    memset(&iov, 0, sizeof iov);
    memset(control.data, 0, sizeof control.data);
    iov.iov_base = received;
    iov.iov_len = sizeof received;
    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    message.msg_control = control.data;
    message.msg_controllen = sizeof control.data;
    expect(recvmsg(sv[1], &message, 0) == 4, "recvmsg receives the datagram");
    expect(memcmp(received, "cred", 4) == 0, "recvmsg copied the payload");
    for (cmsg = CMSG_FIRSTHDR(&message); cmsg != NULL;
         cmsg = CMSG_NXTHDR(&message, cmsg)) {
        if (cmsg->cmsg_level == SOL_SOCKET &&
            cmsg->cmsg_type == SCM_CREDENTIALS &&
            cmsg->cmsg_len >= CMSG_LEN(sizeof(struct ucred))) {
            struct ucred credentials;

            memcpy(&credentials, CMSG_DATA(cmsg), sizeof credentials);
            expect(credentials.pid == getpid(),
                   "SCM_CREDENTIALS carries the sender pid");
            expect(credentials.uid == getuid(),
                   "SCM_CREDENTIALS carries the sender uid");
            expect(credentials.gid == getgid(),
                   "SCM_CREDENTIALS carries the sender gid");
            found = 1;
        }
    }
    expect(found, "recvmsg returned SCM_CREDENTIALS");
    expect(message.msg_flags == 0, "recvmsg reports no truncation flags");
    expect(close(sv[0]) == 0, "close the datagram sender");
    expect(close(sv[1]) == 0, "close the datagram receiver");

    errno = 0;
    expect(recvmsg(-1, &message, 0) == -1, "recvmsg rejects a bad descriptor");
    expect(errno == EBADF, "a bad recvmsg descriptor sets EBADF");
}

static void test_named_socket(void)
{
    struct sockaddr_un addr;
    struct sockaddr_un bad;
    int server = -1;
    int client = -1;
    int accepted = -1;
    int extra = -1;
    char buf[8];

    (void)unlink(SOCK_PATH);
    (void)unlink(SOCK_MISSING);

    server = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    expect(server >= 0, "socket creates a Unix stream socket");
    if (server < 0)
        return;
    fill_un(&addr, SOCK_PATH);
    if (bind(server, (struct sockaddr *)&addr, un_len(SOCK_PATH)) != 0) {
        expect(0, "bind creates the socket path");
        (void)close(server);
        return;
    }
    expect(1, "bind creates the socket path");
    if (listen(server, 4) != 0) {
        expect(0, "listen starts the backlog");
        (void)close(server);
        return;
    }
    expect(1, "listen starts the backlog");

    extra = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    expect(extra >= 0, "socket creates a second socket");
    if (extra >= 0) {
        errno = 0;
        expect(bind(extra, (struct sockaddr *)&addr, un_len(SOCK_PATH)) == -1,
               "binding the same path twice fails");
        expect(errno == EADDRINUSE, "a duplicate bind sets EADDRINUSE");
        (void)close(extra);
    }

    client = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    expect(client >= 0, "socket creates a client");
    if (client >= 0) {
        expect(connect(client, (struct sockaddr *)&addr, un_len(SOCK_PATH)) == 0,
               "connect reaches the listening socket");
        accepted = accept4(server, NULL, NULL, SOCK_CLOEXEC);
        expect(accepted >= 0, "accept returns the connection");
        if (accepted >= 0) {
            struct ucred cred;
            socklen_t cred_len = sizeof cred;

            memset(&cred, 0, sizeof cred);
            expect(getsockopt(accepted, SOL_SOCKET, SO_PEERCRED, &cred,
                              &cred_len) == 0,
                   "getsockopt reads SO_PEERCRED");
            expect(cred_len == sizeof cred && cred.pid == getpid() &&
                       cred.uid == getuid() && cred.gid == getgid(),
                   "SO_PEERCRED reports the client process credentials");
            expect(send(client, "hi", 2, MSG_NOSIGNAL) == 2, "client sends");
            memset(buf, 0, sizeof buf);
            expect(recv(accepted, buf, sizeof buf, 0) == 2, "server receives");
            expect(memcmp(buf, "hi", 2) == 0, "server receives the bytes");
            expect(close(accepted) == 0, "close the accepted fd");
        }
        expect(close(client) == 0, "close the client fd");
    }

    {
        struct ucred cred;
        socklen_t cred_len = sizeof cred;

        errno = 0;
        expect(getsockopt(-1, SOL_SOCKET, SO_PEERCRED, &cred, &cred_len) == -1,
               "getsockopt rejects a bad descriptor");
        expect(errno == EBADF, "getsockopt on a bad descriptor sets EBADF");
    }

    (void)close(server);
    expect(unlink(SOCK_PATH) == 0, "unlink removes the socket path");

    client = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    expect(client >= 0, "socket creates a client for the missing path");
    if (client >= 0) {
        fill_un(&bad, SOCK_MISSING);
        errno = 0;
        expect(connect(client, (struct sockaddr *)&bad, un_len(SOCK_MISSING)) == -1,
               "connect to a missing Unix path fails");
        expect(errno == ENOENT, "connect to a missing Unix path sets ENOENT");
        (void)close(client);
    }
}

void test_sockets(void)
{
    test_socketpair();
    test_credentials();
    test_named_socket();
}
