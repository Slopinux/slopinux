# The build rules of the SDK (D-238, D-240): what a component needs from the Slopinux
# repository to build and boot-test its programs without a copy of it. `make sdk-archive`
# there writes the SDK; it must be the directory sdk/ beside the component's. A component's
# own repository includes component.mk, which reads this file and adds the main targets
# (D-249). The shortest Makefile is, for slopgfx:
#
#   include sdk/sdk.mk
#   include slopgfx/vars.mk
#   include slopgfx/rules.mk
#   $(eval $(call BOOT_TEST,slopgfx,tests/slopgfx/boot.sl,slopgfx))
#
# with the sources in slopgfx/. `make $PWD/build/.audit-slopgfx` builds build/bin/slopgfx and
# audits it: make knows the files in build/ only by their absolute path. `make boot-test-slopgfx`
# runs the script in QEMU.

CURDIR := $(abspath .)
SDK    := sdk

# A changed or missing SDK file stops every build.
ifneq ($(shell cd $(SDK) && sha256sum --check --strict --quiet SHA256SUMS >&2 && echo ok),ok)
$(error $(SDK)/ does not match $(SDK)/SHA256SUMS)
endif

SCRIPTS    := $(SDK)
BUILD_STEP := $(CURDIR)/$(SDK)/build-step.sh
ELF_AUDIT  := $(SDK)/elf-audit.py
# The source of a sloplibc beside the SDK, a file library.mk in sloplibc/, takes the place of the
# SDK's own completely: its vars.mk and library.mk, which the Makefile includes after this file,
# then name and build the library (D-260). So it is in sloplibc's own repository, and in that of a
# component with a sloplibc.lock. The same holds for slopcrypto (D-263).
SLOPLIBC_CANDIDATE   := $(wildcard sloplibc/library.mk)
SLOPLIBC_INCLUDE     := $(if $(SLOPLIBC_CANDIDATE),sloplibc/include,$(SDK)/include)
SLOPCRYPTO_CANDIDATE := $(wildcard slopcrypto/library.mk)
SLOPCRYPTO_INCLUDE   := $(if $(SLOPCRYPTO_CANDIDATE),slopcrypto/include,$(SDK)/slopcrypto/include)
INCLUDES   := -I$(SLOPLIBC_INCLUDE) -I$(SLOPCRYPTO_INCLUDE)
include $(SDK)/toolchain.mk

# The kernel of the boot tests is the release that kernel.lock pins, as in the Slopinux repository
# (D-283, D-288). It is fetched for the QEMU suites, and for each other target that needs $(KERNEL), such
# as the drivers for an image, if its rule names $(PINNED_KERNEL). KERNEL=FILE takes another one.
KERNEL ?= $(BUILD_ABS)/kernel/vmlinuz
# Where what is fetched is kept. A make that a suite starts with a BUILD of its own uses the same place.
export SLOPCC_DOWNLOADS ?= $(BUILD)/downloads
PINNED_KERNEL :=
ifeq ($(origin KERNEL),file)
PINNED_KERNEL := $(KERNEL)
# Where kernel-module.py finds the lists of its drivers.
export MODULES_ROOT := $(BUILD_ABS)/kernel/lib/modules
endif

# The names the rules of the components use. The audit accepts only linker inputs below
# build/, so the objects and archives are copied there.
SDK_LIB := $(BUILD)/sdk

$(SDK_LIB)/%: $(SDK)/lib/%
	@mkdir -p $(dir $@)
	@cp $< $@

# The test part (D-248): only for test programs, so it has its own directory.
$(SDK_LIB)/test/%: $(SDK)/test/%
	@mkdir -p $(dir $@)
	@cp $< $@

ifeq ($(SLOPCRYPTO_CANDIDATE),)
SLOPCRYPTO_LIB            := $(SDK_LIB)/libslopcrypto.a
SLOPCRYPTO_UBSAN_LIB      := $(SDK_LIB)/test/libslopcrypto-ubsan.a
SLOPCRYPTO_RSA_TEST_ENTRY := $(SDK_LIB)/test/rsa-test-entry.o
SLOPCRYPTO_RLIB           := $(LIBDIR)/libslopcrypto.rlib

# The Rust interface to slopcrypto and, below, sloplibc comes as source, because an rlib works
# only with the rustc that made it. rustc runs in sdk/ and takes it as `.`: a library records the
# names of its source files, and these are then the same as in the Slopinux repository.
$(SLOPCRYPTO_RLIB): $(wildcard $(SDK)/slopcrypto/rust/*.rs)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@cd $(SDK) && $(BUILD_STEP) $(LOGS)/rustc-slopcrypto.log \
	    $(RUSTC) $(RUSTFLAGS) --remap-path-prefix=$(CURDIR)/$(SDK)=. \
	    --crate-type rlib --crate-name slopcrypto --out-dir $(dir $@) \
	    --emit=link,dep-info=$(RUST_DEPS)/slopcrypto.d slopcrypto/rust/lib.rs
endif

# The audit of a UBSan program without a rule of its own (the top Makefile of the Slopinux
# repository has these for all components together).
$(BUILD)/.audit-%-ubsan: $(BIN)/%-ubsan $(ELF_AUDIT)
	@$(BUILD_STEP) $(LOGS)/audit-$*-ubsan.log $(PYTHON) $(ELF_AUDIT) --map $<.map $<
	@touch $@
	@echo "$*-ubsan: audited"

ifeq ($(SLOPLIBC_CANDIDATE),)
# The UBSan builds use the normal start.o, which is assembly and has nothing to instrument.
SLOPLIBC_START       := $(SDK_LIB)/start.o
SLOPLIBC_LIB         := $(SDK_LIB)/libsloplibc.a
SLOPLIBC_UBSAN_START := $(SLOPLIBC_START)
SLOPLIBC_UBSAN_LIB   := $(SDK_LIB)/test/libsloplibc-ubsan.a
SLOPLIBC_DEBUG_LIB   := $(SDK_LIB)/test/libsloplibc-debug.a
SLOPLIBC_RLIB        := $(LIBDIR)/libsloplibc.rlib

$(SLOPLIBC_RLIB): $(wildcard $(SDK)/sloplibc/rust/*.rs)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@cd $(SDK) && $(BUILD_STEP) $(LOGS)/rustc-sloplibc.log \
	    $(RUSTC) $(RUSTFLAGS) --remap-path-prefix=$(CURDIR)/$(SDK)=. \
	    --crate-type rlib --crate-name sloplibc --out-dir $(dir $@) \
	    --emit=link,dep-info=$(RUST_DEPS)/sloplibc.d sloplibc/rust/lib.rs
endif

ifneq ($(PINNED_KERNEL),)
# Always run: it compares the content. An unchanged kernel keeps its time.
.PHONY: pinned-kernel-check
$(PINNED_KERNEL): pinned-kernel-check
	@$(PYTHON) -B $(SDK)/kernel-pin.py $(SDK)/kernel.lock "$(SLOPCC_DOWNLOADS)" $(BUILD_ABS)/kernel
endif

# Boot tests in QEMU (D-240). KERNEL is the kernel image, see above, and TIMEOUT the
# seconds a boot may take (default 60); run-qemu.sh describes QEMU_MEM and the like.
# $(1): the test's name, $(2): what the console must show as a whole line, $(3): the archives
# that make the initramfs. The machine must also power off by itself and not panic.
define BOOT
	@cat $(3) >$(BUILD)/boot/$(1).initramfs
	@BUILD="$(BUILD)" KERNEL="$$(KERNEL)" PYTHON="$(PYTHON)" TIMEOUT="$$(TIMEOUT)" \
	    INITRAMFS="$(BUILD)/boot/$(1).initramfs" LABEL="boot-test-$(1)" \
	    BANNER_PREFIX= BANNER="$(2)" BANNER_WHOLE=1 EXPECT=poweroff $(SDK)/run-qemu.sh test
endef

# `make boot-test-NAME` runs a script as root in a booted Slopinux: slopsh runs it as a
# service of slopinit, and it passes only if it ends with status 0. The programs are audited
# and put into /bin, slopinit as /init, where they replace the image's own of the same name.
# `make run-tests` includes it.
# $(1): NAME, $(2): the script, $(3): the names of the programs in build/bin.
define BOOT_TEST
QEMU_SUITES += boot-test-$(1)
.PHONY: boot-test-$(1)
boot-test-$(1): $(2) $(3:%=$(BUILD)/.audit-%) $(PINNED_KERNEL)
	@rm -rf $(BUILD)/boot/$(1)
	@mkdir -p $(BUILD)/boot/$(1)/bin
	@cp $(2) $(BUILD)/boot/$(1)/test
	@cp $(3:%=$(BIN)/%) $(BUILD)/boot/$(1)/bin
	$(if $(filter slopinit,$(3)),@mv $(BUILD)/boot/$(1)/bin/slopinit $(BUILD)/boot/$(1)/init)
	@chmod -R 755 $(BUILD)/boot/$(1)
	@$(PYTHON) $(SDK)/mkcpio.py $(BUILD)/boot/$(1) $(BUILD)/boot/$(1).cpio
$(call BOOT,$(1),[result] boot-test: PASS,$(SDK)/image/base.cpio $(BUILD)/boot/$(1).cpio)
endef

# `make boot-test-PROGRAM` boots an initramfs that holds only the program, as /init (PID 1).
# `make run-tests` includes it.
# $(1): PROGRAM, in build/bin, $(2): the line it must print before it powers off.
define BOOT_INIT
QEMU_SUITES += boot-test-$(1)
.PHONY: boot-test-$(1)
boot-test-$(1): $(BUILD)/.audit-$(1) $(PINNED_KERNEL)
	@rm -rf $(BUILD)/boot/$(1)
	@mkdir -p $(BUILD)/boot/$(1)
	@cp $(BIN)/$(1) $(BUILD)/boot/$(1)/init
	@chmod -R 755 $(BUILD)/boot/$(1)
	@$(PYTHON) $(SDK)/mkcpio.py $(BUILD)/boot/$(1) $(BUILD)/boot/$(1).cpio
$(call BOOT,$(1),$(2),$(BUILD)/boot/$(1).cpio)
endef
