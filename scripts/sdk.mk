# The build rules of the SDK (D-238): what a component needs from the Slopinux repository
# to build without a copy of it. `make sdk` there writes the SDK; it must be the directory
# sdk/ of the component's repository, whose Makefile then is, for slopfetch:
#
#   include sdk/sdk.mk
#   include slopfetch/vars.mk
#   include slopfetch/rules.mk
#
# with the sources in slopfetch/. `make build/.audit-slopfetch` builds build/bin/slopfetch
# and audits it.

CURDIR := $(abspath .)
SDK    := sdk

# A changed or missing SDK file stops every build.
ifneq ($(shell cd $(SDK) && sha256sum --check --strict --quiet SHA256SUMS >&2 && echo ok),ok)
$(error $(SDK)/ does not match $(SDK)/SHA256SUMS)
endif

BUILD_STEP := $(CURDIR)/$(SDK)/build-step.sh
ELF_AUDIT  := $(SDK)/elf-audit.py
SLOPLIBC_INCLUDE := $(SDK)/include
INCLUDES   := -I$(SLOPLIBC_INCLUDE)
include $(SDK)/toolchain.mk

# The names the rules of the components use. The audit accepts only linker inputs below
# build/, so the objects and archives are copied there.
SDK_LIB        := $(BUILD)/sdk
SLOPLIBC_START := $(SDK_LIB)/start.o
SLOPLIBC_LIB   := $(SDK_LIB)/libsloplibc.a
SLOPCRYPTO_LIB := $(SDK_LIB)/libslopcrypto.a
SLOPLIBC_RLIB  := $(LIBDIR)/libsloplibc.rlib

$(SDK_LIB)/%: $(SDK)/lib/%
	@mkdir -p $(dir $@)
	@cp $< $@

# The Rust interface comes as source, because an rlib works only with the rustc that made
# it. rustc runs in sdk/ and takes it as `.`: a library records the names of its source
# files, and these are then the same as in the Slopinux repository.
$(SLOPLIBC_RLIB): $(wildcard $(SDK)/sloplibc/rust/*.rs)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@cd $(SDK) && $(BUILD_STEP) $(LOGS)/rustc-sloplibc.log \
	    $(RUSTC) $(RUSTFLAGS) --remap-path-prefix=$(CURDIR)/$(SDK)=. \
	    --crate-type rlib --crate-name sloplibc --out-dir $(dir $@) \
	    --emit=link,dep-info=$(RUST_DEPS)/sloplibc.d sloplibc/rust/lib.rs
