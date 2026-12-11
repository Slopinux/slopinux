#ifndef SLOPGFX_HOLD_H
#define SLOPGFX_HOLD_H

/*
 * Hold the screen for `seconds` while watching `fd`, a signalfd for the held
 * signals. `now_ms` reads a monotonic clock in milliseconds and returns -1 if
 * the clock cannot be read. Returns the number of a signal read from `fd`, or 0
 * when the time is up. If the clock fails at the start, the hold sleeps for
 * `seconds` without watching `fd`; if it fails later, the hold ends early.
 */
int gfx_hold_wait(int fd, unsigned int seconds, long long (*now_ms)(void));

#endif
