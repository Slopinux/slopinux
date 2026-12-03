/*
 * dmesg: read the kernel ring buffer through syslog(2) (Stage 4 #5).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/klog.h>

#include "common.h"

int cmd_dmesg(int argc, char **argv)
{
    int clear = 0;
    int size;
    char *buffer;
    int length;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-c") == 0)
            clear = 1;
        else
            return box_usage("[-c]");
    }
    size = klogctl(KLOG_ACTION_SIZE_BUFFER, NULL, 0);
    if (size < 0) {
        box_perror("klogctl");
        return 1;
    }
    if (size == 0)
        return 0;
    buffer = malloc((size_t)size);
    if (buffer == NULL) {
        box_error("out of memory");
        return 1;
    }
    length = klogctl(clear ? KLOG_ACTION_READ_CLEAR : KLOG_ACTION_READ_ALL,
                     buffer, size);
    if (length < 0) {
        box_perror("klogctl");
        free(buffer);
        return 1;
    }
    if (length > 0 &&
        fwrite(buffer, 1, (size_t)length, stdout) != (size_t)length) {
        box_error("write error");
        free(buffer);
        return 1;
    }
    if (fflush(stdout) != 0) {
        box_error("write error");
        free(buffer);
        return 1;
    }
    free(buffer);
    return 0;
}
