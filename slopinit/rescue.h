#ifndef SLOPINIT_RESCUE_H
#define SLOPINIT_RESCUE_H

/* 1 when the kernel command line in /proc/cmdline has the word `slop.rescue`. */
int rescue_requested(void);

/*
 * Run a root Slopsh on the console's tty and wait for it, reaping every child while it
 * runs. Returns when the shell exits; the caller continues the boot (D-NEW-C2).
 */
void rescue_run(void);

#endif
