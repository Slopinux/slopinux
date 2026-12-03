#ifndef SLOP_SYS_REBOOT_H
#define SLOP_SYS_REBOOT_H

/*
 * Slopinux reboot interface. The magic values are the ones the Linux reboot(2)
 * syscall expects; they are defined here instead of using kernel UAPI headers (D-006).
 * Reference: reboot(2) and the kernel's SYSCALL_DEFINE4(reboot) implementation.
 */

#define SLOP_REBOOT_MAGIC1 0xfee1deadU
#define SLOP_REBOOT_MAGIC2 672274793U
#define SLOP_REBOOT_RESTART 0x01234567U
#define SLOP_REBOOT_HALT 0xcdef0123U
#define SLOP_REBOOT_POWER_OFF 0x4321fedcU

/*
 * Reboot the machine. Slopinux supplies the kernel magic values; `cmd` is one of the
 * SLOP_REBOOT_* commands. Returns 0 on success, or -1 with errno set.
 */
int slop_reboot(unsigned int cmd);

#endif
