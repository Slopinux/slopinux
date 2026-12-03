#ifndef SLOP_SYS_UTSNAME_H
#define SLOP_SYS_UTSNAME_H

/*
 * struct utsname from uname(2) on x86_64: six NUL-terminated fields of 65 bytes.
 * sys/sysinfo.c checks the size against the kernel ABI.
 */
struct utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
};

int uname(struct utsname *buf);

#endif
