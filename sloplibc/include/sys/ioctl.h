#ifndef SLOP_SYS_IOCTL_H
#define SLOP_SYS_IOCTL_H

/*
 * ioctl(2). The request numbers a caller needs are defined in the header of the
 * interface they belong to (<net/if.h> for the SIOC* interface requests).
 */
int ioctl(int fd, unsigned long request, ...);

#endif
