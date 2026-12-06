#ifndef SLOPINIT_RESCUE_H
#define SLOPINIT_RESCUE_H

/* 1 when the kernel command line in /proc/cmdline has the word `slop.rescue`. */
int rescue_requested(void);

/*
 * Run a root Slopsh on the console's tty and wait for it, reaping every child while it
 * runs. When the shell exits, stop every process it left running (SIGTERM, then
 * SIGKILL, bounded in time) and return; the caller continues the boot (D-077).
 */
void rescue_run(void);

#endif
