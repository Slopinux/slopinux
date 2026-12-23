# Variables of sloplibc. The top Makefile reads every vars.mk before any rules.mk.

SLOPLIBC_START := $(OBJ)/sloplibc/arch/x86_64/start.o
SLOPLIBC_COMMON_OBJS := $(OBJ)/sloplibc/arch/x86_64/syscall.o \
                        $(OBJ)/sloplibc/arch/x86_64/thread-start.o \
                        $(OBJ)/sloplibc/arch/x86_64/sigreturn.o \
                        $(OBJ)/sloplibc/src/abort.o \
                        $(OBJ)/sloplibc/src/at.o \
                        $(OBJ)/sloplibc/src/calendar.o \
                        $(OBJ)/sloplibc/src/config.o \
                        $(OBJ)/sloplibc/src/ctype.o \
                        $(OBJ)/sloplibc/src/cursor.o \
                        $(OBJ)/sloplibc/src/dirent.o \
                        $(OBJ)/sloplibc/src/dns.o \
                        $(OBJ)/sloplibc/src/env.o \
                        $(OBJ)/sloplibc/src/errno.o \
                        $(OBJ)/sloplibc/src/exit.o \
                        $(OBJ)/sloplibc/src/fcntl.o \
                        $(OBJ)/sloplibc/src/fs.o \
                        $(OBJ)/sloplibc/src/identity.o \
                        $(OBJ)/sloplibc/src/inet.o \
                        $(OBJ)/sloplibc/src/intmath.o \
                        $(OBJ)/sloplibc/src/ioctl.o \
                        $(OBJ)/sloplibc/src/klog.o \
                        $(OBJ)/sloplibc/src/lines.o \
                        $(OBJ)/sloplibc/src/math.o \
                        $(OBJ)/sloplibc/src/math-atrig.o \
                        $(OBJ)/sloplibc/src/math-consts.o \
                        $(OBJ)/sloplibc/src/math-exp.o \
                        $(OBJ)/sloplibc/src/math-hyp.o \
                        $(OBJ)/sloplibc/src/math-log.o \
                        $(OBJ)/sloplibc/src/math-pow.o \
                        $(OBJ)/sloplibc/src/math-root.o \
                        $(OBJ)/sloplibc/src/math-scale.o \
                        $(OBJ)/sloplibc/src/math-trig.o \
                        $(OBJ)/sloplibc/src/memfd.o \
                        $(OBJ)/sloplibc/src/mman.o \
                        $(OBJ)/sloplibc/src/module.o \
                        $(OBJ)/sloplibc/src/mutex.o \
                        $(OBJ)/sloplibc/src/namespace.o \
                        $(OBJ)/sloplibc/src/netif.o \
                        $(OBJ)/sloplibc/src/netutil.o \
                        $(OBJ)/sloplibc/src/prctl.o \
                        $(OBJ)/sloplibc/src/printf.o \
                        $(OBJ)/sloplibc/src/printf-float.o \
                        $(OBJ)/sloplibc/src/process.o \
                        $(OBJ)/sloplibc/src/paths.o \
                        $(OBJ)/sloplibc/src/netdb.o \
                        $(OBJ)/sloplibc/src/pthread.o \
                        $(OBJ)/sloplibc/src/pthread-attr.o \
                        $(OBJ)/sloplibc/src/random.o \
                        $(OBJ)/sloplibc/src/resolv.o \
                        $(OBJ)/sloplibc/src/resource.o \
                        $(OBJ)/sloplibc/src/signal.o \
                        $(OBJ)/sloplibc/src/socket.o \
                        $(OBJ)/sloplibc/src/startup.o \
                        $(OBJ)/sloplibc/src/static-tls.o \
                        $(OBJ)/sloplibc/src/stat.o \
                        $(OBJ)/sloplibc/src/statfs.o \
                        $(OBJ)/sloplibc/src/stdio.o \
                        $(OBJ)/sloplibc/src/strftime.o \
                        $(OBJ)/sloplibc/src/sysinfo.o \
                        $(OBJ)/sloplibc/src/termios.o \
                        $(OBJ)/sloplibc/src/string.o \
                        $(OBJ)/sloplibc/src/sync.o \
                        $(OBJ)/sloplibc/src/tcpconnect.o \
                        $(OBJ)/sloplibc/src/thread.o \
                        $(OBJ)/sloplibc/src/thread-keys.o \
                        $(OBJ)/sloplibc/src/time.o \
                        $(OBJ)/sloplibc/src/tz.o \
                        $(OBJ)/sloplibc/src/unistd.o \
                        $(OBJ)/sloplibc/src/userdb.o \
                        $(OBJ)/sloplibc/src/userdb-storage.o
SLOPLIBC_MALLOC       := $(OBJ)/sloplibc/src/malloc.o
SLOPLIBC_OBJS         := $(SLOPLIBC_COMMON_OBJS) $(SLOPLIBC_MALLOC)
SLOPLIBC_DEBUG_MALLOC := $(OBJ)/sloplibc/src/malloc-debug.o
SLOPLIBC_DEBUG_OBJS   := $(SLOPLIBC_COMMON_OBJS) $(SLOPLIBC_DEBUG_MALLOC)
SLOPLIBC_LIB          := $(LIBDIR)/libsloplibc.a
SLOPLIBC_DEBUG_LIB    := $(LIBDIR)/libsloplibc-debug.a

# Stage 8 #1 (D-065): the Rust interface to sloplibc and its test program.
SLOPLIBC_RLIB    := $(LIBDIR)/libsloplibc.rlib
RUST_TEST        := $(BIN)/rust-test
RUST_TEST_AUDIT  := $(BUILD)/.audit-rust-test
RUST_TEST_INITRAMFS := $(BUILD)/rust-test-initramfs.cpio
ROOTFS_RUST_TEST := $(BUILD)/rootfs-rust-test
# hand-made cases and generated inputs, and a `lookup`/`connect` driver for the
# scripted-DNS-server host suite (tests/sloplibc/resolv_test.py).
RESOLV_TEST       := $(BIN)/resolv-test
RESOLV_TEST_OBJ   := $(OBJ)/ubsan/tests/sloplibc/resolv-test.o
RESOLV_TEST_AUDIT := $(BUILD)/.audit-resolv-test

# libc-test is one binary built from several test sources (tests/sloplibc/libc-test*.c).
LIBC_TEST_SRCS  := tests/sloplibc/libc-test.c tests/sloplibc/libc-test-config.c \
                   tests/sloplibc/libc-test-ctype.c tests/sloplibc/libc-test-env.c \
                   tests/sloplibc/libc-test-file.c \
                   tests/sloplibc/libc-test-float.c tests/sloplibc/libc-test-fs.c \
                   tests/sloplibc/libc-test-inet.c tests/sloplibc/libc-test-math.c \
                   tests/sloplibc/libc-test-mtrans.c \
                   tests/sloplibc/libc-test-printf.c tests/sloplibc/libc-test-process.c \
                   tests/sloplibc/libc-test-thread.c \
                   tests/sloplibc/libc-test-fork.c \
                   tests/sloplibc/libc-test-keys.c \
                   tests/sloplibc/libc-test-pthread.c \
                   tests/sloplibc/libc-test-signal.c tests/sloplibc/libc-test-socket.c \
                   tests/sloplibc/libc-test-mman.c \
                   tests/sloplibc/libc-test-stdio.c tests/sloplibc/libc-test-string.c \
                   tests/sloplibc/libc-test-time.c tests/sloplibc/libc-test-userdb.c \
                   tests/sloplibc/libc-test-identity.c \
                   tests/sloplibc/libc-test-sandbox.c
LIBC_TEST       := $(BIN)/libc-test
LIBC_TEST_OBJS  := $(patsubst tests/%.c,$(OBJ)/tests/%.o,$(LIBC_TEST_SRCS))
LIBC_TEST_AUDIT := $(BUILD)/.audit-libc-test

LIBC_TEST_DEBUG       := $(BIN)/libc-test-debug
LIBC_TEST_DEBUG_OBJS  := $(patsubst tests/%.c,$(OBJ)/tests-debug/%.o,$(LIBC_TEST_SRCS))
LIBC_TEST_DEBUG_AUDIT := $(BUILD)/.audit-libc-test-debug

# The whole libc test suite and sloplibc, rebuilt with UBSAN_FLAGS, once with each
# allocator so the debug allocator's code is checked too.
SLOPLIBC_UBSAN_START := $(OBJ)/ubsan/sloplibc/arch/x86_64/start.o
SLOPLIBC_UBSAN_OBJS  := $(patsubst $(OBJ)/sloplibc/%,$(OBJ)/ubsan/sloplibc/%,$(SLOPLIBC_OBJS))
SLOPLIBC_UBSAN_LIB   := $(LIBDIR)/libsloplibc-ubsan.a
SLOPLIBC_UBSAN_DEBUG_MALLOC := $(OBJ)/ubsan/sloplibc/src/malloc-debug.o
SLOPLIBC_UBSAN_DEBUG_OBJS   := $(patsubst $(OBJ)/sloplibc/%,$(OBJ)/ubsan/sloplibc/%,\
                                 $(SLOPLIBC_COMMON_OBJS)) $(SLOPLIBC_UBSAN_DEBUG_MALLOC)
SLOPLIBC_UBSAN_DEBUG_LIB    := $(LIBDIR)/libsloplibc-ubsan-debug.a
LIBC_TEST_UBSAN       := $(BIN)/libc-test-ubsan
LIBC_TEST_UBSAN_OBJS  := $(patsubst tests/%.c,$(OBJ)/ubsan/tests/%.o,$(LIBC_TEST_SRCS))
LIBC_TEST_UBSAN_AUDIT := $(BUILD)/.audit-libc-test-ubsan
LIBC_TEST_UBSAN_DEBUG       := $(BIN)/libc-test-ubsan-debug
LIBC_TEST_UBSAN_DEBUG_OBJS  := $(patsubst tests/%.c,$(OBJ)/ubsan/tests-debug/%.o,\
                                 $(LIBC_TEST_SRCS))
LIBC_TEST_UBSAN_DEBUG_AUDIT := $(BUILD)/.audit-libc-test-ubsan-debug
MALLOC_DEBUG_UBSAN       := $(BIN)/malloc-debug-ubsan
MALLOC_DEBUG_UBSAN_OBJ   := $(OBJ)/ubsan/tests/sloplibc/malloc-debug.o
MALLOC_DEBUG_UBSAN_AUDIT := $(BUILD)/.audit-malloc-debug-ubsan
UBSAN_TRAP       := $(BIN)/ubsan-trap
UBSAN_TRAP_OBJ   := $(OBJ)/ubsan/tests/sloplibc/ubsan-trap.o
UBSAN_TRAP_AUDIT := $(BUILD)/.audit-ubsan-trap

MALLOC_DEBUG       := $(BIN)/malloc-debug
MALLOC_DEBUG_OBJ   := $(OBJ)/tests/sloplibc/malloc-debug.o
MALLOC_DEBUG_AUDIT := $(BUILD)/.audit-malloc-debug

# Allocator scaling and differential tests (D-121): malloc.c rebuilt with the test-only
# instrumentation (-DSLOP_MALLOC_TEST=1) for each of the four library variants and linked
# ahead of that library, so the libraries themselves never contain it.
MALLOC_TEST_IMPLS := $(OBJ)/malloc-test/malloc.o $(OBJ)/malloc-test/malloc-debug.o \
                     $(OBJ)/malloc-test/malloc-ubsan.o $(OBJ)/malloc-test/malloc-ubsan-debug.o
MALLOC_TEST_OBJS  := $(foreach d,tests tests-debug ubsan/tests ubsan/tests-debug,\
                       $(OBJ)/$(d)/sloplibc/malloc-test.o $(OBJ)/$(d)/sloplibc/malloc-test-probe.o)
MALLOC_TEST_AUDITS := $(BUILD)/.audit-malloc-test $(BUILD)/.audit-malloc-test-debug \
                      $(BUILD)/.audit-malloc-test-ubsan $(BUILD)/.audit-malloc-test-ubsan-debug \
                      $(BUILD)/.audit-malloc-scale-rust
LIBC_TEST_INITRAMFS  := $(BUILD)/sloplibc-test-initramfs.cpio
ROOTFS_TEST          := $(BUILD)/rootfs-libc-test
LIBC_TEST_UBSAN_INITRAMFS := $(BUILD)/sloplibc-test-ubsan-initramfs.cpio
ROOTFS_TEST_UBSAN         := $(BUILD)/rootfs-libc-test-ubsan
