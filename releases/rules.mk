# Where this repository gets programs from (vars.mk), read by the top Makefile after every vars.mk.

.PHONY: released-programs released-programs-test released-records-check packages \
    base-commands-test stage6-packages-test locked-image-test source-tree source-tree-test \
    source-programs source-goals net-kernel-selection-force run-test-sdk-kernel

ALL_TARGETS += $(BASE_PACKAGES_AUDITS)
KERNEL_USERS += $(if $(filter run-%,$(SOURCE_GOALS)),source-goals) run-test-sdk-kernel
IMAGE_CHECKS += released-programs-test released-records-check base-commands-test \
    stage6-packages-test locked-image-test source-tree-test

# Every make compares the programs with the lock, but writes them only when they are others, and only
# then makes what depends on them again. It stops if the lock does not have exactly these programs: a file
# in build/bin may be an old one.
released-programs:
	@$(PYTHON) -B scripts/released-programs.py $(PROGRAMS_LOCK) "$(SLOPCC_DOWNLOADS)" $(BIN) $(RELEASED)

$(RELEASED:%=$(BIN)/%): released-programs
	@:

# The components' CI made the ELF audit of these files, and the lock has their SHA-256.
$(BASE_PACKAGES_AUDITS): $(BUILD)/.audit-%: $(BIN)/%
	@touch $@

# The releases first: the test builds an image from them.
released-programs-test: released-programs
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/released-programs-test.py

# Every package in a committed image lock has a record of what it was made from (D-259). What
# the packages contain is checked by the same program without the option, from the network.
released-records-check:
	@$(PYTHON) -B scripts/released_inputs.py --records-only

# ---------------------------------------------------------------------------
# Packages, and images that are made from them

# The packages that are made here, ready to be signed (D-245).
BASE_PACKAGES := $(BUILD)/packages
packages:
	@$(PYTHON) scripts/base_packages.py $(BASE_PACKAGES)

# The same image from the same programs, packed, published, installed and taken from the
# installed profile (D-237): byte for byte the normal one.
stage6-packages-test: stage6-root-image $(BASE_PACKAGES_AUDITS) $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    $(PYTHON) scripts/tests/stage6-packages-test.py

# The same image from the packages and tools that a lock file names, and what must stop that
# build (D-250).
locked-image-test: stage6-root-image $(BASE_PACKAGES_AUDITS) $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    $(PYTHON) scripts/tests/locked-image-test.py

# No package has a command of the images' /bin in its bin/, except its own (D-243), and
# every program of an image is in one package (D-245).
base-commands-test: stage6-root-image packages $(BASE_PACKAGES_AUDITS)
	@BUILD="$(BUILD)" TREE="$(STAGE6_ROOT_TREE)" PACKAGES="$(BASE_PACKAGES)" \
	    $(PYTHON) scripts/tests/base-commands-test.py

# ---------------------------------------------------------------------------
# The tree with the sources

source-tree:
	@$(PYTHON) -B scripts/source-tree.py releases/sources.lock "$(SLOPCC_DOWNLOADS)" $(SOURCE)

# The real tree first: the last check looks at the pinned commits, which that has fetched.
source-tree-test: source-tree
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/source-tree-test.py

# `make -n` in a new checkout has no such tree yet.
in_source = +@[ ! -f $(SOURCE)/SOURCES ] || $(MAKE) --no-print-directory -C $(SOURCE) BUILD=$(SOURCE)/build

source-programs: source-tree
	$(in_source) $(TEST_PROGRAMS:%=$(SOURCE)/build/.audit-%)

$(TEST_PROGRAMS:%=$(BIN)/%): $(BIN)/%: source-programs
	@mkdir -p $(dir $@)
	@cmp -s $(SOURCE)/build/bin/$* $@ || cp $(SOURCE)/build/bin/$* $@

$(TEST_PROGRAMS:%=$(BUILD)/.audit-%): $(BUILD)/.audit-%: $(BIN)/%
	@touch $@

# slopsh's scripts for the images.
$(SLOPSH_SMOKE): source-tree
	@test -f $@

# SDK_KERNEL says whether the user gave the kernel: there KERNEL is set either way.
source-goals: source-programs
	$(in_source) KERNEL="$(abspath $(KERNEL))" \
	    SDK_KERNEL="$(if $(PINNED_KERNEL),,$(abspath $(KERNEL)))" $(SOURCE_GOALS)

$(filter-out check run-tests,$(SOURCE_GOALS)): source-goals

# Which kernel run-test-sdk boots, started here and in the tree with the sources (D-288). It runs both, so
# nothing else may run in that tree meanwhile.
run-test-sdk-kernel: source-programs
	@$(if $(PINNED_KERNEL),BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" SOURCE="$(SOURCE)" \
	    PINNED="$(PINNED_KERNEL)" $(PYTHON) -B scripts/tests/sdk-kernel-test.py,\
	    echo "run-test-sdk-kernel: SKIP: it is about the pinned kernel, and KERNEL names another one")

# ---------------------------------------------------------------------------
# The network drivers of the kernel that is booted

net-kernel-selection-force:

$(NET_KMODS)/selected-kernel: net-kernel-selection-force scripts/kernel-module.py
	@$(PYTHON) scripts/kernel-module.py --select "$(KERNEL)" $(NET_KMODS) $(NET_MODULES)

$(NET_KMODS)/load-order: scripts/kernel-module.py scripts/kernel-version.py \
                         $(NET_KMODS)/selected-kernel $(wildcard $(KERNEL))
	@$(BUILD_STEP) $(LOGS)/kmods-net.log \
	    $(PYTHON) scripts/kernel-module.py "$(KERNEL)" $(NET_KMODS) $(NET_MODULES)
