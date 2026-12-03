#ifndef SLOPBOX_PROC_H
#define SLOPBOX_PROC_H

#include <stdio.h>

/* One /proc/PID/stat entry as ps shows it. */
struct process {
    int pid;
    int ppid;
    char state;
    char command[64];
};

/* Read and parse an opened /proc/PID/stat stream, then close it. Returns 1 on
 * success, 0 when the process disappeared before or during the read, -1 on an error
 * (reported on stderr). */
int box_parse_process_stream(FILE *in, const char *path, unsigned int pid,
                             struct process *process);

#endif
