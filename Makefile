# Slopinux build system. See docs/ARCHITECTURE.md §8.
#
# Every component is Rust (D-045). make calls rustc directly: one invocation for the
# sloplibc runtime library, one per program. There is no Cargo and no crates.io.

CURDIR := $(abspath .)

RUSTC   ?= rustc
CLIPPY  ?= clippy-driver
LD      ?= ld
PYTHON  ?= python3
ifeq ($(origin CC),default)
CC := gcc
endif
BUILD_STEP := $(CURDIR)/scripts/build-step.sh

# The build tree must stay inside the repository's build/ directory. This rejects an
# empty BUILD (which would turn paths like $(BUILD)/bin into /bin) and anything outside.
BUILD   ?= $(CURDIR)/build
BUILD_ABS := $(abspath $(BUILD))
ifeq ($(filter $(CURDIR)/build $(CURDIR)/build/%,$(BUILD_ABS)),)
$(error BUILD must be $(CURDIR)/build or a subdirectory, got '$(BUILD)')
endif
BUILD   := $(BUILD_ABS)
DEPS    := $(BUILD)/deps
# rustc's intermediate objects; without --out-dir it would write them to the
# current directory, which is the source tree.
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

# Production flags, ARCHITECTURE.md §4, verified against the toolchain in D-045.
#
# The target is the toolchain's ordinary x86_64 Linux target, used freestanding: every
# crate is #![no_std], nothing links the standard library or a C library, and the
# linker is called directly (no compiler driver that could add CRT objects). Overflow
# checks stay on in production builds: an overflow is a bug and ends the process.
RUST_TARGET := x86_64-unknown-linux-gnu
RUSTFLAGS := --edition 2021 --target $(RUST_TARGET) \
             -C opt-level=2 -C panic=abort -C relocation-model=static \
             -C codegen-units=1 -C overflow-checks=on -C debuginfo=0 \
             -C force-unwind-tables=no \
             --remap-path-prefix=$(CURDIR)=. \
             --check-cfg 'cfg(slop_malloc_debug)' \
             --check-cfg 'cfg(slop_fault_injection)' \
             -D warnings
# --undefined: the toolchain's prebuilt alloc and core refer to a personality routine
# that sloplibc defines (rt.rs). They come after sloplibc on the linker's command
# line, so the linker has to be told to take that definition when it reads sloplibc.
RUSTLINK  := -C linker=$(LD) -C linker-flavor=ld \
             -C link-arg=-static -C link-arg=-nostdlib \
             -C link-arg=--undefined=rust_eh_personality

# The only inputs a Slopinux binary may take from outside build/ are the toolchain's
# core, alloc and compiler_builtins libraries (D-003, D-045). The audit is told where
# the toolchain keeps them; anything else in that directory is still rejected.
RUST_SYSROOT := $(shell $(RUSTC) --print sysroot 2>/dev/null)
AUDIT := $(PYTHON) scripts/elf-audit.py --rust-sysroot "$(RUST_SYSROOT)"

# D-010: the build host's kernel image, overridable with KERNEL=... The default is the
# stable name Arch's mkinitcpio keeps current across linux-zen upgrades; every QEMU
# report records the version that actually booted.
KERNEL  ?= /boot/vmlinuz-linux-zen
TIMEOUT ?= 60

# sloplibc is built twice: the production library, and one with the allocator's debug
# mode (canaries, poisoning; D-013) that only test binaries link.
SLOPLIBC_RLIB       := $(LIBDIR)/libsloplibc.rlib
SLOPLIBC_DEBUG_RLIB := $(LIBDIR)/debug/libsloplibc.rlib

INITRAMFS            := $(BUILD)/slopinux-initramfs.cpio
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
SLOPSH_INITRAMFS     := $(BUILD)/slopsh-initramfs.cpio
ROOTFS_SLOPSH        := $(BUILD)/rootfs-slopsh
SLOPSH_CONFIG        := config/slop/services-shell
SLOPSH_SMOKE         := tests/slopsh/smoke.sl tests/slopsh/posix.sl
LIBC_TEST_INITRAMFS  := $(BUILD)/sloplibc-test-initramfs.cpio
ROOTFS_TEST          := $(BUILD)/rootfs-libc-test

.PHONY: all check check-env toolchain-check slophello-test \
        libc-test-run malloc-debug-run panic-probe-run analyze analyze-test mkcpio-test \
        slopbox-test slopsh-test slopsh-fuzz slopsh-bench logfwd-test-run \
        slopinit-initramfs slopinit-initramfs-test slopinit-reboot-initramfs \
        slopinit-sigterm-initramfs slopinit-sigint-initramfs \
        slopinit-nolog-initramfs slopsh-initramfs \
        slopinit-test-run sloplog-test \
        initramfs initramfs-test libc-test-initramfs \
        repro-check run run-slophello run-slopsh run-test run-test-libc \
        run-test-slopinit run-test-slopinit-reboot run-test-slopinit-sigterm \
        run-test-slopinit-sigint run-test-slopinit-nolog run-test-slopsh run-tests \
        run-qemu-test math-consts-check clean

all: slophello slopinit slopctl sloplogd sloplog slopbox slopsh

# ---------------------------------------------------------------------------
# sloplibc

# $(1): output rlib (its file name must be libsloplibc.rlib: rustc derives it from the
# crate name, and names it in the dependency file), $(2): log name, $(3): extra flags
define SLOPLIBC_RULE
$(1): sloplibc/src/lib.rs
	@mkdir -p $$(dir $$@) $(DEPS)
	@$$(BUILD_STEP) $$(LOGS)/rustc-$(2).log \
	    $$(RUSTC) $$(RUSTFLAGS) $(3) --crate-type rlib --crate-name sloplibc \
	    --out-dir $$(dir $$@) \
	    --emit=link,dep-info=$(DEPS)/$(2).d sloplibc/src/lib.rs
-include $(DEPS)/$(2).d

.PHONY: clippy-$(2)
clippy-$(2):
	@mkdir -p $(BUILD)/test/clippy/$(2)
	@$$(BUILD_STEP) $$(LOGS)/clippy-$(2).log \
	    $$(CLIPPY) $$(RUSTFLAGS) $(3) --crate-type rlib --crate-name sloplibc \
	    --out-dir $(BUILD)/test/clippy/$(2) --emit=metadata sloplibc/src/lib.rs
	@echo "clippy-$(2): clean"
CLIPPY_TARGETS += clippy-$(2)
CLIPPY_ROOTS += clippy-$(2):sloplibc/src/lib.rs
endef

$(eval $(call SLOPLIBC_RULE,$(SLOPLIBC_RLIB),sloplibc,))
$(eval $(call SLOPLIBC_RULE,$(SLOPLIBC_DEBUG_RLIB),sloplibc-debug,--cfg slop_malloc_debug))

# ---------------------------------------------------------------------------
# Programs. Each is one rustc invocation that links against a sloplibc library and
# writes a linker map; the ELF audit then has to pass before the name counts as built.
# `make clippy-NAME` runs Clippy on one crate (warnings are errors).

# $(1): binary name, $(2): crate root, $(3): sloplibc library, $(4): extra rustc flags
define RUST_BIN
$(BIN)/$(1): $(2) $(3)
	@mkdir -p $$(dir $$@) $(DEPS) $(OBJ)/$(1)
	@$$(BUILD_STEP) $$(LOGS)/rustc-$(1).log \
	    $$(RUSTC) $$(RUSTFLAGS) $$(RUSTLINK) $(4) --crate-type bin \
	    --crate-name $(subst -,_,$(1)) --extern sloplibc=$(3) \
	    --out-dir $(OBJ)/$(1) \
	    -C link-arg=-Map=$$@.map --emit=link=$$@,dep-info=$(DEPS)/$(1).d $(2)

$(BUILD)/.audit-$(1): $(BIN)/$(1) scripts/elf-audit.py
	@$$(BUILD_STEP) $$(LOGS)/audit-$(1).log $$(AUDIT) --map $(BIN)/$(1).map $(BIN)/$(1)
	@touch $$@
	@echo "$(1): audited"

.PHONY: $(1) clippy-$(1)
$(1): $(BUILD)/.audit-$(1)
-include $(DEPS)/$(1).d

clippy-$(1): $(3)
	@mkdir -p $(BUILD)/test/clippy/$(1)
	@$$(BUILD_STEP) $$(LOGS)/clippy-$(1).log \
	    $$(CLIPPY) $$(RUSTFLAGS) $(4) --crate-type bin \
	    --crate-name $(subst -,_,$(1)) --extern sloplibc=$(3) \
	    --out-dir $(BUILD)/test/clippy/$(1) --emit=metadata $(2)
	@echo "clippy-$(1): clean"
CLIPPY_TARGETS += clippy-$(1)
CLIPPY_ROOTS += clippy-$(1):$(2)
endef

# Runtime programs (these are what an image contains).
$(eval $(call RUST_BIN,slophello,slophello/src/main.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,slopinit,slopinit/src/main.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,slopctl,slopinit/src/bin/slopctl.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,sloplogd,sloplog/src/bin/sloplogd.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,sloplog,sloplog/src/bin/sloplog.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,slopbox,slopbox/src/main.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,slopsh,slopsh/src/main.rs,$(SLOPLIBC_RLIB),))

# Test programs. They are audited like runtime programs but never enter a release image.
$(eval $(call RUST_BIN,libc-test,tests/sloplibc/libc-test/main.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,libc-test-debug,tests/sloplibc/libc-test/main.rs,$(SLOPLIBC_DEBUG_RLIB),--cfg slop_malloc_debug))
$(eval $(call RUST_BIN,malloc-debug,tests/sloplibc/malloc-debug.rs,$(SLOPLIBC_DEBUG_RLIB),--cfg slop_malloc_debug))
$(eval $(call RUST_BIN,panic-probe,tests/sloplibc/panic-probe.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,slopinit-test,tests/slopinit/service-test.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,logfwd-test,tests/slopinit/logfwd-test.rs,$(SLOPLIBC_RLIB),--cfg slop_fault_injection))
$(eval $(call RUST_BIN,slopinit-selftest,tests/slopinit/selftest.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,slopinit-test-service,tests/slopinit/test-service.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,slopbox-guard-test,tests/slopbox/guard-test.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,slopbox-ps-race-test,tests/slopbox/ps-race-test.rs,$(SLOPLIBC_RLIB),))
# Slopsh itself, built with its fault-injection hooks compiled in (close and dup
# failures chosen through the environment). Never in an image.
$(eval $(call RUST_BIN,slopsh-fault-test,slopsh/src/main.rs,$(SLOPLIBC_RLIB),--cfg slop_fault_injection))

# ---------------------------------------------------------------------------
# Toolchain probe (kept as a regression check for the flags, D-009/D-045): a program
# with its own entry point that uses nothing but core, built with the production flags.

PROBE := $(BIN)/toolchain-probe
# The probe has configuration names of its own, for variants that only the audit
# self-test builds (see tests/toolchain/probe.rs).
PROBE_FLAGS := $(RUSTFLAGS) $(RUSTLINK) --crate-type bin --crate-name toolchain_probe \
               --check-cfg 'cfg(probe_without_helpers,probe_local_helper,probe_long_section)'

$(PROBE): tests/toolchain/probe.rs
	@mkdir -p $(dir $@) $(DEPS) $(OBJ)/toolchain-probe
	@$(BUILD_STEP) $(LOGS)/rustc-toolchain-probe.log \
	    $(RUSTC) $(PROBE_FLAGS) --out-dir $(OBJ)/toolchain-probe \
	    -C link-arg=-Map=$@.map --emit=link=$@,dep-info=$(DEPS)/toolchain-probe.d $<

.PHONY: toolchain-probe
toolchain-probe: $(PROBE)

toolchain-check: $(PROBE)
	@$(BUILD_STEP) $(LOGS)/audit-$(notdir $(PROBE)).log $(AUDIT) --map $(PROBE).map $(PROBE)
	@$(BUILD_STEP) $(LOGS)/run-$(notdir $(PROBE)).log $(PROBE)
	@echo "toolchain-check: PASS (clean, audited, runs on host)"

-include $(DEPS)/toolchain-probe.d

.PHONY: clippy-toolchain-probe
clippy-toolchain-probe:
	@mkdir -p $(BUILD)/test/clippy/toolchain-probe
	@$(BUILD_STEP) $(LOGS)/clippy-toolchain-probe.log \
	    $(CLIPPY) $(PROBE_FLAGS) --out-dir $(BUILD)/test/clippy/toolchain-probe \
	    --emit=metadata tests/toolchain/probe.rs
	@echo "clippy-toolchain-probe: clean"
CLIPPY_TARGETS += clippy-toolchain-probe
CLIPPY_ROOTS += clippy-toolchain-probe:tests/toolchain/probe.rs

# ---------------------------------------------------------------------------
# initramfs and QEMU

SLOPINIT_IMAGE_BINS := $(BUILD)/.audit-slopinit $(BUILD)/.audit-slopctl \
                       $(BUILD)/.audit-sloplogd $(BUILD)/.audit-sloplog \
                       $(BUILD)/.audit-slopbox $(BUILD)/.audit-slopsh \
                       $(BUILD)/.audit-slopinit-selftest \
                       $(BUILD)/.audit-slopinit-test-service
SLOPINIT_IMAGE_DEPS := $(SLOPINIT_IMAGE_BINS) $(SLOPSH_SMOKE) \
                       scripts/make-slopinit-initramfs.sh scripts/mkcpio.py

initramfs: $(INITRAMFS)

$(INITRAMFS): $(BUILD)/.audit-slophello scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-slophello.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(BIN)/slophello $@ $(ROOTFS)

libc-test-initramfs: $(LIBC_TEST_INITRAMFS)

$(LIBC_TEST_INITRAMFS): $(BUILD)/.audit-libc-test scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-libc-test.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(BIN)/libc-test $@ $(ROOTFS_TEST)

# $(1): archive, $(2): rootfs directory, $(3): unit configuration, $(4): log name,
# $(5): environment for the image script (self-test mode and the like)
define SLOPINIT_IMAGE
$(1): $(SLOPINIT_IMAGE_DEPS) $$(wildcard $(3)/available/*.conf) \
      $$(wildcard $(3)/enabled/*.conf)
	@$$(BUILD_STEP) $$(LOGS)/initramfs-$(4).log \
	    env SOURCE_DATE_EPOCH=$$(SOURCE_DATE_EPOCH) PYTHON="$$(PYTHON)" $(5) \
	    scripts/make-slopinit-initramfs.sh $$(BIN) $(3) $$@ $(2)
endef

$(eval $(call SLOPINIT_IMAGE,$(SLOPINIT_INITRAMFS),$(ROOTFS_SLOPINIT),$(SLOPINIT_CONFIG),slopinit,))
$(eval $(call SLOPINIT_IMAGE,$(SLOPINIT_REBOOT_INITRAMFS),$(ROOTFS_SLOPINIT_REBOOT),$(SLOPINIT_CONFIG),slopinit-reboot,SLOPINIT_SELFTEST_MODE=reboot))
$(eval $(call SLOPINIT_IMAGE,$(SLOPINIT_SIGTERM_INITRAMFS),$(ROOTFS_SLOPINIT_SIGTERM),$(SLOPINIT_CONFIG),slopinit-sigterm,SLOPINIT_SELFTEST_MODE=sigterm))
$(eval $(call SLOPINIT_IMAGE,$(SLOPINIT_SIGINT_INITRAMFS),$(ROOTFS_SLOPINIT_SIGINT),$(SLOPINIT_CONFIG),slopinit-sigint,SLOPINIT_SELFTEST_MODE=sigint))
$(eval $(call SLOPINIT_IMAGE,$(SLOPINIT_NOLOG_INITRAMFS),$(ROOTFS_SLOPINIT_NOLOG),$(SLOPINIT_NOLOG_CONFIG),slopinit-nolog,SLOPINIT_SELFTEST_MODE=nolog SLOPINIT_NO_SLOPLOGD=1))
# slopinit with the journal and an interactive Slopsh on the console (make run-slopsh).
$(eval $(call SLOPINIT_IMAGE,$(SLOPSH_INITRAMFS),$(ROOTFS_SLOPSH),$(SLOPSH_CONFIG),slopsh,))

slopinit-initramfs: $(SLOPINIT_INITRAMFS)
slopinit-reboot-initramfs: $(SLOPINIT_REBOOT_INITRAMFS)
slopinit-sigterm-initramfs: $(SLOPINIT_SIGTERM_INITRAMFS)
slopinit-sigint-initramfs: $(SLOPINIT_SIGINT_INITRAMFS)
slopinit-nolog-initramfs: $(SLOPINIT_NOLOG_INITRAMFS)
slopsh-initramfs: $(SLOPSH_INITRAMFS)

QEMU_ENV = BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)"
SELFTEST_BANNER := BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
                   BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL"

run: $(SLOPINIT_INITRAMFS)
	@$(QEMU_ENV) INITRAMFS="$(SLOPINIT_INITRAMFS)" scripts/run-qemu.sh run

# Boot slopinit with an interactive Slopsh on the console. Quit with `slopctl poweroff`
# (or Ctrl-A X); a shell that exits is restarted by slopinit.
run-slopsh: $(SLOPSH_INITRAMFS)
	@$(QEMU_ENV) INITRAMFS="$(SLOPSH_INITRAMFS)" scripts/run-qemu.sh run

run-slophello: $(INITRAMFS)
	@$(QEMU_ENV) INITRAMFS="$(INITRAMFS)" scripts/run-qemu.sh run

run-test: $(INITRAMFS)
	@$(QEMU_ENV) INITRAMFS="$(INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slophello)" scripts/run-qemu.sh test

run-test-libc: $(LIBC_TEST_INITRAMFS)
	@$(QEMU_ENV) INITRAMFS="$(LIBC_TEST_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (libc-test)" BANNER="libc-test: PASS" scripts/run-qemu.sh test

run-test-slopinit: $(SLOPINIT_INITRAMFS)
	@$(QEMU_ENV) INITRAMFS="$(SLOPINIT_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slopinit)" $(SELFTEST_BANNER) scripts/run-qemu.sh test

run-test-slopinit-reboot: $(SLOPINIT_REBOOT_INITRAMFS)
	@$(QEMU_ENV) INITRAMFS="$(SLOPINIT_REBOOT_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slopinit reboot)" $(SELFTEST_BANNER) \
	    EXPECT=reboot scripts/run-qemu.sh test

run-test-slopinit-sigterm: $(SLOPINIT_SIGTERM_INITRAMFS)
	@$(QEMU_ENV) INITRAMFS="$(SLOPINIT_SIGTERM_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slopinit SIGTERM)" $(SELFTEST_BANNER) \
	    EXPECT=poweroff scripts/run-qemu.sh test

run-test-slopinit-sigint: $(SLOPINIT_SIGINT_INITRAMFS)
	@$(QEMU_ENV) INITRAMFS="$(SLOPINIT_SIGINT_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slopinit SIGINT)" $(SELFTEST_BANNER) \
	    EXPECT=reboot scripts/run-qemu.sh test

run-test-slopinit-nolog: $(SLOPINIT_NOLOG_INITRAMFS)
	@$(QEMU_ENV) INITRAMFS="$(SLOPINIT_NOLOG_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slopinit without sloplogd)" $(SELFTEST_BANNER) \
	    EXPECT=poweroff scripts/run-qemu.sh test

# Types into the run-slopsh image's console: prompt, command, Ctrl-C, poweroff.
run-test-slopsh: $(SLOPSH_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-slopsh: KERNEL is not set (make run-test-slopsh KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(SLOPSH_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    $(PYTHON) scripts/tests/slopsh-console-test.py

# Every QEMU suite. Fails if any suite fails; new suites are added here.
run-tests:
	@$(MAKE) --no-print-directory run-test
	@$(MAKE) --no-print-directory run-test-libc
	@$(MAKE) --no-print-directory run-test-slopinit
	@$(MAKE) --no-print-directory run-test-slopinit-reboot
	@$(MAKE) --no-print-directory run-test-slopinit-sigterm
	@$(MAKE) --no-print-directory run-test-slopinit-sigint
	@$(MAKE) --no-print-directory run-test-slopinit-nolog
	@$(MAKE) --no-print-directory run-test-slopsh

# ---------------------------------------------------------------------------
# Tests
#
# A target that runs Slopinux binaries on the build host is split in two: `X-build`
# builds and audits what the test needs, and `X` runs the test script. On a build host
# that is not x86_64 Linux the first half runs in the development container and the
# second in the test VM (scripts/dev-container, D-045); `make check` does both.

HOST_TEST_BUILDS := slophello libc-test libc-test-debug malloc-debug panic-probe \
                    slopinit-test logfwd-test sloplogd sloplog slopbox \
                    slopbox-guard-test slopbox-ps-race-test slopsh slopsh-fault-test

.PHONY: host-tests-build host-tests
host-tests-build: $(HOST_TEST_BUILDS)

# Runs every host suite against binaries that are already built. Used directly inside
# the test VM, which has no compiler.
host-tests:
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" scripts/tests/host-tests.sh

slophello-test: slophello
	@BUILD="$(BUILD)" scripts/tests/slophello-test.sh

libc-test-run: libc-test libc-test-debug
	@BUILD="$(BUILD)" scripts/tests/libc-test.sh

malloc-debug-run: malloc-debug
	@BUILD="$(BUILD)" scripts/tests/malloc-debug-test.sh

panic-probe-run: panic-probe
	@BUILD="$(BUILD)" scripts/tests/panic-probe-test.sh

slopinit-test-run: slopinit-test
	@BUILD="$(BUILD)" scripts/tests/slopinit-test.sh

logfwd-test-run: logfwd-test
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/logfwd-test.py

sloplog-test: sloplogd sloplog
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/sloplog-test.py

slopbox-test: slopbox slopbox-guard-test slopbox-ps-race-test
	@BUILD="$(BUILD)" scripts/tests/slopbox-test.sh

slopsh-test: slopsh slopsh-fault-test slopbox
	@BUILD="$(BUILD)" $(PYTHON) tests/slopsh/test_slopsh.py

# The generated lexer/parser corpus (D-041), run against the production shell: every
# build has overflow checks (D-045).
slopsh-fuzz: slopsh
	@BUILD="$(BUILD)" $(PYTHON) tests/slopsh/fuzz_slopsh.py

slopsh-bench: slopsh slopbox
	@BUILD="$(BUILD)" $(PYTHON) tests/slopsh/bench_slopsh.py

initramfs-test: $(INITRAMFS) $(LIBC_TEST_INITRAMFS)
	@BUILD="$(BUILD)" scripts/tests/initramfs-test.sh

slopinit-initramfs-test: $(SLOPINIT_INITRAMFS)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/slopinit-initramfs-test.py \
	    $(SLOPINIT_INITRAMFS) $(BIN)/slopinit $(SLOPINIT_CONFIG)

run-qemu-test:
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" KERNEL_DEFAULT="$(KERNEL)" \
	    scripts/tests/run-qemu-test.sh

mkcpio-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/mkcpio-test.py

# The generated maths constants must match their generator (D-018).
math-consts-check:
	@mkdir -p $(BUILD)/test
	@$(BUILD_STEP) $(LOGS)/math-consts-check.log \
	    sh -c '$(PYTHON) -I sloplibc/gen/gen-math-consts.py > $(BUILD)/test/consts.rs'
	@if cmp -s $(BUILD)/test/consts.rs sloplibc/src/math/consts.rs; then \
	    echo "math-consts-check: PASS (sloplibc/src/math/consts.rs matches its generator)"; \
	else \
	    echo "math-consts-check: FAIL: sloplibc/src/math/consts.rs differs from gen-math-consts.py output" >&2; \
	    exit 1; \
	fi

repro-check:
	@BUILD="$(BUILD)" MAKE="$(MAKE)" scripts/tests/repro-test.sh

# Static analysis: Clippy over every crate, warnings as errors (TESTING.md). The
# script runs the clippy-NAME targets (all of them, or those named in ANALYZE_ONLY) and
# fails if the tree has a crate root that no target covers.
analyze:
	@BUILD="$(BUILD)" MAKE="$(MAKE)" scripts/analyze.sh

analyze-test:
	@BUILD="$(BUILD)" MAKE="$(MAKE)" scripts/tests/analyze-test.sh

# One "clippy-NAME:crate-root" line per Clippy target, for scripts/analyze.sh.
.PHONY: clippy-roots
clippy-roots:
	@printf '%s\n' $(CLIPPY_ROOTS)

# Everything that does not need to run a Slopinux binary on the build host...
CHECK_BUILD := check-env all toolchain-check host-tests-build analyze analyze-test \
               mkcpio-test slopinit-initramfs-test libc-test-initramfs \
               slopinit-initramfs initramfs-test run-qemu-test math-consts-check \
               repro-check

.PHONY: check-build elf-audit-test
check-build: $(CHECK_BUILD) elf-audit-test

# The script builds variants of the probe itself, so it gets the probe's flags (shell
# quotes removed: it splits them on whitespace) and the sysroot the audit trusts.
elf-audit-test: $(PROBE) slophello
	@BUILD="$(BUILD)" CC="$(CC)" RUSTC="$(RUSTC)" PYTHON="$(PYTHON)" \
	    RUST_SYSROOT="$(RUST_SYSROOT)" PROBE_RUSTFLAGS="$(subst ',,$(PROBE_FLAGS))" \
	    scripts/tests/elf-audit-test.sh

# ...and then the host suites.
check: check-build
	@$(MAKE) --no-print-directory host-tests
	@echo "check: PASS"

check-env:
	@CC="$(CC)" RUSTC="$(RUSTC)" CLIPPY="$(CLIPPY)" PYTHON="$(PYTHON)" KERNEL="$(KERNEL)" \
	    scripts/check-env.sh

clean:
	rm -rf $(BUILD)
	find scripts -type d -name __pycache__ -prune -exec rm -rf {} +
