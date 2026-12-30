#ifndef SLOPINIT_CONSOLE_PROBE_H
#define SLOPINIT_CONSOLE_PROBE_H

/* Console-session compatibility probe modes used by the login QEMU suites (D-188). */
int slopinit_console_probe(const char *mode, const char *trigger, const char *result);
int console_getty(void);

#endif
