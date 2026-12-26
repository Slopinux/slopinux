#ifndef SLOPINIT_CONTROL_H
#define SLOPINIT_CONTROL_H

#include "service.h"

/* The control socket inside slopinit. The protocol is in include/slopinit.h. */
struct control_context {
    struct service_table *table;
    int *order;
    int *order_count;
    int shutdown_request; /* 0 = none, 1 = poweroff, 2 = reboot */
};

/* Create the Unix socket. Returns its fd, or -1 on failure (already logged). */
int control_init(void);

int control_fd(void);

/* Copy the current client descriptors into fds; returns how many were written. */
int control_client_fds(int *fds, int max);

/* Accept and process ready clients. */
void control_handle(struct control_context *context);

/* Close the listener and every client. */
void control_close(void);

#endif
