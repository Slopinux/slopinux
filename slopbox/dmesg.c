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
    {
        size_t start = 0;
        size_t total = (size_t)length;

        while (start < total) {
            size_t end = start;
            size_t output = start;

            while (end < total && buffer[end] != '\n')
                end++;
            if (output < end && buffer[output] == '<') {
                size_t marker = output + 1;

                while (marker < end && buffer[marker] >= '0' &&
                       buffer[marker] <= '9')
                    marker++;
                if (marker > output + 1 && marker < end &&
                    buffer[marker] == '>')
                    output = marker + 1;
            }
            if (end > output &&
                fwrite(buffer + output, 1, end - output, stdout) !=
                    end - output) {
                box_error("write error");
                free(buffer);
                return 1;
            }
            if (end < total && fputc('\n', stdout) == EOF) {
                box_error("write error");
                free(buffer);
                return 1;
            }
            start = end + 1;
        }
    }
    if (fflush(stdout) != 0) {
        box_error("write error");
        free(buffer);
        return 1;
    }
    free(buffer);
    return 0;
}
