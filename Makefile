# Slopinux build system. See docs/ARCHITECTURE.md §8.
#
# This file holds what belongs to no single component: the whole-image rules and the
# tests of the build itself. The tools, the flags and the rule for Rust programs are in
# scripts/toolchain.mk, which builds with the SDK share (D-238). Each component keeps
# its variables in <component>/vars.mk and its rules in <component>/rules.mk. Make expands
# a rule's prerequisites when it reads the rule, so every vars.mk is read before the first
# rules.mk; the order within COMPONENTS matters only to variables defined with := from
# those of another component.

CURDIR := $(abspath .)

# Where the shared scripts are. Rules that a component takes along to its own repository use
# this name, because there they are in sdk/ (scripts/sdk.mk, D-249).
SCRIPTS    := scripts
BUILD_STEP := $(CURDIR)/scripts/build-step.sh
ELF_AUDIT  := scripts/elf-audit.py
SLOPLIBC_INCLUDE := sloplibc/include
# Only a component's own repository can link another sloplibc than its SDK's (sdk.mk).
SLOPLIBC_CANDIDATE :=
SLOPCRYPTO_INCLUDE := slopcrypto/include
INCLUDES   := -I$(SLOPLIBC_INCLUDE) -Isloplibc/arch/x86_64 -Islopinit -Isloplogd
# The kernel of the images and of every QEMU suite is the release that scripts/kernel.lock pins
# (D-283). KERNEL=FILE takes another one. toolchain.mk, which the SDK shares, has the build host's
# kernel as its default, so this comes first.
KERNEL ?= $(BUILD_ABS)/kernel/vmlinuz
include scripts/toolchain.mk

ROOTFS  := $(BUILD)/rootfs

# The default goal is all, whichever rule is read first.
.DEFAULT_GOAL := all

COMPONENTS := sloplibc slopcrypto slopauth slopuser login-images slophello slopinit \
              slopinit-selftest slopctl sloplogd sloplog slopbox slopgfx slopnet slopsh sloptls spam slopcc-build \
              test-crash-writer test-journal-record slopsetup slopinstall stage10 \
              rust-port
# Every file the build rules are read from; the slopcc builds depend on it.
BUILD_FILES := Makefile scripts/toolchain.mk $(COMPONENTS:%=%/vars.mk) $(COMPONENTS:%=%/rules.mk) \
               sloplibc/objects.mk sloplibc/library.mk slopcrypto/library.mk \
               sloptls/library.mk

# What the main targets run. Each rules.mk adds its component's own: ALL_TARGETS for
# all, CHECK_TARGETS for check, QEMU_SUITES and SLOPCC_QEMU_SUITES (the suites of the
# slopcc build) for run-tests.
ALL_TARGETS        :=
CHECK_TARGETS      :=
QEMU_SUITES        :=
SLOPCC_QEMU_SUITES :=

PROBE      := $(BIN)/toolchain-probe
PROBE_RUST := $(BIN)/toolchain-probe-rust
PROBE_OBJS := $(OBJ)/toolchain-probe/start.o $(OBJ)/toolchain-probe/probe.o

# Stage 6 #1: proves that an ext4 root on a virtio disk survives a restart.
STAGE6_DISK_TEST := $(BIN)/stage6-disk-test
STAGE6_DISK_TEST_OBJ := $(OBJ)/tests/stage6/disk-test.o
STAGE6_DISK_TEST_AUDIT := $(BUILD)/.audit-stage6-disk-test
STAGE6_DISK_IMAGE := $(BUILD)/stage6-disk.img
STAGE6_DISK_ROOTFS := $(BUILD)/rootfs-stage6-disk

# Stage 6 #9: the real ext4 root image (login, two users, per-user service, journal).
STAGE6_CONFIG := config/slop/services-stage6
STAGE6_OVERLAY := config/slop/stage6-overlay
# What every rule that builds this image reads beside the programs.
STAGE6_ROOT_SOURCES := scripts/stage10.py scripts/mkcpio.py scripts/make-disk-image.sh \
    scripts/image_report.py scripts/file_set.py scripts/elf-audit.py scripts/base_packages.py \
    scripts/release.py packages/base.toml \
    config/slop/sloplog.conf $(wildcard $(STAGE6_CONFIG)/*/*.conf) \
    $(shell find $(STAGE6_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
STAGE6_ROOT_IMAGE := $(BUILD)/stage6-root.img
STAGE6_ROOT_TREE := $(BUILD)/rootfs-stage6
STAGE6_ROOT_IMAGE_UBSAN := $(BUILD)/stage6-root-ubsan.img
STAGE6_ROOT_TREE_UBSAN := $(BUILD)/rootfs-stage6-ubsan

# A bin/ directory of symlinks with the names the image scripts expect, pointing at the
# UBSan builds (and at the normal builds for components outside criterion 8).
UBSAN_BIN := $(BUILD)/bin-ubsan
UBSAN_BIN_STAMP := $(UBSAN_BIN)/.stamp

# Network-enabled development image; the plain shell archive remains kernel-independent.
RUN_INITRAMFS       := $(BUILD)/run-initramfs.cpio
# The backend for `make run-vga`; empty keeps the serial-only boot.
QEMU_DISPLAY        ?= gtk
RUN_CONFIG          := config/slop/services-run
RUN_OVERLAY         := config/slop/run

# The images of the display workstream (D-123): the VGA text console, a login on both
# consoles, and slopgfx on QEMU's framebuffer.
VGA_INITRAMFS        := $(BUILD)/vga-initramfs.cpio
ROOTFS_VGA           := $(BUILD)/rootfs-vga
VGA_CONFIG           := config/slop/services-vga
VGA_LOGIN_INITRAMFS  := $(BUILD)/vga-login-initramfs.cpio
ROOTFS_VGA_LOGIN     := $(BUILD)/rootfs-vga-login
VGA_LOGIN_CONFIG     := config/slop/services-vga-login
# Display workstream: QEMU's bochs-drm framebuffer driver from the booting kernel.
GPU_KMODS            := $(BUILD)/kmods-gpu
GPU_MODULES          := bochs i8042 atkbd evdev psmouse
GFX_INITRAMFS        := $(BUILD)/gfx-initramfs.cpio
ROOTFS_GFX           := $(BUILD)/rootfs-gfx
GFX_CONFIG           := config/slop/services-gfx
GFX_OVERLAY          := config/slop/gfx

# slopsh's two scripts in every slopinit image, for slopinit's self-test, and the plain image
# with an interactive slopsh, which `make run` extends.
SLOPSH_SMOKE := tests/slopsh/smoke.sl tests/slopsh/posix.sl
SLOPSH_INITRAMFS     := $(BUILD)/slopsh-initramfs.cpio
ROOTFS_SLOPSH        := $(BUILD)/rootfs-slopsh
SLOPSH_CONFIG        := config/slop/services-shell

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
    sandbox-probe test-journal-record-at-path slopsetup-steps slopinstall-steps \
    sloplogd-ubsan journal-test ratelimit-test ratelimit-test-ubsan journal-fuzz journal-fuzz-ubsan \
    journal-fuzz-debug \
    slopinit-ubsan slopinit-test logfwd-test slopinit-control-test \
    slopctl-ubsan slopctl-at-path slopctl-at-path-ubsan \
    slopuser-ubsan login-ubsan login-verify-ubsan passwd-ubsan slopuser-test \
    slopuser-test-ubsan passwd-test passwd-test-ubsan slopuser-auth-test
# The spam in it, which tries the components' releases. When spam has moved to its own
# repository, this is the program of its pinned package (D-254).
SDK_SPAM           := $(BIN)/spam
SDK_SPAM_AUDIT     := $(BUILD)/.audit-spam
SDK_ARCHIVE        := $(BUILD)/slopinux-sdk-$(shell cat scripts/sdk-version).tar.gz

# The tests of the components' future repositories (D-249). slopsh's also runs slopsh-test, so
# it needs a quiet machine; it also builds, so nothing runs beside it (CHECK_LAST).
SPLIT_TESTS := $(patsubst %/repository/split.toml,split-test-%,$(wildcard */repository/split.toml))
SPLIT_TESTS_LAST := split-test-slopsh

include $(COMPONENTS:%=%/vars.mk)

# Stage 6 criterion 8: UBSan trap builds of the remaining runtime components. Each
# component object is compiled with UBSAN_FLAGS and linked against the UBSan sloplibc and
# the original _start. The production binaries are exercised by the host suites where
# their success path works unprivileged, and by the UBSan QEMU images where it
# needs root. The test builds are instrumented too so the full passwd/slopuser code runs
# on the host.
UBSAN_COMPONENT_AUDITS := $(SLOPINIT_UBSAN_AUDIT) $(SLOPCTL_UBSAN_AUDIT) \
                          $(SLOPLOGD_UBSAN_AUDIT) $(SLOPBOX_UBSAN_AUDIT) \
                          $(SLOPUSER_UBSAN_AUDITS) $(SLOPGFX_UBSAN_AUDIT) \
                          $(SLOPGFX_TEST_UBSAN_AUDIT)

.PHONY: all check check-env toolchain-check analyze analyze-test mkcpio-test \
    initramfs-deps-test object-deps-test run-test-images-test run-tests-order-test \
    checkout-path-test \
    component-limits-test component-selectors-test hostcaps-test decisions-check \
    decisions-check-test ubsan-components initramfs-test repro-check run run-slopsh \
    slopsh-initramfs run-test-slopsh \
    console-image-test run-tests run-test-stage6-system-ubsan run-qemu-test stage6-disk-test \
    stage6-disk-image run-test-stage6-disk \
    run-test-stage6-crash stage6-root-image stage6-root-image-ubsan run-test-stage6-system \
    run-test-userdb-recovery clean elf-audit-test clippy-toolchain-probe-rust clippy \
    kernel-module-test kernel-pin-test rust-version-test run-network-test attribution-test stage6-journal-test \
    journal-chain-test journal-chain-test-ubsan \
    check-parts-test docs-only-test stage6-packages-test \
    locked-image-test image-report-test run-test-stage6-packages packages base-commands-test sdk sdk-archive \
    sdk-test run-test-sdk run-recipe-test component-ci-test release-test split-test released-inputs-test \
    released-records-check \
    vga-initramfs vga-login-initramfs vga-login-initramfs-test gfx-initramfs run-vga \
    run-vga-login run-gfx run-test-vga run-test-vga-shell run-test-gfx \
    gpu-kernel-selection-force

ALL_TARGETS += $(STAGE6_DISK_TEST_AUDIT) $(UBSAN_COMPONENT_AUDITS)
CHECK_TARGETS += stage6-journal-test journal-chain-test journal-chain-test-ubsan check-env rust-version-test kernel-module-test \
    kernel-pin-test all \
    toolchain-check ubsan-components analyze analyze-test mkcpio-test initramfs-deps-test \
    checkout-path-test \
    object-deps-test run-test-images-test run-tests-order-test component-limits-test \
    component-selectors-test hostcaps-test initramfs-test run-qemu-test run-network-test \
    console-image-test vga-login-initramfs-test repro-check elf-audit-test decisions-check \
    decisions-check-test attribution-test check-parts-test docs-only-test stage6-packages-test \
    base-commands-test locked-image-test image-report-test sdk-test run-recipe-test component-ci-test \
    release-test released-inputs-test released-records-check \
    $(filter-out $(SPLIT_TESTS_LAST),$(SPLIT_TESTS))
QEMU_SUITES += run-test-stage6-disk run-test-stage6-system run-test-stage6-packages \
    run-test-stage6-crash run-test-slopsh \
    run-test-userdb-recovery run-test-stage6-system-ubsan run-test-sdk \
    run-test-vga run-test-vga-shell run-test-gfx

include $(COMPONENTS:%=%/rules.mk)

# ---------------------------------------------------------------------------
# The pinned kernel (D-283)

# What uses the kernel, so that it is fetched before. run-test-images-test finds what is missing here,
# and that nothing of `make check` is here: its images get a stand-in, tests/kernelfixture.py.
KERNEL_USERS := $(QEMU_SUITES) $(SLOPCC_QEMU_SUITES) run run-vga run-vga-login run-gfx \
    run-login run-login-ubsan run-login-survivor run-login-slopcc run-login-ubsan-slopcc \
    run-slophello run-test-rust-std run-test-rust-native \
    $(GPU_KMODS)/selected-kernel $(GPU_KMODS)/load-order \
    $(NET_KMODS)/selected-kernel $(NET_KMODS)/load-order \
    image iso live-iso image-locks locked-images run-test-locked-media run-test-medium

PINNED_KERNEL :=
ifeq ($(origin KERNEL),file)
PINNED_KERNEL := $(KERNEL)
# Where kernel-module.py finds the lists of its drivers, also in a make that a suite starts.
export MODULES_ROOT := $(BUILD_ABS)/kernel/lib/modules
KERNEL_LOCK := scripts/kernel.lock
# Always run: it compares the content, because a changed lock can have an old time. An unchanged
# kernel keeps its time, so nothing that depends on it is built again.
.PHONY: pinned-kernel-check
$(PINNED_KERNEL): pinned-kernel-check
	@$(PYTHON) -B scripts/kernel-pin.py "$(KERNEL_LOCK)" "$(SLOPCC_DOWNLOADS)" $(BUILD_ABS)/kernel
endif
$(KERNEL_USERS): $(PINNED_KERNEL)

# ---------------------------------------------------------------------------
# The main targets

all: $(ALL_TARGETS)

# Every suite may run beside the others (make -j4 check, D-189), except those after the
# first .WAIT, which depend on timing and need a quiet machine: each test of the slopsh
# suites has a time limit for what it waits for, and the HTTP suites bound wall-clock times
# tightly (for example 1.4 to 2.0 s). Add new suites before the first .WAIT.
CHECK_LAST := .WAIT slopsh-test slopsh-test-ubsan .WAIT $(SPLIT_TESTS_LAST) \
    .WAIT spam-http-run .WAIT spam-https-run
# spam/rules.mk, a copy that is changed only in SPAM's repository, also has four targets there that
# need the kernel (D-283). run-tests has the two suites, and repro-check builds the two images.
CHECK_WITH_KERNEL := run-test-spam-repo run-test-spam-publish spam-http-initramfs \
    spam-https-initramfs
check: $(filter-out $(CHECK_WITH_KERNEL),$(CHECK_TARGETS)) $(CHECK_LAST)
	@echo "check: PASS"

# Every QEMU suite. Fails if any suite fails; a new suite goes into its component's
# QEMU_SUITES. The suites are prerequisites, so `make -j4 run-tests` boots several guests
# at a time (D-189). The slopcc build's suites wait for the default build's (D-149).
run-tests: $(QEMU_SUITES) .WAIT $(SLOPCC_QEMU_SUITES)

clippy-toolchain-probe-rust:
	@mkdir -p $(BUILD)/test/clippy/toolchain-probe-rust
	@$(BUILD_STEP) $(LOGS)/clippy-toolchain-probe-rust.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type bin \
	    --out-dir $(BUILD)/test/clippy/toolchain-probe-rust --emit=metadata \
	    tests/toolchain/probe-rust.rs
CLIPPY_TARGETS += clippy-toolchain-probe-rust
CLIPPY_ROOTS += tests/toolchain/probe-rust.rs

clippy: $(CLIPPY_TARGETS)
	@echo "clippy: PASS ($(words $(CLIPPY_TARGETS)) crates)"

# ---------------------------------------------------------------------------
# Stage 6 criterion 8: UBSan trap builds of slopinit, slopctl, sloplogd, slopbox,
# slopuser, login, login-verify and passwd (plus the passwd/slopuser test builds so the full code runs
# on the host). The probes in ubsan-trap-test.sh check every *-ubsan binary for traps and
# for a UBSan library in its linker map.

# slopuser/rules.mk has the rule for its own, which must also have no test hook (D-083).
$(filter-out $(SLOPUSER_UBSAN_AUDITS),$(UBSAN_COMPONENT_AUDITS)): \
    $(BUILD)/.audit-%-ubsan: $(BIN)/%-ubsan scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*-ubsan.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "$*-ubsan: audited"

ubsan-components: $(UBSAN_COMPONENT_AUDITS)

# ---------------------------------------------------------------------------
# Stage 6 #1: ext4 persistence probe (test binary and disk image)

$(OBJ)/tests/stage6/%.o: tests/stage6/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-stage6-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(STAGE6_DISK_TEST): $(STAGE6_DISK_TEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-stage6-disk-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(STAGE6_DISK_TEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(STAGE6_DISK_TEST_AUDIT): $(STAGE6_DISK_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-stage6-disk-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(STAGE6_DISK_TEST).map $(STAGE6_DISK_TEST)
	@touch $@
	@echo "stage6-disk-test: audited"

stage6-disk-test: $(STAGE6_DISK_TEST_AUDIT)

stage6-disk-image: $(STAGE6_DISK_TEST_AUDIT) scripts/make-disk-image.sh
	@$(BUILD_STEP) $(LOGS)/stage6-disk-image.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-disk-image.sh $(STAGE6_DISK_TEST) $(STAGE6_DISK_IMAGE) \
	    $(STAGE6_DISK_ROOTFS)

# Stage 6 #9: real ext4 root image and two-boot system integration

stage6-root-image: $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                   $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                   $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(SLOPUSER_AUDIT) \
                   $(TEST_JOURNAL_RECORD_AUDIT) $(TEST_CRASH_WRITER_AUDIT) \
                   $(STAGE6_ROOT_SOURCES)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    $(PYTHON) scripts/stage10.py stage6 $(BIN) \
	    $(STAGE6_ROOT_IMAGE) $(STAGE6_ROOT_TREE)

# The packages of the base system, ready to be signed (D-245).
BASE_PACKAGES := $(BUILD)/packages
BASE_PACKAGES_AUDITS := $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) $(SLOPLOG_AUDIT) \
    $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(GETTY_AUDIT) $(LOGIN_AUDIT) $(LOGIN_VERIFY_AUDIT) \
    $(PASSWD_AUDIT) $(SLOPUSER_AUDIT) $(SLOPNET_AUDIT) \
    $(BUILD)/.audit-spam $(SLOPGFX_AUDIT) $(SLOPSETUP_AUDIT) $(SLOPINSTALL_AUDIT)

packages: $(BASE_PACKAGES_AUDITS)
	@$(PYTHON) scripts/base_packages.py $(BIN) $(BASE_PACKAGES)

# The same image from the same programs, packed, published, installed and taken from the
# installed profile (D-237): byte for byte the normal one.
stage6-packages-test: stage6-root-image $(BASE_PACKAGES_AUDITS) $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    $(PYTHON) scripts/tests/stage6-packages-test.py

# The same image from the packages and tools that a lock file names, and what must stop that
# build (D-250).
locked-image-test: stage6-root-image $(BASE_PACKAGES_AUDITS) $(SLOPHELLO_AUDIT) $(MEDIUM_NEEDS)
	@BUILD="$(BUILD)" IMAGE="$(STAGE6_ROOT_IMAGE)" PROGRAMS="$(MEDIUM_PROGRAMS)" \
	    $(PYTHON) scripts/tests/locked-image-test.py

# The report of the Stage 6 image is what the image holds, and notices changes (D-251).
image-report-test: stage6-root-image $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    $(PYTHON) scripts/tests/image-report-test.py

# No package has a command of the images' /bin in its bin/, except its own (D-243), and
# every program of an image is in one package (D-245).
base-commands-test: stage6-root-image packages
	@BUILD="$(BUILD)" TREE="$(STAGE6_ROOT_TREE)" PACKAGES="$(BASE_PACKAGES)" \
	    RUST_SYSROOT="$(RUST_SYSROOT)" $(PYTHON) scripts/tests/base-commands-test.py

$(UBSAN_BIN_STAMP): $(UBSAN_COMPONENT_AUDITS) $(SLOPSH_UBSAN_AUDITS) \
                    $(SLOPLOG_AUDIT) $(GETTY_AUDIT) $(SLOPINIT_SELFTEST_AUDIT) \
                    $(SLOPINIT_SERVICE_AUDIT) $(TEST_JOURNAL_RECORD_AUDIT) \
                    $(TEST_CRASH_WRITER_AUDIT)
	@rm -rf $(UBSAN_BIN)
	@mkdir -p $(UBSAN_BIN)
	@ln -s $(SLOPINIT_UBSAN) $(UBSAN_BIN)/slopinit
	@ln -s $(SLOPCTL_UBSAN) $(UBSAN_BIN)/slopctl
	@ln -s $(SLOPLOGD_UBSAN) $(UBSAN_BIN)/sloplogd
	@ln -s $(SLOPLOG) $(UBSAN_BIN)/sloplog
	@ln -s $(SLOPBOX_UBSAN) $(UBSAN_BIN)/slopbox
	@ln -s $(SLOPSH_UBSAN) $(UBSAN_BIN)/slopsh
	@ln -s $(GETTY) $(UBSAN_BIN)/getty
	@ln -s $(LOGIN_UBSAN) $(UBSAN_BIN)/login
	@ln -s $(LOGIN_VERIFY_UBSAN) $(UBSAN_BIN)/login-verify
	@ln -s $(PASSWD_UBSAN) $(UBSAN_BIN)/passwd
	@ln -s $(SLOPUSER_UBSAN) $(UBSAN_BIN)/slopuser
	@ln -s $(SLOPINIT_SELFTEST) $(UBSAN_BIN)/slopinit-selftest
	@ln -s $(SLOPINIT_SERVICE) $(UBSAN_BIN)/slopinit-test-service
	@ln -s $(TEST_JOURNAL_RECORD) $(UBSAN_BIN)/test-journal-record
	@ln -s $(TEST_CRASH_WRITER) $(UBSAN_BIN)/test-crash-writer
	@touch $@

stage6-root-image-ubsan: $(UBSAN_BIN_STAMP) $(STAGE6_ROOT_SOURCES)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    $(PYTHON) scripts/stage10.py stage6 $(UBSAN_BIN) \
	    $(STAGE6_ROOT_IMAGE_UBSAN) $(STAGE6_ROOT_TREE_UBSAN)

run-test-stage6-disk: stage6-disk-image
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" IMAGE="$(STAGE6_DISK_IMAGE)" \
	    TIMEOUT="$(TIMEOUT)" scripts/tests/disk-persistence-test.sh

run-test-stage6-system: stage6-root-image
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-system: KERNEL is not set (make run-test-stage6-system KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    TIMEOUT="$(call qemu_timeout,180)" $(PYTHON) scripts/tests/stage6-system-test.py

# slopuser installed, updated and rolled back with SPAM in that image: `passwd` stays the
# set-user-ID /bin/passwd (D-243). One boot; its deadline is that of run-test-stage6-system,
# times the ratio of the two suites' TCG times (docs/TESTING.md).
run-test-stage6-packages: stage6-root-image $(LOGIN_VERIFY_AUDIT) $(BUILD)/.audit-spam
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-packages: KERNEL is not set (make run-test-stage6-packages KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    LABEL="slopuser from a package on the Stage 6 image" \
	    TIMEOUT="$(call qemu_timeout,210)" $(PYTHON) scripts/tests/stage6-packages-boot-test.py

# The account databases on the real root (#61, #62): unsafe files refused by login and a
# user = unit, a damaged passwd reported as FILE:LINE and repaired from a slop.rescue
# boot (D-076, D-077). Five boots of a copy of the Stage 6 image; the deadline is per
# boot (D-081).
run-test-userdb-recovery: stage6-root-image
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-userdb-recovery: KERNEL is not set (make run-test-userdb-recovery KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    TIMEOUT="$(call qemu_timeout,210)" $(PYTHON) scripts/tests/userdb-recovery-test.py

run-test-stage6-system-ubsan: stage6-root-image-ubsan
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-system-ubsan: KERNEL is not set (make run-test-stage6-system-ubsan KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE_UBSAN)" \
	    TIMEOUT="$(call qemu_timeout,270)" LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),70)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),70)" \
	    LABEL="Stage 6 #9 two-boot system integration (UBSan binaries)" \
	    $(PYTHON) scripts/tests/stage6-system-test.py

# Kill the VM mid-write on the journaled root, three times, and boot again (D-080).
run-test-stage6-crash: stage6-root-image
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-crash: KERNEL is not set (make run-test-stage6-crash KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    TIMEOUT="$(call qemu_timeout,480)" $(PYTHON) scripts/tests/stage6-crash-test.py

# ---------------------------------------------------------------------------
# Stage 0 toolchain probe (kept as a regression check for the flags)

$(OBJ)/toolchain-probe/%.o: tests/toolchain/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-probe-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(OBJ)/toolchain-probe/start.o: tests/toolchain/start.S
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-probe-start.o.log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(PROBE): $(PROBE_OBJS)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-$(notdir $@).log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $(PROBE_OBJS)

# The Rust probe uses nothing but core (no sloplibc): it checks the production
# rustc and linker flags on their own, and the audit's self-test builds variants of it.
$(PROBE_RUST): tests/toolchain/probe-rust.rs
	@mkdir -p $(dir $@) $(OBJ)/toolchain-probe-rust
	@$(BUILD_STEP) $(LOGS)/rustc-toolchain-probe-rust.log \
	    $(RUSTC) $(RUSTFLAGS) $(RUSTLINK) --out-dir $(OBJ)/toolchain-probe-rust \
	    -C link-arg=-Map=$@.map --emit=link=$@ $<

toolchain-check: $(PROBE) $(PROBE_RUST)
	@$(BUILD_STEP) $(LOGS)/audit-$(notdir $(PROBE)).log \
	    $(PYTHON) scripts/elf-audit.py --map $(PROBE).map $(PROBE)
	@$(BUILD_STEP) $(LOGS)/run-$(notdir $(PROBE)).log $(PROBE)
	@$(BUILD_STEP) $(LOGS)/audit-$(notdir $(PROBE_RUST)).log \
	    $(RUST_AUDIT) --map $(PROBE_RUST).map $(PROBE_RUST)
	@$(BUILD_STEP) $(LOGS)/run-$(notdir $(PROBE_RUST)).log $(PROBE_RUST)
	@echo "toolchain-check: PASS (clean, audited, runs on host)"

# ---------------------------------------------------------------------------
# The SDK (D-238): what a component needs to build and test without this repository. Always
# written again, so that a header removed here does not stay in it.

sdk: $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(SLOPCRYPTO_LIB) $(SDK_SPAM_AUDIT) $(SDK_IMAGE) \
     $(SDK_TEST_FILES)
	@$(PYTHON) scripts/make-sdk.py $(BUILD)/sdk $(SLOPLIBC_START) $(SLOPLIBC_LIB) \
	    $(SLOPCRYPTO_LIB) $(SDK_SPAM) $(SDK_IMAGE) $(SDK_TEST_FILES)

# The SDK as one versioned archive, which the components' repositories pin (D-240).
sdk-archive: sdk
	@$(PYTHON) scripts/make-sdk-archive.py $(BUILD)/sdk $(SDK_ARCHIVE)

# The system in which a component's boot test runs (D-240).
$(SDK_IMAGE): $(SDK_IMAGE_PROGRAMS:%=$(BUILD)/.audit-%) scripts/make-sdk-image.py \
              scripts/mkcpio.py Makefile $(shell find config/slop/sdk-image | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/sdk-image.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    $(PYTHON) scripts/make-sdk-image.py $(BIN) $@ $(SDK_IMAGE_PROGRAMS)

# The ordinary build of the components that build with the SDK.
SDK_TEST_COMPONENTS := $(LIBDIR)/start.o $(SLOPLIBC_LIB) $(SLOPLIBC_UBSAN_LIB) $(SLOPLIBC_RLIB) \
    $(SLOPHELLO_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
    $(SLOPNET_AUDIT) $(SLOPGFX_AUDIT) $(SLOPCRYPTO_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
    $(SLOPCRYPTO_RLIB) $(SLOPTLS_RLIB) $(BUILD)/.audit-spam \
    $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) $(SLOPLOG_AUDIT) \
    $(TEST_JOURNAL_RECORD_AUDIT) $(TEST_CRASH_WRITER_AUDIT) \
    $(SLOPSETUP_AUDIT) $(SLOPINSTALL_AUDIT) \
    $(GETTY_AUDIT) $(LOGIN_AUDIT) $(LOGIN_VERIFY_AUDIT) $(PASSWD_AUDIT) $(SLOPUSER_AUDIT)

# One component at a time built from its own directory and the SDK: the same bytes.
sdk-test: sdk-archive $(SDK_TEST_COMPONENTS) \
          $(SDK_TEST_PROGRAMS:%=$(BUILD)/.audit-%)
	@BUILD="$(BUILD)" SDK_SPAM="$(SDK_SPAM)" ARCHIVE="$(SDK_ARCHIVE)" MAKE="$(MAKE_COMMAND)" \
	    CC="$(CC)" LD="$(LD)" PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" $(PYTHON) scripts/tests/sdk-test.py

# The script in the SDK that runs a library's recipe (D-280).
run-recipe-test: sdk
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/run-recipe-test.py

# Boot tests as a component's repository runs them, and what must make them fail (D-240). Without a
# TIMEOUT here, each has the one of its repository.
run-test-sdk: sdk-archive
	@BUILD="$(BUILD)" ARCHIVE="$(SDK_ARCHIVE)" MAKE="$(MAKE_COMMAND)" CC="$(CC)" LD="$(LD)" \
	    PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" KERNEL="$(KERNEL)" \
	    TIMEOUT="$(call qemu_timeout,)" $(PYTHON) scripts/tests/sdk-boot-test.py

# A trial release of slophello with scripts/release.py, in copies of a repository of its own
# (D-241).
release-test: $(SLOPHELLO_AUDIT) $(BUILD)/.audit-spam $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) -B scripts/tests/release-test.py

# The future repository of each component that has a split.toml, written by
# scripts/split-component.py and tested and released there (D-246, D-249). slopsh and the
# pinned slopcc build the release's recipe.
.PHONY: $(SPLIT_TESTS)
$(SPLIT_TESTS): split-test-%: sdk-archive $(SDK_TEST_COMPONENTS) $(SLOPCC_PACKAGES)/SHA256SUMS
	@BUILD="$(BUILD)" ARCHIVE="$(SDK_ARCHIVE)" MAKE="$(MAKE_COMMAND)" CC="$(CC)" LD="$(LD)" \
	    PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" \
	    $(PYTHON) -B scripts/tests/split-test.py $*

# Their test programs are compared too, linked with the library that is built there (D-260).
split-test-sloplibc: $(LIBC_TEST_AUDIT) $(LIBC_TEST_UBSAN_AUDIT) $(RUST_TEST_AUDIT)
split-test-slopcrypto: slopcrypto-test $(BUILD)/.audit-slopcrypto-rust-test \
    $(BUILD)/.audit-sloptls-trace

split-test: $(filter-out $(SPLIT_TESTS_LAST),$(SPLIT_TESTS)) .WAIT $(SPLIT_TESTS_LAST)
	@echo "split-test: PASS ($(words $(SPLIT_TESTS)) components)"

# ---------------------------------------------------------------------------
# Interactive boot

# slopinit with the journal and an interactive slopsh on the console (make run-slopsh).
slopsh-initramfs: $(SLOPSH_INITRAMFS)

$(SLOPSH_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                     $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                     $(SLOPINIT_SELFTEST_AUDIT) \
                     $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                     $(SLOPINIT_IDENTITY) \
                     scripts/mkcpio.py $(wildcard $(SLOPSH_CONFIG)/available/*.conf) \
                     $(wildcard $(SLOPSH_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopsh.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPSH_CONFIG) $@ $(ROOTFS_SLOPSH)

# Drive the actual default boot over its serial console.
run-test-slopsh: $(RUN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-slopsh: KERNEL is not set (make run-test-slopsh KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(RUN_INITRAMFS)" TIMEOUT="$(call qemu_timeout,120)" \
	    $(PYTHON) scripts/tests/slopsh-console-test.py "$(MAKE_COMMAND)"

# Interactive development boot, with the selected kernel's virtio driver.
$(BUILD)/run-initramfs.cpio: $(SLOPSH_INITRAMFS) $(SLOPNET_AUDIT) $(NET_KMODS)/load-order \
                  $(wildcard $(RUN_CONFIG)/available/*.conf) \
                  $(wildcard $(RUN_CONFIG)/enabled/*.conf) \
                  $(shell find $(RUN_OVERLAY) -type f 2>/dev/null)
	@$(BUILD_STEP) $(LOGS)/initramfs-run.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=slopnet SLOPINIT_OVERLAY=$(RUN_OVERLAY) \
	    SLOPINIT_KMODS=$(NET_KMODS) \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(RUN_CONFIG) $@ $(BUILD)/rootfs-run

# Boot slopinit with an interactive slopsh on the console. Quit with `slopctl poweroff`
# (or Ctrl-A X); a shell that exits is restarted by slopinit.
run: $(RUN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(RUN_INITRAMFS)" \
	    QEMU_NET="-nic user,model=virtio-net-pci" \
	    QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= scripts/run-qemu.sh run

run-slopsh: run

# ---------------------------------------------------------------------------
# The images of the display workstream and their QEMU suites. They hold programs of several
# components, so their rules are not in slopgfx's rules.mk.

# Dual-console login image: the same accounts and login, with one getty on ttyS0
# and one on the VGA virtual terminal tty1 (explicit `tty` unit key).
vga-login-initramfs: $(VGA_LOGIN_INITRAMFS)

$(VGA_LOGIN_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                        $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                        $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                        $(SLOPSH_SMOKE) $(SLOPINIT_SELFTEST_AUDIT) \
                        $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                        scripts/mkcpio.py $(wildcard $(VGA_LOGIN_CONFIG)/available/*.conf) \
                        $(wildcard $(VGA_LOGIN_CONFIG)/enabled/*.conf) \
                        $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-vga-login.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(VGA_LOGIN_CONFIG) $@ $(ROOTFS_VGA_LOGIN)

vga-login-initramfs-test: $(VGA_LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/login-initramfs-test.py \
	    $(VGA_LOGIN_INITRAMFS) $(VGA_LOGIN_CONFIG) $(LOGIN_OVERLAY)

gpu-kernel-selection-force:

$(GPU_KMODS)/selected-kernel: gpu-kernel-selection-force scripts/kernel-module.py
	@$(PYTHON) scripts/kernel-module.py --select "$(KERNEL)" $(GPU_KMODS) $(GPU_MODULES)

$(GPU_KMODS)/load-order: scripts/kernel-module.py scripts/kernel-version.py \
                         $(GPU_KMODS)/selected-kernel $(wildcard $(KERNEL))
	@$(BUILD_STEP) $(LOGS)/kmods-gpu.log \
	    $(PYTHON) scripts/kernel-module.py "$(KERNEL)" $(GPU_KMODS) $(GPU_MODULES)

# Boot the VGA shell image with a QEMU window for the VGA text console. The extra
# console=tty0 registers the VGA terminal as the primary console; the shell unit
# itself is pinned to tty1, and the serial console keeps the kernel log. Builds on
# the kernel's vgacon; no module or graphics code is needed. QEMU_DISPLAY=none is
# accepted only for the headless test (run-test-vga-shell drives tty1 over QMP).
run-vga: $(VGA_INITRAMFS)
	@case "$(QEMU_DISPLAY)" in \
	    gtk|sdl|none) ;; \
	    *) echo "run-vga: set QEMU_DISPLAY=gtk or QEMU_DISPLAY=sdl" >&2; exit 2 ;; \
	esac
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(VGA_INITRAMFS)" \
	    QEMU_DISPLAY="$(QEMU_DISPLAY)" QEMU_QMP="$(QEMU_QMP)" APPEND_EXTRA="console=tty0" \
	    scripts/run-qemu.sh run

# VGA shell image: logger plus slopsh with an explicit tty1; no network or getty.
# The explicit tty means run-vga no longer depends on /dev/tty0's foreground VT.
vga-initramfs: $(VGA_INITRAMFS)

$(VGA_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                  $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                  $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                  $(SLOPSH_SMOKE) $(SLOPINIT_SELFTEST_AUDIT) \
                  $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                  scripts/mkcpio.py $(wildcard $(VGA_CONFIG)/available/*.conf) \
                  $(wildcard $(VGA_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-vga.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(VGA_CONFIG) $@ $(ROOTFS_VGA)

# Login on both consoles: ttyS0 keeps the serial prompt, tty1 is shown in the QEMU
# window. The kernel log goes to both because both console= devices are registered.
run-vga-login: $(VGA_LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(VGA_LOGIN_INITRAMFS)" \
	    QEMU_DISPLAY="$(QEMU_DISPLAY)" \
	    APPEND_EXTRA="console=tty0" scripts/run-qemu.sh run

# Framebuffer development image: bochs-drm from the booting kernel, a serial root
# shell and the slopgfx tool. No window is required; make run-gfx uses the normal
# display choice, and the framebuffer tests use -display none.
gfx-initramfs: $(GFX_INITRAMFS)

$(GFX_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                  $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                  $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(SLOPSH_SMOKE) \
                  $(SLOPGFX_AUDIT) $(LOGIN_VERIFY_AUDIT) $(SLOPINIT_SELFTEST_AUDIT) \
                  $(SLOPINIT_SERVICE_AUDIT) $(GPU_KMODS)/load-order \
                  scripts/make-slopinit-initramfs.sh scripts/mkcpio.py \
                  $(wildcard $(GFX_CONFIG)/available/*.conf) \
                  $(wildcard $(GFX_CONFIG)/enabled/*.conf) \
                  $(shell find $(GFX_OVERLAY) $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-gfx.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS="slopgfx login-verify" SLOPINIT_OVERLAY="$(LOGIN_OVERLAY) $(GFX_OVERLAY)" \
	    SLOPINIT_KMODS=$(GPU_KMODS) \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(GFX_CONFIG) $@ $(ROOTFS_GFX)

run-gfx: $(GFX_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(GFX_INITRAMFS)" \
	    QEMU_DISPLAY="$(QEMU_DISPLAY)" QEMU_PS2_ONLY=1 scripts/run-qemu.sh run

# Dual-console acceptance: serial login, the VGA login prompt in /dev/vcs1, a real
# login and command on tty1 through QMP send-key, a screenshot, and a clean poweroff.
run-test-vga: $(VGA_LOGIN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-vga: KERNEL is not set (make run-test-vga KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(VGA_LOGIN_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,240)" $(PYTHON) scripts/tests/vga-console-test.py \
	    "$(MAKE_COMMAND)"

# Framebuffer acceptance: bochs-drm, /dev/fb0, slopgfx info/clear and a QMP screenshot.
run-test-gfx: $(GFX_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-gfx: KERNEL is not set (make run-test-gfx KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(GFX_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,360)" $(PYTHON) scripts/tests/gfx-test.py \
	    "$(MAKE_COMMAND)"

# The make run-vga image: commands typed on tty1 through QMP answer on the serial
# port, and the shell restarts on tty1 even after the foreground VT changed (D-124).
run-test-vga-shell: $(VGA_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-vga-shell: KERNEL is not set (make run-test-vga-shell KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(VGA_INITRAMFS)" RUN_TARGET=run-vga \
	    TIMEOUT="$(call qemu_timeout,180)" $(PYTHON) scripts/tests/vga-console-test.py \
	    "$(MAKE_COMMAND)"

# ---------------------------------------------------------------------------
# Tests of the build system and of shared tools

# The other components' UBSan builds, which ubsan-trap-run checks beside sloplibc's own: every
# *-ubsan program in build/bin, and these files.
ubsan-trap-run: $(SLOPCRYPTO_TEST_UBSAN_AUDIT) $(SLOPSH_UBSAN_AUDITS) $(UBSAN_COMPONENT_AUDITS) \
                $(BUILD)/.audit-sloptls-test-ubsan $(BUILD)/.audit-sloptls-trace-ubsan \
                $(BUILD)/.audit-spam-https-test-ubsan $(SLOPNET_PARSER_TEST_AUDIT)
UBSAN_TRAP_FILES := $(SLOPNET_PARSER_TEST) $(SLOPCRYPTO_UBSAN_LIB) $(SLOPAUTH_UBSAN_LIB)

# The programs of other components that slopsh's host suites run.
slopsh-test-tools: $(SLOPBOX_AUDIT) $(BUILD)/.audit-spam

initramfs-test: $(INITRAMFS) $(LIBC_TEST_INITRAMFS) $(LIBC_TEST_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" scripts/tests/initramfs-test.sh

run-qemu-test:
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" KERNEL_DEFAULT="$(KERNEL)" \
	    scripts/tests/run-qemu-test.sh

# Check kernel-specific network packaging without booting synthetic fixtures.
kernel-module-test: $(SLOPSH_INITRAMFS) $(SLOPNET_AUDIT)
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" $(PYTHON) scripts/tests/kernel-module-test.py

# The pinned kernel, with a curl that has no network (D-283).
kernel-pin-test:
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" $(PYTHON) -B scripts/tests/kernel-pin-test.py

# Check the supported Rust versions using scratch compiler executables.
rust-version-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/rust-version-test.py

# Check the default runner network options without booting a guest.
run-network-test:
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" $(PYTHON) scripts/tests/run-network-test.py

# The console suites through their real make targets, using a fake QEMU (#101).
console-image-test: $(LOGIN_INITRAMFS) $(LOGIN_UBSAN_INITRAMFS) $(LOGIN_SURVIVOR_INITRAMFS) \
                    $(SLOPSH_INITRAMFS) $(VGA_LOGIN_INITRAMFS) $(VGA_INITRAMFS)
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" scripts/tests/console-image-test.sh

repro-check:
	@BUILD="$(BUILD)" scripts/tests/repro-test.sh

analyze: clippy
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" CLIPPY_ROOTS="$(CLIPPY_ROOTS)" \
	    scripts/analyze.sh

analyze-test:
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" \
	    scripts/tests/analyze-test.sh

mkcpio-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/mkcpio-test.py

# Every $(BIN) initramfs must depend on each binary make-slopinit-initramfs.sh packs
# (a dry run against an empty build directory; the gfx image once missed getty).
initramfs-deps-test:
	@$(PYTHON) scripts/tests/initramfs-deps-test.py "$(MAKE_COMMAND)"

# Every run-* rule's INITRAMFS/IMAGE is made by one of its prerequisites (Stage 8 #14j).
run-test-images-test:
	@$(PYTHON) scripts/tests/run-test-images-test.py "$(MAKE_COMMAND)"

# The limits of the component suites, for GCC's build and slopcc's (Stage 8 #14j, D-149).
component-limits-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/component-limits-test.py "$(MAKE_COMMAND)"

# Whitespace-only build/archive selectors of the component suites must fail (#392).
component-selectors-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/component-selectors-test.py

# run-tests runs the slopcc build's QEMU suites after the default build's (Stage 8 #14j).
run-tests-order-test:
	@$(PYTHON) scripts/tests/run-tests-order-test.py "$(MAKE_COMMAND)"

# make refuses a checkout whose path the shell would split or expand, before it deletes anything.
checkout-path-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/checkout-path-test.py "$(MAKE_COMMAND)"

# Every C and assembly object's dependency file must be read, or a header change
# leaves the object stale (make's own database and a dry run; builds nothing).
object-deps-test:
	@$(PYTHON) scripts/tests/object-deps-test.py "$(MAKE_COMMAND)"

# The guard that keeps "refused without privilege" cases off a privileged host (#84).
hostcaps-test:
	@$(PYTHON) scripts/tests/hostcaps-test.py

# Decision records: unique numbers and an index that matches the headings (D-122).
decisions-check:
	@$(PYTHON) scripts/check-decisions.py docs

attribution-test:
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/attribution-test.py

docs-only-test:
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/docs-only-test.py

# The workflows of components in their own repositories, against this repository's CI.
component-ci-test:
	@$(PYTHON) -B scripts/tests/component-ci-test.py

check-parts-test:
	@$(PYTHON) -B scripts/tests/check-parts-test.py "$(MAKE_COMMAND)"

# Every package in a committed image lock has a record of what it was made from (D-259). What
# the packages contain is checked by the same program without the option, from the network.
released-records-check:
	@$(PYTHON) -B scripts/released_inputs.py --records-only

released-inputs-test:
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/released-inputs-test.py

decisions-check-test:
	@$(PYTHON) scripts/tests/decisions-check-test.py

stage6-journal-test:
	@$(PYTHON) -B scripts/tests/stage6-journal-test.py

# The programs of three repositories on this host: slopinit's side of the journal in logfwd-test,
# sloplogd and sloplog (D-273).
journal-chain-test: $(LOGFWD_TEST_AUDIT) $(SLOPLOGD_AUDIT) $(SLOPLOG_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/journal-chain-test.py

journal-chain-test-ubsan: $(LOGFWD_TEST_AUDIT) $(SLOPLOGD_UBSAN_AUDIT) $(SLOPLOG_AUDIT)
	@BUILD="$(BUILD)" SLOPLOG_LOGD="$(SLOPLOGD_UBSAN)" $(PYTHON) scripts/tests/journal-chain-test.py

elf-audit-test: all toolchain-check
	@BUILD="$(BUILD)" CC="$(CC)" PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" \
	    RUST_SYSROOT="$(RUST_SYSROOT)" PROBE_RUSTFLAGS="$(RUSTFLAGS) $(RUSTLINK)" \
	    scripts/tests/elf-audit-test.sh

check-env:
	@CC="$(CC)" PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" CLIPPY="$(CLIPPY)" LD="$(LD)" \
	    RUST_VERSION="$(RUST_VERSION)" RUST_TARGET="$(RUST_TARGET)" scripts/check-env.sh

# Some tests leave directories that rm may not empty (#513). The - is for those of another user,
# into which find may not go: rm then still deletes the rest. BUILD is an absolute path here without
# a slash at its end, which would make find and rm follow a symbolic link. realpath gives that path
# only if there is no link in it, and no mode behind one changes.
clean:
	-$(if $(filter $(BUILD),$(realpath $(BUILD))),find $(BUILD) -type d \
	    ! -perm -u=rwx -exec chmod u+rwx {} \;)
	rm -rf $(BUILD)
	find scripts -type d -name __pycache__ -prune -exec rm -rf {} +

# Header dependencies generated by -MMD. make object-deps-test fails for a C or assembly
# object whose .d file is not read here or in a rules.mk.
-include $(PROBE_OBJS:.o=.d) $(STAGE6_DISK_TEST_OBJ:.o=.d)
