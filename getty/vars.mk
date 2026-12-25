# Variables of getty. The top Makefile reads every vars.mk before any rules.mk.

GETTY := $(BIN)/getty
GETTY_OBJS := $(OBJ)/getty/getty.o
GETTY_AUDIT := $(BUILD)/.audit-getty
GETTY_TEST := $(BIN)/getty-test
GETTY_TEST_OBJ := $(OBJ)/tests/getty/terminal-test.o
GETTY_TEST_AUDIT := $(BUILD)/.audit-getty-test
# Issue #135: test-only helper that leaves a broken terminal behind for getty, and the
# console-login image with it.
LOGIN_SURVIVOR := $(BIN)/login-tty-survivor
LOGIN_SURVIVOR_OBJ := $(OBJ)/tests/getty/tty-survivor.o
LOGIN_SURVIVOR_AUDIT := $(BUILD)/.audit-login-tty-survivor
LOGIN_SURVIVOR_INITRAMFS := $(BUILD)/login-survivor-initramfs.cpio
ROOTFS_LOGIN_SURVIVOR    := $(BUILD)/rootfs-login-survivor
