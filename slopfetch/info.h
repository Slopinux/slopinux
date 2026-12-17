#ifndef SLOPFETCH_INFO_H
#define SLOPFETCH_INFO_H

#include <stddef.h>

/*
 * The values slopfetch shows. Every field is a bounded, printable line; a value
 * that cannot be read is "n/a" or "unknown" instead of an error.
 */
struct fetch_info {
    char os[128];
    char host[128];
    char kernel[128];
    char uptime[64];
    char packages[64];
    char shell[128];
    char user[128];
    char memory[64];
    char cpu[160];
    char disk[64];
    char terminal[64];
};

/* Collects every field from uname, /etc/os-release, /proc and statfs("/"). */
void fetch_info_collect(struct fetch_info *info);

#endif
