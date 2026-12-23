#ifndef SLOPGFX_GREETER_H
#define SLOPGFX_GREETER_H

#include <sys/types.h>
#include "gfx.h"

struct event {
    long sec, usec;
    unsigned short type, code;
    int value;
};

enum { LOGIN_DENIED = 3, LOGIN_CANCELLED, LOGIN_FAILED };
int greeter_login(struct gfx_surface *s, int keyboard, int parent);

struct identity { uid_t uid; gid_t gid; };
struct login_check { pid_t pid; int answer, parent; long long deadline; };

/* Start `program` with this name and password and read its answer: 0 with the IDs (both
 * zero: refused), or -1 when there is no valid answer within `timeout_ms` or `parent`,
 * the supervisor's pipe, closes. Always wipes `size` bytes of `password`. After 0 call
 * login_check_end; no answer counts before that. */
int login_check(struct login_check *c, const char *program, int timeout_ms, int parent,
                const char *name, char *password, size_t size, struct identity *id);
/* Wait for the program's end. 0 only if it wrote nothing more and exited with
 * `expected`. On -1 from either function the program is gone. */
int login_check_end(struct login_check *c, int expected);
void gfx_wipe(void *buffer, size_t size);

#endif
