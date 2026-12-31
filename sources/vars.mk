# Variables of what this repository builds from the components' sources (rules.mk). The top Makefile reads
# every vars.mk before any rules.mk, and this one first.

# Every file the build rules are read from; the slopcc builds depend on it.
BUILD_FILES := Makefile scripts/toolchain.mk $(COMPONENTS:%=%/vars.mk) $(COMPONENTS:%=%/rules.mk) \
               sloplibc/objects.mk sloplibc/library.mk slopcrypto/library.mk \
               sloptls/library.mk

PROBE      := $(BIN)/toolchain-probe
PROBE_RUST := $(BIN)/toolchain-probe-rust
PROBE_OBJS := $(OBJ)/toolchain-probe/start.o $(OBJ)/toolchain-probe/probe.o

STAGE6_DISK_TEST_OBJ := $(OBJ)/tests/stage6/disk-test.o

STAGE6_ROOT_IMAGE_UBSAN := $(BUILD)/stage6-root-ubsan.img
STAGE6_ROOT_TREE_UBSAN := $(BUILD)/rootfs-stage6-ubsan

# A bin/ directory of symlinks with the names the image scripts expect, pointing at the
# UBSan builds (and at the normal builds for components outside criterion 8).
UBSAN_BIN := $(BUILD)/bin-ubsan
UBSAN_BIN_STAMP := $(UBSAN_BIN)/.stamp

# The SDK (D-238, D-240), its test image and its archive.
SDK_IMAGE          := $(BUILD)/sdk-image.cpio
SDK_IMAGE_PROGRAMS := slopinit slopctl sloplogd slopsh slopbox slopnet
# Its test part (D-248): recursive, because the components' vars.mk are read below.
SDK_TEST_FILES      = $(SLOPLIBC_UBSAN_LIB) $(SLOPLIBC_DEBUG_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
    $(SLOPCRYPTO_RSA_TEST_ENTRY)
# The test programs that sdk-test.py compares.
SDK_TEST_PROGRAMS  := slopbox-ubsan slopbox-guard-test slopbox-ps-race-test \
    slopbox-find-race-test slopsh-ubsan slopsh-fault-test-ubsan slopsh-fault-test \
    slopnet-parser-test \
    slopgfx-ubsan slopgfx-test-ubsan slopgfx-test \
    slopcrypto-test slopcrypto-test-ubsan slopcrypto-rust-test sloptls-test-ubsan \
    sloptls-trace-ubsan sloptls-trace spam-https-test-ubsan \
    sandbox-probe test-journal-record-at-path slopsetup-steps \
    sloplogd-ubsan journal-test ratelimit-test ratelimit-test-ubsan journal-fuzz journal-fuzz-ubsan \
    journal-fuzz-debug \
    slopinit-ubsan slopinit-test logfwd-test slopinit-control-test \
    slopctl-ubsan slopctl-at-path slopctl-at-path-ubsan \
    slopuser-ubsan login-ubsan login-verify-ubsan passwd-ubsan slopuser-test \
    slopuser-test-ubsan passwd-test passwd-test-ubsan slopuser-auth-test
# The spam in it, which tries the components' releases (D-254).
SDK_SPAM           := $(BIN)/spam
SDK_SPAM_AUDIT     := $(BUILD)/.audit-spam
SDK_ARCHIVE        := $(BUILD)/slopinux-sdk-$(shell cat scripts/sdk-version).tar.gz

# The Stage 1 image: slophello alone, as /init.
INITRAMFS          := $(BUILD)/slopinux-initramfs.cpio
