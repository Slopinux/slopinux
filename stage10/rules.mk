# Rules of stage10, read by the top Makefile after every vars.mk.

.PHONY: image iso stage10-tools stage10-test slopboot slopboot-pin-test live-iso run-test-live \
    run-test-stage10 run-tests-media image-locks locked-images run-test-locked-media

CHECK_TARGETS += stage10-test

$(OBJ)/stage10/%.o: stage10/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

-include $(STAGE10_TOOLS:%=$(OBJ)/stage10/%.d)
$(STAGE10_TOOLS:%=$(BIN)/stage10-%): $(BIN)/stage10-%: $(OBJ)/stage10/%.o $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

stage10-tools: $(STAGE10_TOOLS:%=$(BIN)/stage10-%)
	@$(PYTHON) scripts/elf-audit.py --map $(BIN)/stage10-firstboot.map $(BIN)/stage10-firstboot
	@$(PYTHON) scripts/elf-audit.py --map $(BIN)/stage10-install.map $(BIN)/stage10-install

stage10-test: stage10-tools slopboot-pin-test
	$(PYTHON) scripts/tests/stage10-layout.py
	$(PYTHON) scripts/tests/live-mounts-test.py
	$(PYTHON) scripts/tests/stage10-hang-test.py

slopboot-pin-test:
	$(PYTHON) scripts/tests/slopboot-pin.py "$(BUILD)"

slopboot:
	@test -f slopboot/Makefile || { echo 'Run git submodule update --init -- slopboot' >&2; exit 1; }
ifeq ($(origin ALLOW_UNPINNED_SLOPBOOT):$(ALLOW_UNPINNED_SLOPBOOT),command line:1)
	@echo 'Warning: building SlopBoot without revision verification' >&2
else
	@test -e .git && test -e slopboot/.git && \
	    pin=$$(git ls-tree --format='%(objectmode) %(objectname)' HEAD -- slopboot) && \
	    actual=$$(git -C slopboot rev-parse --verify HEAD) && \
	    test "$$pin" = "160000 $$actual" || { \
	        echo 'SlopBoot revision mismatched or unverifiable. Run git submodule update --init -- slopboot' >&2; \
	        exit 1; \
	    }
endif
	$(MAKE) -C slopboot BUILD="$(abspath $(BUILD))/slopboot" check

image: stage10-tools $(STAGE10_BASE)
	$(STAGE10_BUILD) image

iso: image
	$(STAGE10_BUILD) iso

live-iso: $(STAGE10_BASE) slopgfx login-verify $(GPU_KMODS)/load-order
	$(STAGE10_BUILD) live

run-test-live: live-iso
	$(PYTHON) scripts/tests/live-iso-test.py "$(BUILD)" "$(OVMF)"

run-test-stage10: iso
	$(PYTHON) scripts/tests/stage10-test.py "$(BUILD)" "$(OVMF)"

# The media from exactly the packages, kernel, loader and tools that $(LOCKS)/IMAGE.lock
# names, in $(LOCKED_OUT) (D-250). Only the first target takes the newest packages, and only
# the first writes a lock. SPAM_REPO is a directory or URL, SPAM_CA the CA file for https.
#   make image-locks SPAM_REPO=REPO SPAM_REPO_NAME=core SPAM_ROOT_SHA256=HEX [SPAM_CA=FILE]
#   make locked-images SPAM_REPO=REPO [SPAM_CA=FILE]
# The new files replace the old ones only when all three are right: never a mixed set.
# $(1): where the files go, $(2): an empty directory that has them until then, $(3): the commands
define all_or_none
	@rm -rf "$(2)" && mkdir -p "$(1)" "$(2)"
	@{ $(3) true; } || { rm -rf "$(2)"; exit 1; }
	@mv "$(2)"/* "$(1)/" && rmdir "$(2)"
	@echo "$@: PASS, the files are in $(1)"
endef

image-locks: $(BUILD)/.audit-spam slopboot $(GPU_KMODS)/load-order
	$(call all_or_none,$(LOCKS),$(BUILD)/image-locks,$(foreach image,$(LOCKED_IMAGES), \
	    $(call locked_image,write,$(image),$(BUILD)/image-locks) \
	    --name "$(SPAM_REPO_NAME)" --root-sha256 "$(SPAM_ROOT_SHA256)" &&))

locked-images: $(BUILD)/.audit-spam slopboot $(GPU_KMODS)/load-order
	$(call all_or_none,$(LOCKED_OUT),$(LOCKED_OUT).new,$(foreach image,$(LOCKED_IMAGES), \
	    $(call locked_image,build,$(image),$(LOCKS)) --out "$(LOCKED_OUT).new" &&))

run-test-locked-media: iso live-iso
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" KERNEL="$(KERNEL)" \
	    $(PYTHON) scripts/tests/locked-image-test.py "$(OVMF)"

# Every suite that boots a medium through UEFI: one CI job (D-244). They are not in
# run-tests, which must not need SlopBoot and the media tools.
run-tests-media: run-test-stage10 run-test-live run-test-locked-media
