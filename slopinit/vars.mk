# Variables of slopinit. The top Makefile reads every vars.mk before any rules.mk.

# Stage 3 components: PID 1 and its control client, plus the journal daemon and client.
SLOPINIT_OBJS := $(OBJ)/slopinit/main.o $(OBJ)/slopinit/util.o \
                 $(OBJ)/slopinit/service.o $(OBJ)/slopinit/supervise.o \
                 $(OBJ)/slopinit/logfwd.o $(OBJ)/slopinit/control.o \
                 $(OBJ)/slopinit/reload.o $(OBJ)/slopinit/rescue.o
SLOPINIT       := $(BIN)/slopinit
SLOPINIT_AUDIT := $(BUILD)/.audit-slopinit
SLOPCTL        := $(BIN)/slopctl
SLOPCTL_OBJ    := $(OBJ)/slopinit/slopctl.o $(OBJ)/slopinit/util.o
SLOPCTL_AUDIT  := $(BUILD)/.audit-slopctl
SLOPINIT_TEST  := $(BIN)/slopinit-test
SLOPINIT_TEST_OBJS := $(OBJ)/tests/slopinit/service-test.o \
                      $(OBJ)/slopinit/service.o $(OBJ)/slopinit/reload.o \
                      $(OBJ)/slopinit/util.o $(OBJ)/slopinit/supervise.o \
                      $(OBJ)/slopinit/logfwd.o
SLOPINIT_TEST_AUDIT := $(BUILD)/.audit-slopinit-test
LOGFWD_TEST       := $(BIN)/logfwd-test
LOGFWD_TEST_OBJ   := $(OBJ)/tests/slopinit/logfwd-test.o
LOGFWD_TEST_IMPL  := $(OBJ)/tests/slopinit/logfwd-test-impl.o
LOGFWD_TEST_AUDIT := $(BUILD)/.audit-logfwd-test
SLOPINIT_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPINIT_OBJS))
SLOPINIT_UBSAN := $(BIN)/slopinit-ubsan
SLOPINIT_UBSAN_AUDIT := $(BUILD)/.audit-slopinit-ubsan
SLOPCTL_UBSAN_OBJ := $(OBJ)/ubsan/slopinit/slopctl.o $(OBJ)/ubsan/slopinit/util.o
SLOPCTL_UBSAN := $(BIN)/slopctl-ubsan
SLOPCTL_UBSAN_AUDIT := $(BUILD)/.audit-slopctl-ubsan

SLOPINIT_SELFTEST  := $(BIN)/slopinit-selftest
SLOPINIT_SELFTEST_OBJ := $(OBJ)/tests/slopinit/selftest.o
SLOPINIT_SELFTEST_AUDIT := $(BUILD)/.audit-slopinit-selftest
SLOPINIT_SERVICE   := $(BIN)/slopinit-test-service
SLOPINIT_SERVICE_OBJ := $(OBJ)/tests/slopinit/test-service.o \
                        $(OBJ)/tests/slopinit/console-probe.o
SLOPINIT_SERVICE_AUDIT := $(BUILD)/.audit-slopinit-test-service
SLOPINIT_INITRAMFS   := $(BUILD)/slopinit-initramfs.cpio
ROOTFS_SLOPINIT      := $(BUILD)/rootfs-slopinit
SLOPINIT_REBOOT_INITRAMFS := $(BUILD)/slopinit-reboot-initramfs.cpio
ROOTFS_SLOPINIT_REBOOT    := $(BUILD)/rootfs-slopinit-reboot
SLOPINIT_SIGTERM_INITRAMFS := $(BUILD)/slopinit-sigterm-initramfs.cpio
ROOTFS_SLOPINIT_SIGTERM    := $(BUILD)/rootfs-slopinit-sigterm
SLOPINIT_SIGINT_INITRAMFS := $(BUILD)/slopinit-sigint-initramfs.cpio
ROOTFS_SLOPINIT_SIGINT    := $(BUILD)/rootfs-slopinit-sigint
SLOPINIT_NOLOG_INITRAMFS := $(BUILD)/slopinit-nolog-initramfs.cpio
ROOTFS_SLOPINIT_NOLOG    := $(BUILD)/rootfs-slopinit-nolog
SLOPINIT_CONFIG      := config/slop/services
SLOPINIT_NOLOG_CONFIG := config/slop/services-nolog
SLOPINIT_UBSAN_INITRAMFS := $(BUILD)/slopinit-ubsan-initramfs.cpio
ROOTFS_SLOPINIT_UBSAN    := $(BUILD)/rootfs-slopinit-ubsan
# Stage 6 #4 test identity database and root-only probe file.
SLOPINIT_IDENTITY    := tests/slopinit/passwd tests/slopinit/group \
                        tests/slopinit/root-only
