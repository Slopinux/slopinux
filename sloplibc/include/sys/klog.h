#ifndef SLOP_SYS_KLOG_H
#define SLOP_SYS_KLOG_H

/*
 * Kernel log control (syslog(2), exposed as klogctl to avoid clashing with the
 * libc syslog() facility). Action values are the Linux ABI (syslog(2), D-006).
 */
#define KLOG_ACTION_CLOSE        0
#define KLOG_ACTION_OPEN         1
#define KLOG_ACTION_READ         2
#define KLOG_ACTION_READ_ALL     3
#define KLOG_ACTION_READ_CLEAR   4
#define KLOG_ACTION_CLEAR        5
#define KLOG_ACTION_CONSOLE_OFF  6
#define KLOG_ACTION_CONSOLE_ON   7
#define KLOG_ACTION_CONSOLE_LEVEL 8
#define KLOG_ACTION_SIZE_UNREAD  9
#define KLOG_ACTION_SIZE_BUFFER  10

/*
 * Perform `type` on the kernel log. Returns a non-negative result, or -1 with errno
 * set.
 */
int klogctl(int type, char *bufp, int len);

#endif
