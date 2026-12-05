#ifndef SLOP_SYS_MODULE_H
#define SLOP_SYS_MODULE_H

/*
 * Load a kernel module from an open file (finit_module(2)). `params` is the
 * space-separated parameter string ("" for none); `flags` is 0 (D-071). Returns 0 or
 * -1 with errno set (EEXIST if the module is loaded, EPERM without CAP_SYS_MODULE,
 * ENOEXEC for a file that is not a module for this kernel).
 */
int finit_module(int fd, const char *params, int flags);

#endif
