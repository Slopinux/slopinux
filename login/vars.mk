# Variables of login. The top Makefile reads every vars.mk before any rules.mk.

LOGIN := $(BIN)/login
LOGIN_OBJS := $(OBJ)/login/login.o
LOGIN_AUDIT := $(BUILD)/.audit-login
LOGIN_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(LOGIN_OBJS))
LOGIN_UBSAN := $(BIN)/login-ubsan
LOGIN_UBSAN_AUDIT := $(BUILD)/.audit-login-ubsan
ACCOUNT_TOOL_AUDITS += $(LOGIN_AUDIT) $(LOGIN_UBSAN_AUDIT)
# The console-login images. getty and passwd have one each with a test program in addition.
LOGIN_INITRAMFS      := $(BUILD)/login-initramfs.cpio
ROOTFS_LOGIN         := $(BUILD)/rootfs-login
LOGIN_CONFIG         := config/slop/services-login
LOGIN_OVERLAY        := config/slop/login-overlay
LOGIN_UBSAN_INITRAMFS    := $(BUILD)/login-ubsan-initramfs.cpio
ROOTFS_LOGIN_UBSAN       := $(BUILD)/rootfs-login-ubsan
