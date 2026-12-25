# Variables of passwd. The top Makefile reads every vars.mk before any rules.mk.

PASSWD := $(BIN)/passwd
PASSWD_OBJS := $(OBJ)/passwd/passwd.o
PASSWD_AUDIT := $(BUILD)/.audit-passwd
# The test build does not link libslopauth.a: it compiles the library's sources again with its
# own hooks.
PASSWD_TEST := $(BIN)/passwd-test
PASSWD_TEST_OBJS := $(OBJ)/passwd-test/passwd.o $(OBJ)/passwd-test/slopauth/db.o \
                    $(OBJ)/passwd-test/slopauth/auth.o $(OBJ)/passwd-test/slopauth/attempts.o \
                    $(OBJ)/passwd-test/slopauth/name.o
PASSWD_TEST_AUDIT := $(BUILD)/.audit-passwd-test
PASSWD_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(PASSWD_OBJS))
PASSWD_UBSAN := $(BIN)/passwd-ubsan
PASSWD_UBSAN_AUDIT := $(BUILD)/.audit-passwd-ubsan
PASSWD_TEST_UBSAN_OBJS := $(patsubst $(OBJ)/passwd-test/%,$(OBJ)/ubsan/passwd-test/%,$(PASSWD_TEST_OBJS))
PASSWD_TEST_UBSAN := $(BIN)/passwd-test-ubsan
PASSWD_TEST_UBSAN_AUDIT := $(BUILD)/.audit-passwd-test-ubsan
ACCOUNT_TOOL_AUDITS += $(PASSWD_AUDIT) $(PASSWD_UBSAN_AUDIT)
# Issue #119: test-only helper that drives the real setuid passwd in the QEMU login
# image (never installed in a default image).
PASSWD_LOCK_PROBE := $(BIN)/passwd-lock-probe
PASSWD_LOCK_PROBE_OBJ := $(OBJ)/tests/passwd/passwd-lock-probe.o
PASSWD_LOCK_PROBE_AUDIT := $(BUILD)/.audit-passwd-lock-probe
PASSWD_LOCK_INITRAMFS := $(BUILD)/passwd-lock-initramfs.cpio
ROOTFS_PASSWD_LOCK   := $(BUILD)/rootfs-passwd-lock
