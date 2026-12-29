# Rules of stage10, read by the top Makefile after every vars.mk.

.PHONY: image iso stage10-test slopboot slopboot-pin-test live-iso run-test-live \
    run-test-stage10 run-tests-media image-locks locked-images run-test-locked-media \
    run-test-medium released-programs released-programs-test

CHECK_TARGETS += stage10-test released-programs-test

stage10-test: $(SLOPSETUP_AUDIT) slopboot-pin-test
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

image: $(SLOPSETUP_AUDIT) $(STAGE10_BASE)
	$(STAGE10_BUILD) image

# The installer (D-284) with the packages of this tree, signed with keys made for it: only for a virtual
# machine. The real one is built from the packages of `core`, by locked-images.
iso: slopboot packages $(MEDIUM_NEEDS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PROGRAMS="$(MEDIUM_PROGRAMS)" \
	    $(PYTHON) -B scripts/tests/tree_installer.py "$(BUILD)"

live-iso: $(STAGE10_BASE) slopgfx login-verify $(GPU_KMODS)/load-order
	$(STAGE10_BUILD) live

run-test-live: live-iso
	$(PYTHON) scripts/tests/live-iso-test.py "$(BUILD)" "$(OVMF)"

run-test-stage10: image
	$(PYTHON) scripts/tests/stage10-test.py "$(BUILD)" "$(OVMF)"

# The media from exactly the packages, kernel, loader and tools that $(LOCKS)/IMAGE.lock
# names, in $(LOCKED_OUT) (D-250). Only the first target takes the newest packages, and only
# the first writes a lock. SPAM_REPO is a directory or URL, SPAM_CA the CA file for https.
# SPAM_METADATA is what `admin.py medium core FILE` of Slopinux/spam-tools signed for the installer.
#   make image-locks SPAM_REPO=REPO SPAM_REPO_NAME=core SPAM_ROOT_SHA256=HEX SPAM_METADATA=FILE [SPAM_CA=FILE]
#   make locked-images SPAM_REPO=REPO SPAM_METADATA=FILE [SPAM_CA=FILE]
# locked_set.py replaces the old files only when all three are right: never a mixed set.
image-locks: $(MEDIUM_NEEDS) slopboot $(GPU_KMODS)/load-order
	@$(call locked_set,write "$(LOCKS)") --name "$(SPAM_REPO_NAME)" \
	    --root-sha256 "$(SPAM_ROOT_SHA256)"
	@echo "$@: PASS, the files are in $(LOCKS)"

locked-images: $(MEDIUM_NEEDS) slopboot $(GPU_KMODS)/load-order
	@$(call locked_set,build --locks "$(LOCKS)" "$(LOCKED_OUT)")
	@echo "$@: PASS, the files are in $(LOCKED_OUT)"

run-test-locked-media: image live-iso packages $(MEDIUM_NEEDS)
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" KERNEL="$(KERNEL)" PROGRAMS="$(MEDIUM_PROGRAMS)" \
	    $(PYTHON) scripts/tests/locked-image-test.py "$(OVMF)"

# The programs of the releases that stage10/programs.lock names, in $(RELEASED_PROGRAMS) (D-286).
released-programs:
	@$(PYTHON) -B scripts/released-programs.py stage10/programs.lock "$(SLOPCC_DOWNLOADS)" \
	    "$(RELEASED_PROGRAMS)"

released-programs-test:
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/released-programs-test.py

# The installer (D-284).
run-test-medium: slopboot packages $(MEDIUM_NEEDS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PROGRAMS="$(MEDIUM_PROGRAMS)" \
	    $(PYTHON) -B scripts/tests/medium-test.py "$(OVMF)"

# Every suite that boots a medium through UEFI: one CI job (D-244). They are not in
# run-tests, which must not need SlopBoot and the media tools.
run-tests-media: run-test-stage10 run-test-live run-test-locked-media run-test-medium
