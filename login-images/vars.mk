# Variables of the images with the console login, and of the two test programs that only they have. The
# images have the programs of many components, so they stay here when slopuser moves (D-282). The top
# Makefile reads every vars.mk before any rules.mk.

LOGIN_SURVIVOR := $(BIN)/login-tty-survivor
LOGIN_SURVIVOR_OBJ := $(OBJ)/tests/login-images/tty-survivor.o
LOGIN_SURVIVOR_AUDIT := $(BUILD)/.audit-login-tty-survivor
# Issue #119: test-only helper that drives the real setuid passwd in the QEMU login
# image (never installed in a default image).
PASSWD_LOCK_PROBE := $(BIN)/passwd-lock-probe
PASSWD_LOCK_PROBE_OBJ := $(OBJ)/tests/login-images/passwd-lock-probe.o
PASSWD_LOCK_PROBE_AUDIT := $(BUILD)/.audit-passwd-lock-probe
LOGIN_INITRAMFS      := $(BUILD)/login-initramfs.cpio
ROOTFS_LOGIN         := $(BUILD)/rootfs-login
LOGIN_CONFIG         := config/slop/services-login
LOGIN_OVERLAY        := config/slop/login-overlay
LOGIN_SURVIVOR_INITRAMFS := $(BUILD)/login-survivor-initramfs.cpio
ROOTFS_LOGIN_SURVIVOR    := $(BUILD)/rootfs-login-survivor
PASSWD_LOCK_INITRAMFS := $(BUILD)/passwd-lock-initramfs.cpio
ROOTFS_PASSWD_LOCK   := $(BUILD)/rootfs-passwd-lock
LOGIN_UBSAN_INITRAMFS    := $(BUILD)/login-ubsan-initramfs.cpio
ROOTFS_LOGIN_UBSAN       := $(BUILD)/rootfs-login-ubsan
