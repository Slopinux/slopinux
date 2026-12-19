#ifndef SLOPGFX_GREETER_H
#define SLOPGFX_GREETER_H

#include "gfx.h"

struct event {
    long sec, usec;
    unsigned short type, code;
    int value;
};

int greeter_login(struct gfx_surface *s, int keyboard);

#endif
