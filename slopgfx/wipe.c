/* Its own file, so that the compiler sees neither the caller nor a dead store. */
#include "greeter.h"

void gfx_wipe(void *buffer, size_t size)
{
    volatile unsigned char *p = buffer;
    while (size--)
        *p++ = 0;
}
