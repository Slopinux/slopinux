#ifndef SLOPGFX_GREETER_H
#define SLOPGFX_GREETER_H

#include "gfx.h"

struct event {
    long sec, usec;
    unsigned short type, code;
    int value;
};

enum { LOGIN_DENIED = 3, LOGIN_CANCELLED, LOGIN_FAILED };
int greeter_login(struct gfx_surface *s, int keyboard, int parent);

#endif
