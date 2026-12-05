/*
 * Constant-time comparison for password hashes and signatures.
 */

#include <stddef.h>

#include "../include/slopcrypto.h"

int slop_constant_time_equal(const void *left, const void *right, size_t length)
{
    const unsigned char *a = left;
    const unsigned char *b = right;
    unsigned char difference = 0;
    size_t i;

    for (i = 0; i < length; i++)
        difference |= (unsigned char)(a[i] ^ b[i]);
    return difference == 0;
}

void slop_wipe(void *buffer, size_t length)
{
    volatile unsigned char *bytes = buffer;
    size_t i;

    for (i = 0; i < length; i++)
        bytes[i] = 0;
}
