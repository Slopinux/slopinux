# The Makefile of a component in its own repository, except for the rule that fetches the SDK
# (D-249). That Makefile sets COMPONENT and includes this file, which reads sdk.mk, the
# component's vars.mk and rules.mk as in the Slopinux repository, and settings.mk. The rules
# add to ALL_TARGETS, CHECK_TARGETS and QEMU_SUITES here too. settings.mk sets:
#
#   RELEASE_VERSION   the version, MAJOR.MINOR.PATCH
#   RELEASE_PROGRAMS  the programs of build/bin that the package has in its bin/
#   RELEASE_SOURCES   the files that the recipe builds them from
#   UBSAN_PROGRAMS    the UBSan builds in build/bin, if any
#
# and adds the boot tests and what else the component needs only there.

.PHONY: all check run-tests release analyze clippy repro-check ubsan-check

ALL_TARGETS    :=
CHECK_TARGETS  :=
QEMU_SUITES    :=
UBSAN_PROGRAMS :=
include sdk/sdk.mk
include $(COMPONENT)/vars.mk
include $(COMPONENT)/rules.mk
include settings.mk

all: $(ALL_TARGETS)

check: all $(CHECK_TARGETS) analyze repro-check $(if $(UBSAN_PROGRAMS),ubsan-check)

run-tests: $(QEMU_SUITES)

# GCC's static analyzer for every C source and Clippy for every Rust program.
clippy: $(CLIPPY_TARGETS)

analyze: clippy
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" CLIPPY_ROOTS="$(CLIPPY_ROOTS)" \
	    $(SDK)/analyze.sh

# A second build in another directory gives the same programs.
REPRO_PROGRAMS := $(strip $(RELEASE_PROGRAMS) $(UBSAN_PROGRAMS))
repro-check: $(REPRO_PROGRAMS:%=$(BIN)/%)
	@rm -rf $(BUILD)/test/repro
	@$(MAKE) --no-print-directory BUILD=$(BUILD)/test/repro \
	    $(REPRO_PROGRAMS:%=$(BUILD)/test/repro/bin/%)
	@for program in $(REPRO_PROGRAMS); do \
	    cmp $(BIN)/$$program $(BUILD)/test/repro/bin/$$program || exit 1; \
	done
	@echo "repro-check: PASS ($(REPRO_PROGRAMS))"

ubsan-check: $(UBSAN_PROGRAMS:%=$(BUILD)/.audit-%)
	@$(SDK)/ubsan-check.sh $(BUILD)/test/ubsan-check $(UBSAN_PROGRAMS:%=$(BIN)/%)
	@echo "ubsan-check: PASS ($(UBSAN_PROGRAMS))"

# RELEASE_VERSION may ask the program, so it is expanded only when that is built.
VERSION ?= $(RELEASE_VERSION)
RELEASE_FILES = --sources $(sort $(RELEASE_SOURCES)) \
                --programs $(foreach program,$(RELEASE_PROGRAMS),bin/$(program)=build/bin/$(program))
release: $(RELEASE_PROGRAMS:%=$(BUILD)/.audit-%)
	@if [ "$(VERSION)" != "$(RELEASE_VERSION)" ]; then \
	    echo "release: VERSION is $(VERSION), but this is version $(RELEASE_VERSION)" >&2; exit 1; \
	fi
	@$(PYTHON) $(SDK)/release.py prepare recipe 0.0.0 build/previous $(RELEASE_FILES)
	@$(PYTHON) $(SDK)/release.py prepare recipe $(VERSION) build/release $(RELEASE_FILES)
	@$(PYTHON) $(SDK)/release.py try build/release $(SDK)/bin/spam --previous build/previous
