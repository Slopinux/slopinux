/*
 * insmod FILE [PARAM...]: load a kernel module (D-053). The parameters are joined
 * with spaces into the kernel's parameter string. The file must be an uncompressed
 * module built for the running kernel; the kernel checks it.
 */

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/module.h>
#include <unistd.h>

#include "common.h"

#define INSMOD_PARAMS_MAX 1024

int cmd_insmod(int argc, char **argv)
{
    char params[INSMOD_PARAMS_MAX];
    size_t len = 0;
    int fd;
    int ret;

    if (argc < 2)
        return box_usage("FILE [PARAM...]");
    params[0] = '\0';
    for (int i = 2; i < argc; i++) {
        size_t n = strlen(argv[i]);

        if (n + (len > 0) >= sizeof params - len) {
            box_error("parameters longer than %d bytes", INSMOD_PARAMS_MAX - 1);
            return 2;
        }
        if (len > 0)
            params[len++] = ' ';
        memcpy(params + len, argv[i], n + 1);
        len += n;
    }
    fd = open(argv[1], O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        box_perror(argv[1]);
        return 1;
    }
    ret = finit_module(fd, params, 0);
    if (ret < 0) {
        int saved = errno;

        (void)close(fd);
        if (saved == EEXIST)
            box_error("%s: module already loaded", argv[1]);
        else
            box_error("%s: %s", argv[1], strerror(saved));
        return 1;
    }
    (void)close(fd);
    return 0;
}
