/*
 * PBKDF2-HMAC-SHA256 (RFC 8018).
 */

#include <errno.h>
#include <stddef.h>
#include <string.h>

#include "../include/slopcrypto.h"

#define SHA256_SIZE 32U

int slop_pbkdf2_sha256(const unsigned char *password, size_t password_length,
                       const unsigned char *salt, size_t salt_length,
                       unsigned long iterations, unsigned char *out,
                       size_t out_length)
{
    unsigned char u[SHA256_SIZE];
    unsigned char t[SHA256_SIZE];
    unsigned char block[128];
    unsigned long block_index;
    size_t produced = 0;

    if (iterations == 0 || out == NULL || out_length == 0 ||
        (password == NULL && password_length != 0) ||
        (salt == NULL && salt_length != 0)) {
        errno = EINVAL;
        return -1;
    }
    if (salt_length > sizeof block - 4U ||
        out_length > (size_t)0xffffffffU * SHA256_SIZE) {
        errno = EINVAL;
        return -1;
    }

    for (block_index = 1; produced < out_length; block_index++) {
        unsigned long round;
        size_t take;

        if (salt_length > 0)
            memcpy(block, salt, salt_length);
        block[salt_length + 0] = (unsigned char)(block_index >> 24);
        block[salt_length + 1] = (unsigned char)(block_index >> 16);
        block[salt_length + 2] = (unsigned char)(block_index >> 8);
        block[salt_length + 3] = (unsigned char)block_index;

        slop_hmac_sha256(password, password_length, block, salt_length + 4U, u);
        memcpy(t, u, sizeof t);
        for (round = 1; round < iterations; round++) {
            size_t i;

            slop_hmac_sha256(password, password_length, u, sizeof u, u);
            for (i = 0; i < sizeof t; i++)
                t[i] ^= u[i];
        }

        take = out_length - produced;
        if (take > sizeof t)
            take = sizeof t;
        memcpy(out + produced, t, take);
        produced += take;
    }
    return 0;
}
