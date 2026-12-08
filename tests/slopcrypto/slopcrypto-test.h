#ifndef SLOPCRYPTO_TEST_H
#define SLOPCRYPTO_TEST_H

#include <stddef.h>

/* Shared by the slopcrypto-test source files. */
extern int failures;
extern unsigned char million_a[1000000];

/* Decode lowercase or uppercase hex into `out`. Returns the byte count, or 0 for odd
 * length, a non-hex digit or more than `capacity` bytes. */
size_t from_hex(const char *hex, unsigned char *out, size_t capacity);

void test_sha512(void);
void test_ed25519(void);
void test_tls_primitives(void);
void test_pubkey_primitives(void);

#endif
