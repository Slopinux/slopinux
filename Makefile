# Slopinux build system. See docs/ARCHITECTURE.md §8.
#
# Stage 0 has no runtime components yet: `make` builds and audits the toolchain probe,
# which proves the flags produce a self-contained static ELF. Stage 1 replaces this with
# slophello.

CURDIR := $(abspath .)

ifeq ($(origin CC),default)
CC := gcc
endif
PYTHON  ?= python3
BUILD_STEP := $(CURDIR)/scripts/build-step.sh

BUILD   := $(CURDIR)/build
OBJ     := $(BUILD)/obj
BIN     := $(BUILD)/bin
LOGS    := $(BUILD)/logs
REPORTS := $(BUILD)/reports

# Production flags, ARCHITECTURE.md §4. Verified against this host in DECISIONS.md D-009.
CFLAGS  := -std=c17 -O2 -ffreestanding -fno-builtin -nostdinc \
           -fno-stack-protector -fno-pie -fno-asynchronous-unwind-tables \
           -U_FORTIFY_SOURCE -Wall -Wextra -Werror \
           -ffile-prefix-map=$(CURDIR)=.
LDFLAGS := -static -no-pie -nostdlib -nostartfiles -nodefaultlibs

PROBE      := $(BIN)/toolchain-probe
PROBE_OBJS := $(OBJ)/toolchain-probe/start.o $(OBJ)/toolchain-probe/probe.o

.PHONY: all check check-env toolchain-check clean

all: toolchain-check

# ---------------------------------------------------------------------------
# Stage 0: toolchain probe

$(OBJ)/toolchain-probe/%.o: tests/toolchain/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(OBJ)/toolchain-probe/start.o: tests/toolchain/start.S
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-start.o.log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(PROBE): $(PROBE_OBJS)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-$(notdir $@).log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $(PROBE_OBJS)

toolchain-check: $(PROBE)
	@$(BUILD_STEP) $(LOGS)/audit-$(notdir $(PROBE)).log \
	    $(PYTHON) scripts/elf-audit.py --map $(PROBE).map $(PROBE)
	@$(BUILD_STEP) $(LOGS)/run-$(notdir $(PROBE)).log $(PROBE)
	@echo "toolchain-check: PASS (clean, audited, runs on host)"

# ---------------------------------------------------------------------------
# Host-independent checks

check: check-env toolchain-check
	@CC="$(CC)" PYTHON="$(PYTHON)" scripts/tests/elf-audit-test.sh

check-env:
	@CC="$(CC)" PYTHON="$(PYTHON)" scripts/check-env.sh

clean:
	rm -rf $(BUILD)
