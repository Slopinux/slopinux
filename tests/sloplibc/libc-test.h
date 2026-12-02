#ifndef SLOP_LIBC_TEST_H
#define SLOP_LIBC_TEST_H

/* Shared by the libc-test translation units; implemented in libc-test.c. */
void expect(int condition, const char *what);

/* Non-zero when running as /init in QEMU (D-012): host-only checks are skipped. */
extern int libc_test_is_init;

/* One entry point per test file, called from main(). */
void test_strings(void);
void test_ctype(void);
void test_files(void);

#endif
