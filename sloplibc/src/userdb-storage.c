/* Worker teardown needs the buffers and the original shadow byte count (D-161). */
#include <stdlib.h>

#include "userdb.h"

_Thread_local struct slop_userdb_buffers slop_userdb_buffers;

void slop_shadow_free(char *data, size_t size)
{
    /* Parsing inserts NULs throughout the file. Clear every byte read, even
     * after the first field, with stores that cannot be optimized away. */
    volatile unsigned char *p = (volatile unsigned char *)data;
    for (size_t i = 0; i < size; i++)
        p[i] = 0;
    free(data);
}

void slop_userdb_thread_exit(void)
{
    if (slop_userdb_buffers.passwd != NULL)
        free(slop_userdb_buffers.passwd);
    if (slop_userdb_buffers.group != NULL)
        free(slop_userdb_buffers.group);
    if (slop_userdb_buffers.shadow != NULL)
        slop_shadow_free(slop_userdb_buffers.shadow, slop_userdb_buffers.shadow_size);
}
