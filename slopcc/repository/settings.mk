# What sdk/component.mk has to know about slopcc.

# slopcc compiles all of sloplibc. The packages and the build driver name its files by
# sloplibc/, so make copies the SDK's source there and then starts again.
# A sloplibc.lock puts a candidate of sloplibc there instead (D-260), whose vars.mk includes
# objects.mk.
BUILD_FILES += sloplibc/objects.mk
ifeq ($(filter sloplibc,$(LIBRARIES)),)
include sloplibc/objects.mk
sloplibc/objects.mk: sdk/source/sloplibc/objects.mk
	@rm -rf sloplibc build/sloplibc
	@mkdir -p build
	@cp -R sdk/source/sloplibc build/sloplibc
	@mv build/sloplibc sloplibc

.PHONY: sloplibc-copy-test
CHECK_TARGETS += sloplibc-copy-test
sloplibc-copy-test:
	@diff -r sdk/source/sloplibc sloplibc
	@echo "sloplibc-copy-test: PASS"

$(LIBDIR)/libsloplibc.a: $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@cp $< $@
else
sloplibc-copy-test:
endif

# build/bin/cc looks for the library beside its own directory.
CC_ROOT_FILES += $(LIBDIR)/libsloplibc.a

UBSAN_PROGRAMS := slopcc-ubsan slopas-ubsan slopld-ubsan sloparc-ubsan cc-ubsan

$(eval $(call BOOT_TEST,slopcc,tests/slopcc/boot.sl,slopcc slopas slopld sloparc cc))

# A release is two packages of stage 2's tools, slopcc and slopcc-bootstrap, as
# scripts/make-slopcc-packages.py prepares them, each in its own directory of build/release
# laid out as release.py does it. The version is in that script, and nothing given to make may
# change it (#552). slopcc is also tried as an update from version 0.0.0; the starting package
# has no recipe.
override RELEASE_VERSION := $(shell sed -n 's/^VERSIONS = {"slopcc": "\([0-9.]*\)".*/\1/p' \
                                scripts/make-slopcc-packages.py)

# $(1): what make slopcc-packages wrote, $(2): a new directory, $(3): the packages
define LAY_OUT
	@set -eu; umask 022; mkdir $(2); for name in $(3); do \
	    mkdir $(2)/$$name; \
	    cp -pR $(1)/packages/$$name $(2)/$$name/tree; \
	    if [ -e $(1)/recipes/$$name ]; then cp -pR $(1)/recipes/$$name $(2)/$$name/recipe; fi; \
	    sed -n "s,  recipes/$$name/,  recipe/,p" $(1)/SHA256SUMS >$(2)/$$name/SHA256SUMS; \
	    sed -n "s,  packages/$$name/,  tree/,p" $(1)/SHA256SUMS >>$(2)/$$name/SHA256SUMS; \
	done
endef

.PHONY: release
release: override SLOPCC_VERSION := $(RELEASE_VERSION)
release: slopcc-packages sloplibc-copy-test
	$(CHECK_VERSION)
	@$(MAKE) --no-print-directory SLOPCC_PACKAGES=$(BUILD)/previous-packages \
	    SLOPCC_VERSION=0.0.0 slopcc-packages
	$(call LAY_OUT,$(BUILD)/previous-packages,build/previous,slopcc)
	$(call LAY_OUT,$(SLOPCC_PACKAGES),build/release,slopcc slopcc-bootstrap)
	@for part in tree recipe; do \
	    grep -qxF 'version = "$(RELEASE_VERSION)"' build/release/slopcc/$$part/package.toml || { \
	        echo "release: slopcc/$$part/package.toml does not have version $(RELEASE_VERSION)" >&2; \
	        exit 1; \
	    }; \
	done
	@cd build/release && sha256sum slopcc/SHA256SUMS slopcc-bootstrap/SHA256SUMS >SHA256SUMS
	@$(PYTHON) $(SDK)/release.py try build/release/slopcc $(SDK)/bin/spam \
	    --previous build/previous/slopcc
	@$(PYTHON) $(SDK)/release.py try build/release/slopcc-bootstrap $(SDK)/bin/spam

# The suites that compile all of Slopinux (D-253, D-255) run in a checkout of
# Slopinux/slopinux in build/slopinux, in which this repository's files replace its own.
# slopinux.commit is one line: the full ID of a commit there, by which git checks what it
# fetches, and the address. The user's global git settings may not turn that into
# another one. The + of the recipes below shares the jobs of make -j.
SYSTEM_MAKE = $(MAKE) --no-print-directory -C build/slopinux BUILD=$(CURDIR)/build/slopinux/build
.PHONY: system system-check system-stage2 system-stage2-opt
system:
	@set -eu; export GIT_CONFIG_GLOBAL=/dev/null; read -r commit url <slopinux.commit; \
	case $$url in https://*) ;; *) echo "slopinux.commit: not an https address" >&2; exit 1 ;; esac; \
	[ $${#commit} -eq 40 ] || { echo "slopinux.commit: not a full commit ID" >&2; exit 1; }; \
	[ -e build/slopinux/.git ] || git init --quiet build/slopinux; \
	cd build/slopinux; \
	git cat-file -e "$$commit^{commit}" 2>/dev/null || \
	    git fetch --quiet --depth 1 "$$url" "$$commit"; \
	git checkout --quiet --force --detach "$$commit"
	@rm -rf build/slopinux/slopcc build/slopinux/tests/slopcc \
	    build/slopinux/spam/recipes/slopcc build/slopinux/spam/recipes/slopcc-bootstrap
	@cp -pR slopcc build/slopinux/
	@cp -pR tests/slopcc build/slopinux/tests/
	@cp -pR spam/recipes/slopcc spam/recipes/slopcc-bootstrap build/slopinux/spam/recipes/
	@cp -p scripts/slopcc-stage2.mk scripts/count-insns.sh scripts/qemu-insn-count.c \
	    scripts/make-slopcc-packages.py build/slopinux/scripts/

# The three fuzzers also run in make check, with fewer sources to change.
system-check: system $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
              $(BUILD)/.audit-sloparc
	+@SLOPCC_TOOLS=$(BIN) $(SYSTEM_MAKE) slopcc-fuzz slopcc-parse-fuzz slopcc-sema-fuzz \
	    $(SLOPCC_SYSTEM_SUITES) slopcc-libc-stage2
	+@SLOPCC_TOOLS=$(BIN) $(SYSTEM_MAKE) slopcc-opt-suites \
	    SLOPCC_OPT_SUITES="$(filter $(SLOPCC_SYSTEM_SUITES),$(SLOPCC_ALL_OPT_SUITES))"
	@echo "system-check: PASS"

# All suites of slopcc again on the slopcc that it compiled itself, without and with -O1.
system-stage2 system-stage2-opt: system
	+@$(SYSTEM_MAKE) slopcc-$(@:system-%=%)-suites
	@echo "$@: PASS"
