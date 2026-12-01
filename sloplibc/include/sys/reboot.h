#ifndef SLOP_SYS_REBOOT_H
#define SLOP_SYS_REBOOT_H

/*
 * Slopinux reboot interface. The magic values are the ones the Linux kernel expects
 * for reboot(2) (Documentation/ABI/testing/sysfs-kernel-reboot* and the reboot(2)
 * man page); they are defined here instead of using kernel UAPI headers.
 */

#define SLOP_REBOOT_MAGIC1 0xfee1deadU
#define SLOP_REBOOT_MAGIC2 672274793U
#define SLOP_REBOOT_POWER_OFF 0x4321fedcU

/*
 * Reboot the machine. Slopinux supplies the kernel magic values; `cmd` is one of the
 * SLOP_REBOOT_* commands. Returns 0 on success, or -1 with errno set.
 */
int slop_reboot(unsigned int cmd);

#endif
