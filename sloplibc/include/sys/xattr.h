#ifndef SLOP_SYS_XATTR_H
#define SLOP_SYS_XATTR_H

#include <stddef.h>
#include <sys/types.h>

ssize_t fgetxattr(int fd, const char *name, void *value, size_t size);

#endif
