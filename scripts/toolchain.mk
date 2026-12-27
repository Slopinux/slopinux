# The tools, the flags, the kernel QEMU boots and the rule for Rust programs. The top
# Makefile includes this file, and so does sdk.mk in a build outside this repository
# (D-238). Set before it:
#   CURDIR      the directory make runs in, absolute; build/ is below it
#   BUILD_STEP  the absolute path of build-step.sh
#   ELF_AUDIT   the path of elf-audit.py; the audit takes the directory above the one it
#               is in as the project and accepts only linker inputs below its build/
#   INCLUDES    the -I options every C file gets
#   SLOPLIBC_INCLUDE  the directory of sloplibc's public headers
# Rust programs also need SLOPLIBC_RLIB, SLOPLIBC_START and SLOPLIBC_LIB.

ifeq ($(origin CC),default)
CC := gcc
endif
AR      ?= ar
PYTHON  ?= python3
RUSTC   ?= rustc
CLIPPY  ?= clippy-driver
LD      ?= ld

# The recipes pass paths to the shell without quotes, `rm -rf $(BUILD)` too. So neither the path
# of the checkout nor BUILD may contain white space or a character that the shell or make reads as
# something else. make checkout-path-test tries them. path_check is 1 for a good path.
UNSAFE_IN_PATH := & ; | < > ( ) [ ] { } * ? $$ ` " ' \ \# = : %
path_check = $(words x$(1)x)$(strip $(foreach c,$(UNSAFE_IN_PATH),$(findstring $c,$(1))))
ifneq ($(call path_check,$(CURDIR)),1)
$(error the path of the checkout, $(CURDIR), has white space or one of $(UNSAFE_IN_PATH): \
    move it to a path without them)
endif

# make expands a dollar sign when it reads BUILD: build/a$1 becomes build/a, which path_check
# accepts. So look for one in the text as it was given, before the default, which has one itself.
ifneq ($(findstring $$,$(value BUILD)),)
$(error BUILD, $(value BUILD), has a dollar sign: use a path without it)
endif
# The build tree must stay inside the repository's build/ directory. This rejects an
# empty BUILD (which would turn paths like $(BUILD)/bin into /bin) and anything outside.
BUILD   ?= $(CURDIR)/build
ifneq ($(call path_check,$(BUILD)),1)
$(error BUILD, $(BUILD), has white space or one of $(UNSAFE_IN_PATH): use a path without them)
endif
BUILD_ABS := $(abspath $(BUILD))
ifeq ($(filter $(CURDIR)/build $(CURDIR)/build/%,$(BUILD_ABS)),)
$(error BUILD must be $(CURDIR)/build or a subdirectory, got '$(BUILD)')
endif
# The recipes must use the path that was checked, also if BUILD is on the command line: abspath
# shortens build/link/../x as text, but the system follows the link first and then goes up.
override BUILD := $(BUILD_ABS)
# The tests delete and write fixed directories in $(BUILD)/test, and those of what slopcc built in
# $(BUILD)/slop-run/test and the like. A link there would lead them to somebody else's files.
# `make clean` removes the link itself. The shell looks for the directories, so that their names, which
# may be anything, are never part of the command. One that is not there, or that another make deletes
# meanwhile, has no link; if find fails twice for one that is there, that is an error.
ifneq ($(filter-out clean,$(or $(MAKECMDGOALS),all)),)
FIND_LINK := find "$$dir" -ignore_readdir_race -maxdepth 1 -type l -print -quit
TEST_LINK := $(shell for dir in "$(BUILD)/test" "$(BUILD)"/*/test; do \
    [ -e "$$dir" ] || [ -L "$$dir" ] || continue; \
    link=$$($(FIND_LINK) 2>/dev/null || [ ! -e "$$dir" ] || $(FIND_LINK)) || exit 1; \
    [ -z "$$link" ] || { printf '%s\n' "$$link"; break; }; \
    done)
ifneq ($(.SHELLSTATUS),0)
$(error cannot look for symbolic links in the test directories below $(BUILD): see the message above)
endif
ifneq ($(TEST_LINK),)
$(error $(TEST_LINK) is a symbolic link, and the tests would delete files where it leads: remove it)
endif
endif
OBJ     := $(BUILD)/obj
BIN     := $(BUILD)/bin
LIBDIR  := $(BUILD)/lib
LOGS    := $(BUILD)/logs
REPORTS := $(BUILD)/reports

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

# Fixed timestamp for initramfs members (ARCHITECTURE.md §8).
SOURCE_DATE_EPOCH ?= 0

# Keep Python from writing __pycache__ into the source tree.
export PYTHONDONTWRITEBYTECODE := 1

# Production flags, ARCHITECTURE.md §4. Verified against this host in DECISIONS.md D-009.
CFLAGS  := -std=c17 -O2 -ffreestanding -fno-builtin -nostdinc $(INCLUDES) \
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
RUST_AUDIT := $(PYTHON) $(ELF_AUDIT) --rust-sysroot "$(RUST_SYSROOT)"

# The dependency files rustc writes.
RUST_DEPS := $(BUILD)/deps

# Rust programs (Stage 8 #1, D-065). The sloplibc crate is the Rust interface to the C
# library; every Rust program links it, sloplibc's start.o and libsloplibc.a, and writes a
# linker map that the audit reads. `make clippy` checks every Rust crate.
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

$(BUILD)/.audit-$(1): $(BIN)/$(1) $(ELF_AUDIT)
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
