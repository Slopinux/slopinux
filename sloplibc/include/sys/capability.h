#ifndef SLOP_SYS_CAPABILITY_H
#define SLOP_SYS_CAPABILITY_H

/*
 * Thread capability sets (capget(2), capset(2), capabilities(7)). Version 3 of the
 * kernel's interface: one header and two data elements (capabilities 0-31 and 32-63).
 * Struct layouts and values are the x86_64 Linux ABI, defined here (D-006).
 */
#define SLOP_CAPABILITY_VERSION_3 0x20080522U
#define SLOP_CAPABILITY_U32S      2

#define CAP_CHOWN      0
#define CAP_SETGID     6
#define CAP_SETUID     7
#define CAP_SETPCAP    8
#define CAP_SYS_CHROOT 18
#define CAP_SYS_ADMIN  21
#define CAP_MKNOD      27

struct slop_cap_header {
    unsigned int version;
    int pid;
};

struct slop_cap_data {
    unsigned int effective;
    unsigned int permitted;
    unsigned int inheritable;
};

/* `data` points to SLOP_CAPABILITY_U32S elements. pid 0 is the calling thread.
 * Each returns 0, or -1 with errno set; with an unknown version, EINVAL and the
 * kernel's preferred version written back to `header->version`. */
int capget(struct slop_cap_header *header, struct slop_cap_data *data);
int capset(struct slop_cap_header *header, const struct slop_cap_data *data);

#endif
