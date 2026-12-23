# Slopinux build system. See docs/ARCHITECTURE.md §8.
#
# This file holds what belongs to no single component: the tools and flags, the shared
# macros, the whole-image rules and the tests of the build itself. Each component keeps
# its variables in <component>/vars.mk and its rules in <component>/rules.mk. Make expands
# a rule's prerequisites when it reads the rule, so every vars.mk is read before the first
# rules.mk; the order within COMPONENTS matters only to variables defined with := from
# those of another component.

CURDIR := $(abspath .)

ifeq ($(origin CC),default)
CC := gcc
endif
AR      ?= ar
PYTHON  ?= python3
RUSTC   ?= rustc
CLIPPY  ?= clippy-driver
LD      ?= ld
BUILD_STEP := $(CURDIR)/scripts/build-step.sh

# The build tree must stay inside the repository's build/ directory. This rejects an
# empty BUILD (which would turn paths like $(BUILD)/bin into /bin) and anything outside.
BUILD   ?= $(CURDIR)/build
BUILD_ABS := $(abspath $(BUILD))
ifeq ($(filter $(CURDIR)/build $(CURDIR)/build/%,$(BUILD_ABS)),)
$(error BUILD must be $(CURDIR)/build or a subdirectory, got '$(BUILD)')
endif
BUILD   := $(BUILD_ABS)
OBJ     := $(BUILD)/obj
BIN     := $(BUILD)/bin
LIBDIR  := $(BUILD)/lib
LOGS    := $(BUILD)/logs
REPORTS := $(BUILD)/reports
ROOTFS  := $(BUILD)/rootfs

# Fixed timestamp for initramfs members (ARCHITECTURE.md §8).
SOURCE_DATE_EPOCH ?= 0

# Keep Python from writing __pycache__ into the source tree.
export PYTHONDONTWRITEBYTECODE := 1

# Production flags, ARCHITECTURE.md §4. Verified against this host in DECISIONS.md D-009.
CFLAGS  := -std=c17 -O2 -ffreestanding -fno-builtin -nostdinc \
           -Isloplibc/include -Isloplibc/arch/x86_64 -Islopinit -Isloplog \
           -fno-stack-protector -fno-pie -fno-asynchronous-unwind-tables \
           -U_FORTIFY_SOURCE -Wall -Wextra -Werror -MMD -MP \
           -ffile-prefix-map=$(CURDIR)=.
LDFLAGS := -static -no-pie -nostdlib -nostartfiles -nodefaultlibs

# Undefined-behaviour checks that trap (ud2) instead of calling a sanitizer runtime
# (Stage 2 criterion 5a, D-017). Used only for test binaries, never for runtime images.
UBSAN_FLAGS := -fsanitize=undefined,float-cast-overflow -fsanitize-trap=all

# Base Rust (D-065). make calls rustc directly: no Cargo, no crates. The target is the
# toolchain's ordinary x86_64 Linux target used freestanding: every crate is
# #![no_std], only the prebuilt core, alloc and compiler_builtins are linked, and GNU ld
# is called directly so that no compiler driver adds CRT objects or libraries.
# Overflow checks stay on in every build: an overflow is a bug and ends the process.
# check-env requires this stable release or newer (RUST_VERSION, D-099).
RUST_VERSION := 1.96.0
RUST_TARGET  := x86_64-unknown-linux-gnu
RUST_SYSROOT := $(shell $(RUSTC) --print sysroot 2>/dev/null)
# Panic locations inside the toolchain's library sources name files under the sysroot
# (the rust-src component); they are remapped so that no host path is baked in.
RUSTFLAGS := --edition 2021 --target $(RUST_TARGET) \
             -C opt-level=2 -C panic=abort -C relocation-model=static \
             -C codegen-units=1 -C overflow-checks=on -C debuginfo=0 \
             -C force-unwind-tables=no --remap-path-prefix=$(CURDIR)=. \
             --remap-path-prefix=$(RUST_SYSROOT)=/rust-sysroot -D warnings
# Clippy: warnings are errors, and every unsafe block needs a SAFETY comment.
CLIPPYFLAGS := $(RUSTFLAGS) -D clippy::undocumented_unsafe_blocks
# --undefined: the prebuilt core and alloc refer to a personality routine that the
# sloplibc crate defines (sloplibc/rust/rt.rs); they come after it on the link line.
# --strip-debug drops the debug sections the prebuilt libraries carry.
RUSTLINK  := -C linker=$(LD) -C linker-flavor=ld -C link-arg=-static \
             -C link-arg=-nostdlib -C link-arg=--undefined=rust_eh_personality \
             -C link-arg=--strip-debug
# The only inputs a binary may take from outside build/ are the toolchain's core,
# alloc and compiler_builtins (D-003, D-065); the audit is told where they are.
RUST_AUDIT := $(PYTHON) scripts/elf-audit.py --rust-sysroot "$(RUST_SYSROOT)"

# D-010: the build host's kernel image, overridable with KERNEL=... The default is the
# stable name Arch's mkinitcpio keeps current across linux-zen upgrades; every QEMU
# report records the version that actually booted.
KERNEL  ?= /boot/vmlinuz-linux-zen
# D-081: QEMU deadlines are 4x the slowest measured TCG duration of what they bound
# (the slowest supported host governs: the arm64 Mac of D-070, GitHub's x86_64 CI
# runners), rounded up to 30 s, at least 60 s (docs/TESTING.md has the measurements
# and how a multi-boot total maps to one boot). 60 s is the value for
# the short single-boot suites; a longer suite passes its own value through
# qemu_timeout. TIMEOUT=N on the command line or in the environment overrides every
# suite. The accelerator (KVM when usable, else TCG; QEMU_ACCEL forces it) is chosen
# by scripts/qemu-accel.sh.
TIMEOUT ?= 60
qemu_timeout = $(if $(filter file,$(origin TIMEOUT)),$(1),$(TIMEOUT))

# The dependency files rustc writes.
RUST_DEPS := $(BUILD)/deps

# The default goal is all, whichever rule is read first.
.DEFAULT_GOAL := all

COMPONENTS := sloplibc slopcrypto slopuser slophello slopfetch slopinit sloplog slopbox \
              slopgfx slopnet slopsh sloptls spam slopcc stage10 rust-port
# Every file the build rules are read from; the slopcc builds depend on it.
BUILD_FILES := Makefile $(COMPONENTS:%=%/vars.mk) $(COMPONENTS:%=%/rules.mk)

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
STAGE6_JOURNAL_RECORD := $(BIN)/stage6-journal-record
STAGE6_JOURNAL_RECORD_OBJ := $(OBJ)/tests/stage6/journal-record.o
STAGE6_JOURNAL_RECORD_AUDIT := $(BUILD)/.audit-stage6-journal-record
STAGE6_CRASH_WRITER := $(BIN)/stage6-crash-writer
STAGE6_CRASH_WRITER_OBJ := $(OBJ)/tests/stage6/crash-writer.o
STAGE6_CRASH_WRITER_AUDIT := $(BUILD)/.audit-stage6-crash-writer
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

include $(COMPONENTS:%=%/vars.mk)

# Stage 6 criterion 8: UBSan trap builds of the remaining runtime components. Each
# component object is compiled with UBSAN_FLAGS and linked against the UBSan sloplibc and
# the original _start. The production binaries are exercised by the host suites where
# their success path works unprivileged, and by the UBSan QEMU images where it
# needs root. The test builds are instrumented too so the full passwd/slopuser code runs
# on the host.
UBSAN_COMPONENT_AUDITS := $(SLOPINIT_UBSAN_AUDIT) $(SLOPCTL_UBSAN_AUDIT) \
                          $(SLOPLOGD_UBSAN_AUDIT) $(SLOPBOX_UBSAN_AUDIT) \
                          $(SLOPUSER_UBSAN_AUDIT) $(SLOPUSER_TEST_UBSAN_AUDIT) \
                          $(LOGIN_UBSAN_AUDIT) $(LOGIN_VERIFY_UBSAN_AUDIT) $(PASSWD_UBSAN_AUDIT) \
                          $(PASSWD_TEST_UBSAN_AUDIT) $(SLOPGFX_UBSAN_AUDIT) \
                          $(SLOPGFX_TEST_UBSAN_AUDIT)

.PHONY: all check check-env toolchain-check analyze analyze-test mkcpio-test \
    initramfs-deps-test object-deps-test run-test-images-test run-tests-order-test \
    component-limits-test component-selectors-test hostcaps-test decisions-check \
    decisions-check-test ubsan-components initramfs-test repro-check run run-slopsh \
    console-image-test run-tests run-test-stage6-system-ubsan run-qemu-test stage6-disk-test \
    stage6-disk-image run-test-stage6-disk stage6-journal-record stage6-crash-writer \
    run-test-stage6-crash stage6-root-image stage6-root-image-ubsan run-test-stage6-system \
    run-test-userdb-recovery clean elf-audit-test clippy-toolchain-probe-rust clippy \
    kernel-module-test rust-version-test run-network-test attribution-test stage6-journal-test \
    check-slopcc-opt check-rest check-parts-test docs-only-test stage6-packages-test

ALL_TARGETS += $(STAGE6_DISK_TEST_AUDIT) $(UBSAN_COMPONENT_AUDITS)
CHECK_TARGETS += stage6-journal-test check-env rust-version-test kernel-module-test all \
    toolchain-check ubsan-components analyze analyze-test mkcpio-test initramfs-deps-test \
    object-deps-test run-test-images-test run-tests-order-test component-limits-test \
    component-selectors-test hostcaps-test initramfs-test run-qemu-test run-network-test \
    console-image-test repro-check elf-audit-test decisions-check decisions-check-test \
    attribution-test check-parts-test docs-only-test stage6-packages-test
QEMU_SUITES += run-test-stage6-disk run-test-stage6-system run-test-stage6-crash \
    run-test-userdb-recovery run-test-stage6-system-ubsan

# ---------------------------------------------------------------------------
# Rust (Stage 8 #1, D-065). The sloplibc crate is the Rust interface to the C library;
# every Rust program links it, sloplibc's start.o and libsloplibc.a, and writes a linker
# map that the audit reads. `make clippy` checks every Rust crate.

# $(1): binary name, $(2): crate root, $(3): further rlibs it links (each also given
# to rustc with --extern NAME=PATH, NAME taken from the file name libNAME.rlib).
# $(4): additional C archives, linked before sloplibc (for example slopcrypto).
# $(5), $(6): sloplibc's start object and archive (default: the normal build; a UBSan
# test variant passes the UBSan-trap ones, which ubsan-trap-test.sh requires).
# $(7): the Rust crate name (default: $(1) with '-' as '_'). A variant built from the
# same crate root keeps that crate's name: the name is part of every mangled symbol,
# and one containing "ubsan" reads as a sanitizer runtime to ubsan-trap-test.sh.
define RUST_PROGRAM
$(BIN)/$(1): $(2) $(SLOPLIBC_RLIB) $(or $(5),$(SLOPLIBC_START)) $(or $(6),$(SLOPLIBC_LIB)) $(3) $(4)
	@mkdir -p $$(dir $$@) $(RUST_DEPS) $(OBJ)/rust/$(1)
	@$$(BUILD_STEP) $$(LOGS)/rustc-$(1).log \
	    $$(RUSTC) $$(RUSTFLAGS) $$(RUSTLINK) --crate-type bin \
	    --crate-name $(or $(7),$(subst -,_,$(1))) -L dependency=$(LIBDIR) --extern sloplibc=$(SLOPLIBC_RLIB) \
	    $(foreach lib,$(3),--extern $(patsubst lib%.rlib,%,$(notdir $(lib)))=$(lib)) \
	    --out-dir $(OBJ)/rust/$(1) \
	    -C link-arg=$(or $(5),$(SLOPLIBC_START)) $(foreach lib,$(4),-C link-arg=$(lib)) -C link-arg=$(or $(6),$(SLOPLIBC_LIB)) \
	    -C link-arg=-Map=$$@.map \
	    --emit=link=$$@,dep-info=$(RUST_DEPS)/$(1).d $(2)

$(BUILD)/.audit-$(1): $(BIN)/$(1) scripts/elf-audit.py
	@$$(BUILD_STEP) $$(LOGS)/audit-$(1).log \
	    $$(RUST_AUDIT) --map $(BIN)/$(1).map $(BIN)/$(1)
	@touch $$@
	@echo "$(1): audited"

.PHONY: clippy-$(1)
clippy-$(1): $(SLOPLIBC_RLIB) $(3)
	@mkdir -p $(BUILD)/test/clippy/$(1)
	@$$(BUILD_STEP) $$(LOGS)/clippy-$(1).log \
	    $$(CLIPPY) $$(CLIPPYFLAGS) --crate-type bin \
	    --crate-name $(or $(7),$(subst -,_,$(1))) -L dependency=$(LIBDIR) --extern sloplibc=$(SLOPLIBC_RLIB) \
	    $(foreach lib,$(3),--extern $(patsubst lib%.rlib,%,$(notdir $(lib)))=$(lib)) \
	    --out-dir $(BUILD)/test/clippy/$(1) --emit=metadata $(2)
CLIPPY_TARGETS += clippy-$(1)
CLIPPY_ROOTS += $(2)
-include $(RUST_DEPS)/$(1).d
endef

include $(COMPONENTS:%=%/rules.mk)

# ---------------------------------------------------------------------------
# The main targets

all: $(ALL_TARGETS)

# Every suite may run beside the others (make -j4 check, D-189), except those after the
# first .WAIT, which depend on timing and need a quiet machine: the slopsh suites give
# job control fixed 0.2 s pauses, and the HTTP suites bound wall-clock times tightly (for
# example 1.4 to 2.0 s). Add new suites before the first .WAIT.
CHECK_LAST := .WAIT slopsh-test slopsh-test-ubsan .WAIT spam-http-run .WAIT spam-https-run
check: $(CHECK_TARGETS) $(CHECK_LAST)
	@echo "check: PASS"

# The same suites in two halves of about the same work, which CI runs as separate jobs
# (D-236): slopcc's suites that run without and with -O1, and everything else.
CHECK_SLOPCC_OPT := slopcc-opt-suites $(SLOPCC_OPT_SUITES)
check-slopcc-opt: $(CHECK_SLOPCC_OPT)
	@echo "check-slopcc-opt: PASS"

check-rest: $(filter-out $(CHECK_SLOPCC_OPT),$(CHECK_TARGETS)) $(CHECK_LAST)
	@echo "check-rest: PASS"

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

$(UBSAN_COMPONENT_AUDITS): $(BUILD)/.audit-%-ubsan: $(BIN)/%-ubsan scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*-ubsan.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	$(no_test_hooks)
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

$(STAGE6_JOURNAL_RECORD): $(STAGE6_JOURNAL_RECORD_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-stage6-journal-record.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(STAGE6_JOURNAL_RECORD_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(STAGE6_JOURNAL_RECORD_AUDIT): $(STAGE6_JOURNAL_RECORD)
	@$(BUILD_STEP) $(LOGS)/audit-stage6-journal-record.log \
	    $(PYTHON) scripts/elf-audit.py --map $(STAGE6_JOURNAL_RECORD).map \
	    $(STAGE6_JOURNAL_RECORD)
	@touch $@
	@echo "stage6-journal-record: audited"

stage6-journal-record: $(STAGE6_JOURNAL_RECORD_AUDIT)

# Test-only writer for the unclean power-off suite (D-080).
$(STAGE6_CRASH_WRITER): $(STAGE6_CRASH_WRITER_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-stage6-crash-writer.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(STAGE6_CRASH_WRITER_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(STAGE6_CRASH_WRITER_AUDIT): $(STAGE6_CRASH_WRITER)
	@$(BUILD_STEP) $(LOGS)/audit-stage6-crash-writer.log \
	    $(PYTHON) scripts/elf-audit.py --map $(STAGE6_CRASH_WRITER).map \
	    $(STAGE6_CRASH_WRITER)
	@touch $@
	@echo "stage6-crash-writer: audited"

stage6-crash-writer: $(STAGE6_CRASH_WRITER_AUDIT)

stage6-root-image: $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                   $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                   $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(SLOPUSER_AUDIT) \
                   $(STAGE6_JOURNAL_RECORD_AUDIT) $(STAGE6_CRASH_WRITER_AUDIT) \
                   scripts/make-stage6-root-image.sh \
                   scripts/make-disk-image.sh \
                   $(wildcard $(STAGE6_CONFIG)/available/*.conf) \
                   $(wildcard $(STAGE6_CONFIG)/enabled/*.conf) \
                   $(shell find $(STAGE6_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-stage6-root-image.sh $(BIN) $(STAGE6_CONFIG) \
	    $(STAGE6_OVERLAY) $(STAGE6_ROOT_IMAGE) $(STAGE6_ROOT_TREE)

# The same image from the same programs, packed, published, installed and taken from the
# installed profile (D-237): byte for byte the normal one.
stage6-packages-test: stage6-root-image $(BUILD)/.audit-spam $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" IMAGE="$(STAGE6_ROOT_IMAGE)" CONFIG="$(STAGE6_CONFIG)" \
	    OVERLAY="$(STAGE6_OVERLAY)" $(PYTHON) scripts/tests/stage6-packages-test.py

$(UBSAN_BIN_STAMP): $(UBSAN_COMPONENT_AUDITS) $(SLOPSH_UBSAN_AUDITS) \
                    $(SLOPLOG_AUDIT) $(GETTY_AUDIT) $(SLOPINIT_SELFTEST_AUDIT) \
                    $(SLOPINIT_SERVICE_AUDIT) $(STAGE6_JOURNAL_RECORD_AUDIT) \
                    $(STAGE6_CRASH_WRITER_AUDIT)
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
	@ln -s $(STAGE6_JOURNAL_RECORD) $(UBSAN_BIN)/stage6-journal-record
	@ln -s $(STAGE6_CRASH_WRITER) $(UBSAN_BIN)/stage6-crash-writer
	@touch $@

stage6-root-image-ubsan: $(UBSAN_BIN_STAMP) scripts/make-stage6-root-image.sh \
                         scripts/make-disk-image.sh \
                         $(wildcard $(STAGE6_CONFIG)/available/*.conf) \
                         $(wildcard $(STAGE6_CONFIG)/enabled/*.conf) \
                         $(shell find $(STAGE6_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-stage6-root-image.sh $(UBSAN_BIN) $(STAGE6_CONFIG) \
	    $(STAGE6_OVERLAY) $(STAGE6_ROOT_IMAGE_UBSAN) $(STAGE6_ROOT_TREE_UBSAN)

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
# Interactive boot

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
# Tests of the build system and of shared tools

initramfs-test: $(INITRAMFS) $(LIBC_TEST_INITRAMFS) $(LIBC_TEST_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" scripts/tests/initramfs-test.sh

run-qemu-test:
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" KERNEL_DEFAULT="$(KERNEL)" \
	    scripts/tests/run-qemu-test.sh

# Check kernel-specific network packaging without booting synthetic fixtures.
kernel-module-test: $(SLOPSH_INITRAMFS) $(SLOPNET_AUDIT)
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" $(PYTHON) scripts/tests/kernel-module-test.py

# Check the supported Rust versions using scratch compiler executables.
rust-version-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/rust-version-test.py

# Check the default runner network options without booting a guest.
run-network-test:
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" $(PYTHON) scripts/tests/run-network-test.py

# The console suites through their real make targets, using a fake QEMU (#101).
console-image-test: $(LOGIN_INITRAMFS) $(LOGIN_UBSAN_INITRAMFS) $(LOGIN_SURVIVOR_INITRAMFS) \
                    $(SLOPSH_INITRAMFS) $(VGA_LOGIN_INITRAMFS) $(VGA_INITRAMFS)
	@BUILD="$(BUILD)" MAKE="$(MAKE)" scripts/tests/console-image-test.sh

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
	@$(PYTHON) scripts/tests/initramfs-deps-test.py "$(MAKE)"

# Every run-* rule's INITRAMFS/IMAGE is made by one of its prerequisites (Stage 8 #14j).
run-test-images-test:
	@$(PYTHON) scripts/tests/run-test-images-test.py "$(MAKE)"

# The limits of the component suites, for GCC's build and slopcc's (Stage 8 #14j, D-149).
component-limits-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/component-limits-test.py "$(MAKE)"

# Whitespace-only build/archive selectors of the component suites must fail (#392).
component-selectors-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/component-selectors-test.py

# run-tests runs the slopcc build's QEMU suites after the default build's (Stage 8 #14j).
run-tests-order-test:
	@$(PYTHON) scripts/tests/run-tests-order-test.py "$(MAKE)"

# Every C and assembly object's dependency file must be read, or a header change
# leaves the object stale (make's own database and a dry run; builds nothing).
object-deps-test:
	@$(PYTHON) scripts/tests/object-deps-test.py "$(MAKE)"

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

check-parts-test:
	@$(PYTHON) -B scripts/tests/check-parts-test.py "$(MAKE)"

decisions-check-test:
	@$(PYTHON) scripts/tests/decisions-check-test.py

stage6-journal-test:
	@$(PYTHON) -B scripts/tests/stage6-journal-test.py

elf-audit-test: all toolchain-check
	@BUILD="$(BUILD)" CC="$(CC)" PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" \
	    RUST_SYSROOT="$(RUST_SYSROOT)" PROBE_RUSTFLAGS="$(RUSTFLAGS) $(RUSTLINK)" \
	    scripts/tests/elf-audit-test.sh

check-env:
	@CC="$(CC)" PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" CLIPPY="$(CLIPPY)" LD="$(LD)" \
	    RUST_VERSION="$(RUST_VERSION)" RUST_TARGET="$(RUST_TARGET)" scripts/check-env.sh

clean:
	rm -rf $(BUILD)
	find scripts -type d -name __pycache__ -prune -exec rm -rf {} +

# Header dependencies generated by -MMD. make object-deps-test fails for a C or assembly
# object whose .d file is not read here or in a rules.mk.
-include $(PROBE_OBJS:.o=.d) $(STAGE6_DISK_TEST_OBJ:.o=.d) $(STAGE6_JOURNAL_RECORD_OBJ:.o=.d) \
    $(STAGE6_CRASH_WRITER_OBJ:.o=.d)
