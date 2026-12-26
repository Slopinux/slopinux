# Variables of the images that test slopinit with the programs of many components. They stay here when
# slopinit moves (D-274). The top Makefile reads every vars.mk before any rules.mk.

SLOPINIT_SELFTEST  := $(BIN)/slopinit-selftest
SLOPINIT_SELFTEST_OBJ := $(OBJ)/tests/slopinit-selftest/selftest.o
SLOPINIT_SELFTEST_AUDIT := $(BUILD)/.audit-slopinit-selftest
SLOPINIT_SERVICE   := $(BIN)/slopinit-test-service
SLOPINIT_SERVICE_OBJ := $(OBJ)/tests/slopinit-selftest/test-service.o \
                        $(OBJ)/tests/slopinit-selftest/console-probe.o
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
SLOPINIT_IDENTITY    := tests/slopinit-selftest/passwd tests/slopinit-selftest/group \
                        tests/slopinit-selftest/root-only
