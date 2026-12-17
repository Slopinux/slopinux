#include <errno.h>
#include <pthread.h>
#include <stdint.h>

int pthread_attr_init(pthread_attr_t *attr)
{
    if (attr == NULL)
        return EINVAL;
    *attr = (pthread_attr_t){2UL * 1024 * 1024, 4096, PTHREAD_CREATE_JOINABLE, NULL};
    return 0;
}

int pthread_attr_destroy(pthread_attr_t *attr)
{
    if (attr == NULL)
        return EINVAL;
    *attr = (pthread_attr_t){0};
    return 0;
}

int pthread_attr_setstacksize(pthread_attr_t *attr, size_t size)
{
    if (attr == NULL || size < PTHREAD_STACK_MIN || size > INTPTR_MAX - 4096)
        return EINVAL;
    attr->stack_size = size;
    attr->stack_addr = NULL;
    return 0;
}

int pthread_attr_getstack(const pthread_attr_t *attr, void **base, size_t *size)
{
    if (!attr || !base || !size)
        return EINVAL;
    *base = attr->stack_addr;
    *size = attr->stack_size;
    return 0;
}

int pthread_attr_getstacksize(const pthread_attr_t *attr, size_t *size)
{
    if (attr == NULL || size == NULL)
        return EINVAL;
    *size = attr->stack_size;
    return 0;
}

int pthread_attr_setguardsize(pthread_attr_t *attr, size_t size)
{
    if (attr == NULL || size > INTPTR_MAX - 4096)
        return EINVAL;
    attr->guard_size = size;
    return 0;
}

int pthread_attr_getguardsize(const pthread_attr_t *attr, size_t *size)
{
    if (attr == NULL || size == NULL)
        return EINVAL;
    *size = attr->guard_size;
    return 0;
}

int pthread_attr_setdetachstate(pthread_attr_t *attr, int state)
{
    if (attr == NULL || (state != PTHREAD_CREATE_JOINABLE && state != PTHREAD_CREATE_DETACHED))
        return EINVAL;
    attr->detach_state = state;
    return 0;
}

int pthread_attr_getdetachstate(const pthread_attr_t *attr, int *state)
{
    if (attr == NULL || state == NULL)
        return EINVAL;
    *state = attr->detach_state;
    return 0;
}
