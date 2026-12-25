#ifndef SLOP_LIBC_TEST_H
#define SLOP_LIBC_TEST_H

/* Shared by the libc-test translation units; implemented in libc-test.c. */
void expect(int condition, const char *what);

/* Non-zero when running as /init in QEMU (D-012): host-only checks are skipped. */
extern int libc_test_is_init;

/* Non-zero in the host run under a low RLIMIT_AS (SLOP_TEST_MALLOC_LIMIT=1). */
extern int libc_test_malloc_limited;

/* One entry point per test file, called from main(). */
void test_strings(void);
void test_ctype(void);
void test_files(void);
void test_process(void);
void test_paths(const char *binary);
void test_thread(void);
void test_fork_locks(void);
void test_keys(void);
void test_pthread(void);
int test_parallel_exit(void);
void test_last_thread(void);
void test_signals(void);
void test_sockets(void);
void test_slopio(void);
void test_inet(void);
void test_filesystem(void);
void test_env(void);
void test_math(void);
void test_mtrans(void);
void test_time(void);
void test_printf(void);
void test_float(void);
void test_stdio(void);
void test_stdio_threads(void);
void test_std_streams(void);
void test_userdb(void);
void test_identity(void);
void test_config(void);
void test_sandbox(void);
void test_mman(void);

/* Host-only fuzz harness for build/bin/libc-test: parse every file in DIR. */
int libc_test_config_fuzz(const char *directory);

#endif
