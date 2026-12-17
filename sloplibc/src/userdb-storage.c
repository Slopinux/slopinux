/* Only the three buffer pointers are needed by worker teardown (D-161). */
#include <stdlib.h>

#include "userdb.h"

_Thread_local struct slop_userdb_buffers slop_userdb_buffers;

void slop_userdb_thread_exit(void)
{
    if (slop_userdb_buffers.passwd != NULL)
        free(slop_userdb_buffers.passwd);
    if (slop_userdb_buffers.group != NULL)
        free(slop_userdb_buffers.group);
    if (slop_userdb_buffers.shadow != NULL)
        free(slop_userdb_buffers.shadow);
}
