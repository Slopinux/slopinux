# Builds, tests and prepares releases of slopfetch with the Slopinux SDK that sdk.lock pins.
#
#   make             build and audit build/bin/slopfetch
#   make check       and run the host tests, the static analysis and a second build
#   make run-tests   boot it in Slopinux in QEMU (KERNEL=... for another kernel)
#   make release     write the unsigned release to build/release and try it with throwaway
#                    keys, also as an update from version 0.0.0; VERSION=X.Y.Z must be the
#                    version in slopfetch/main.c, which is the default
#   make clean       remove build/ and sdk/; needed before another release or SDK

.PHONY: all check run-tests release clean analyze repro-check
all:

# sdk.lock is one line: the SHA-256 and the URL of the archive. make fetches it if there is
# no sdk/ and then starts again. tar -m: the times in the archive are 0.
sdk/sdk.mk: sdk.lock
	@set -eu; \
	if [ -e sdk ]; then echo "sdk/ is older than sdk.lock: run make clean" >&2; exit 1; fi; \
	read -r sum url <sdk.lock || [ -n "$$url" ]; file="build/$${url##*/}"; mkdir -p build; \
	if [ ! -e "$$file" ]; then \
	    curl --fail --silent --show-error --location --proto '=https' \
	        --output "$$file.part" "$$url"; \
	    echo "$$sum  $$file.part" | sha256sum --check --strict --quiet; \
	    mv "$$file.part" "$$file"; \
	fi; \
	echo "$$sum  $$file" | sha256sum --check --strict --quiet; \
	tar -xzmf "$$file"

ifneq ($(MAKECMDGOALS),clean)
include sdk/sdk.mk
endif

# make reads this part when sdk/ is there.
ifneq ($(BUILD),)
ALL_TARGETS   :=
CHECK_TARGETS := analyze repro-check
include slopfetch/vars.mk
include slopfetch/rules.mk
$(eval $(call BOOT_TEST,slopfetch,tests/slopfetch/boot.sl,slopfetch))

all: $(ALL_TARGETS)

check: all $(CHECK_TARGETS)

run-tests: boot-test-slopfetch

# GCC's static analyzer. A warning is an error.
analyze:
	@mkdir -p $(BUILD)/test
	@for source in slopfetch/*.c; do \
	    $(BUILD_STEP) $(LOGS)/analyze-$${source##*/}.log \
	        $(CC) $(CFLAGS) -fanalyzer -c -o $(BUILD)/test/analyze.o $$source || exit 1; \
	done
	@echo "analyze: PASS"

# A second build in another directory gives the same program.
repro-check: $(SLOPFETCH_AUDIT)
	@rm -rf $(BUILD)/test/repro
	@$(MAKE) --no-print-directory BUILD=$(BUILD)/test/repro $(BUILD)/test/repro/bin/slopfetch
	@cmp $(SLOPFETCH) $(BUILD)/test/repro/bin/slopfetch
	@echo "repro-check: PASS"

# Expanded when the program is built.
PROGRAM_VERSION = $(lastword $(shell $(SLOPFETCH) --version))
VERSION ?= $(PROGRAM_VERSION)
FILES := --sources LICENSE $(sort $(wildcard slopfetch/*.[ch])) \
         --programs bin/slopfetch=build/bin/slopfetch
release: $(SLOPFETCH_AUDIT)
	@if [ "$(VERSION)" != "$(PROGRAM_VERSION)" ]; then \
	    echo "release: VERSION is $(VERSION), but the program says $(PROGRAM_VERSION)" >&2; exit 1; \
	fi
	@$(PYTHON) sdk/release.py prepare recipe 0.0.0 build/previous $(FILES)
	@$(PYTHON) sdk/release.py prepare recipe $(VERSION) build/release $(FILES)
	@$(PYTHON) sdk/release.py try build/release sdk/bin/spam --previous build/previous
endif

clean:
	rm -rf build sdk
