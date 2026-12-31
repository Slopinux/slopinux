# What this repository builds from the components' sources, and the tests of it: the test programs, the
# UBSan builds and their images, and the SDK (D-287). The top Makefile reads it only in the tree that
# `make source-tree` writes, after every vars.mk.

.PHONY: toolchain-check analyze analyze-test object-deps-test run-tests-order-test \
    component-limits-test component-selectors-test ubsan-components initramfs-test repro-check \
    console-image-test stage6-root-image-ubsan run-test-stage6-system-ubsan stage6-disk-test \
    login-ubsan-initramfs run-login-ubsan run-test-login-ubsan slopinit-ubsan-initramfs \
    run-test-slopinit-ubsan elf-audit-test clippy-toolchain-probe-rust clippy journal-chain-test \
    journal-chain-test-ubsan sdk sdk-archive sdk-test run-test-sdk run-recipe-test release-test \
    released-inputs-test

# Stage 6 criterion 8: UBSan trap builds of the remaining runtime components. Each
# component object is compiled with UBSAN_FLAGS and linked against the UBSan sloplibc and
# the original _start. The production binaries are exercised by the host suites where
# their success path works unprivileged, and by the UBSan QEMU images where it
# needs root. The test builds are instrumented too so the full passwd/slopuser code runs
# on the host.
UBSAN_COMPONENT_AUDITS := $(SLOPINIT_UBSAN_AUDIT) $(SLOPCTL_UBSAN_AUDIT) \
                          $(SLOPLOGD_UBSAN_AUDIT) $(SLOPBOX_UBSAN_AUDIT) \
                          $(SLOPUSER_UBSAN_AUDITS) $(SLOPGFX_UBSAN_AUDIT) \
                          $(SLOPGFX_TEST_UBSAN_AUDIT)
ALL_TARGETS += $(UBSAN_COMPONENT_AUDITS)

# ubsan-trap-run is sloplibc's, but here it also checks the other components' UBSan builds.
SOURCE_CHECKS += all check-parts-test toolchain-check ubsan-components ubsan-trap-run journal-chain-test \
    journal-chain-test-ubsan analyze analyze-test object-deps-test run-test-images-test \
    run-tests-order-test component-limits-test component-selectors-test initramfs-test \
    console-image-test repro-check elf-audit-test sdk-test run-recipe-test release-test \
    released-inputs-test
SOURCE_SUITES += run-test-stage6-system-ubsan run-test-login-ubsan run-test-slopinit-ubsan run-test-sdk

clippy-toolchain-probe-rust:
	@mkdir -p $(BUILD)/test/clippy/toolchain-probe-rust
	@$(BUILD_STEP) $(LOGS)/clippy-toolchain-probe-rust.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type bin \
	    --out-dir $(BUILD)/test/clippy/toolchain-probe-rust --emit=metadata \
	    tests/toolchain/probe-rust.rs
CLIPPY_TARGETS += clippy-toolchain-probe-rust
CLIPPY_ROOTS += tests/toolchain/probe-rust.rs

clippy: $(CLIPPY_TARGETS)
	@echo "clippy: PASS ($(words $(CLIPPY_TARGETS)) crates)"

# ---------------------------------------------------------------------------
# Stage 6 criterion 8: UBSan trap builds of slopinit, slopctl, sloplogd, slopbox,
# slopuser, login, login-verify and passwd (plus the passwd/slopuser test builds so the full code runs
# on the host). The probes in ubsan-trap-test.sh check every *-ubsan binary for traps and
# for a UBSan library in its linker map.

# slopuser/rules.mk has the rule for its own, which must also have no test hook (D-083).
$(filter-out $(SLOPUSER_UBSAN_AUDITS),$(UBSAN_COMPONENT_AUDITS)): \
    $(BUILD)/.audit-%-ubsan: $(BIN)/%-ubsan scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*-ubsan.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "$*-ubsan: audited"

ubsan-components: $(UBSAN_COMPONENT_AUDITS)

# ---------------------------------------------------------------------------
# Stage 6 #1: the program of the ext4 persistence probe

$(OBJ)/tests/stage6/%.o: tests/stage6/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-stage6-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(STAGE6_DISK_TEST): $(STAGE6_DISK_TEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-stage6-disk-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(STAGE6_DISK_TEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(STAGE6_DISK_TEST_AUDIT): $(STAGE6_DISK_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-stage6-disk-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(STAGE6_DISK_TEST).map $(STAGE6_DISK_TEST)
	@touch $@
	@echo "stage6-disk-test: audited"

stage6-disk-test: $(STAGE6_DISK_TEST_AUDIT)

# ---------------------------------------------------------------------------
# The test programs of login-images/ and slopinit-selftest/

$(OBJ)/tests/login-images/%.o: tests/login-images/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-login-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(LOGIN_SURVIVOR): $(LOGIN_SURVIVOR_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-tty-survivor.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(LOGIN_SURVIVOR_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(PASSWD_LOCK_PROBE): $(PASSWD_LOCK_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-lock-probe.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_LOCK_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGIN_SURVIVOR_AUDIT) $(PASSWD_LOCK_PROBE_AUDIT): $(BUILD)/.audit-%: $(BIN)/% scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "$*: audited"

# control-messages.h is slopinit's.
analyze: private CFLAGS += -Itests/slopinit
$(OBJ)/tests/slopinit-selftest/%.o: tests/slopinit-selftest/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopinit-selftest-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Itests/slopinit -c -o $@ $<

$(SLOPINIT_SELFTEST): $(SLOPINIT_SELFTEST_OBJ) $(SLOPINIT_CONTROL_MESSAGES) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit-selftest.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPINIT_SELFTEST_OBJ) $(SLOPINIT_CONTROL_MESSAGES) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPINIT_SELFTEST_AUDIT): $(SLOPINIT_SELFTEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopinit-selftest.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPINIT_SELFTEST).map $(SLOPINIT_SELFTEST)
	@touch $@
	@echo "slopinit-selftest: audited"

$(SLOPINIT_SERVICE): $(SLOPINIT_SERVICE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit-test-service.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPINIT_SERVICE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPINIT_SERVICE_AUDIT): $(SLOPINIT_SERVICE)
	@$(BUILD_STEP) $(LOGS)/audit-slopinit-test-service.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPINIT_SERVICE).map $(SLOPINIT_SERVICE)
	@touch $@
	@echo "slopinit-test-service: audited"

# ---------------------------------------------------------------------------
# The images with the UBSan builds

$(UBSAN_BIN_STAMP): $(UBSAN_COMPONENT_AUDITS) $(SLOPSH_UBSAN_AUDITS) \
                    $(SLOPLOG_AUDIT) $(GETTY_AUDIT) $(SLOPINIT_SELFTEST_AUDIT) \
                    $(SLOPINIT_SERVICE_AUDIT) $(TEST_JOURNAL_RECORD_AUDIT) \
                    $(TEST_CRASH_WRITER_AUDIT)
	@rm -rf $(UBSAN_BIN)
	@mkdir -p $(UBSAN_BIN)
	@ln -s $(SLOPINIT_UBSAN) $(UBSAN_BIN)/slopinit
	@ln -s $(SLOPCTL_UBSAN) $(UBSAN_BIN)/slopctl
	@ln -s $(SLOPLOGD_UBSAN) $(UBSAN_BIN)/sloplogd
	@ln -s $(SLOPLOG) $(UBSAN_BIN)/sloplog
	@ln -s $(SLOPBOX_UBSAN) $(UBSAN_BIN)/slopbox
	@ln -s $(SLOPSH_UBSAN) $(UBSAN_BIN)/slopsh
	@ln -s $(GETTY) $(UBSAN_BIN)/getty
	@ln -s $(LOGIN_UBSAN) $(UBSAN_BIN)/login
	@ln -s $(LOGIN_VERIFY_UBSAN) $(UBSAN_BIN)/login-verify
	@ln -s $(PASSWD_UBSAN) $(UBSAN_BIN)/passwd
	@ln -s $(SLOPUSER_UBSAN) $(UBSAN_BIN)/slopuser
	@ln -s $(SLOPINIT_SELFTEST) $(UBSAN_BIN)/slopinit-selftest
	@ln -s $(SLOPINIT_SERVICE) $(UBSAN_BIN)/slopinit-test-service
	@ln -s $(TEST_JOURNAL_RECORD) $(UBSAN_BIN)/test-journal-record
	@ln -s $(TEST_CRASH_WRITER) $(UBSAN_BIN)/test-crash-writer
	@touch $@

stage6-root-image-ubsan: $(UBSAN_BIN_STAMP) $(STAGE6_ROOT_SOURCES)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    $(PYTHON) scripts/stage10.py stage6 $(UBSAN_BIN) \
	    $(STAGE6_ROOT_IMAGE_UBSAN) $(STAGE6_ROOT_TREE_UBSAN)

run-test-stage6-system-ubsan: stage6-root-image-ubsan
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-system-ubsan: KERNEL is not set (make run-test-stage6-system-ubsan KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE_UBSAN)" \
	    TIMEOUT="$(call qemu_timeout,270)" LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),70)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),70)" \
	    LABEL="Stage 6 #9 two-boot system integration (UBSan binaries)" \
	    $(PYTHON) scripts/tests/stage6-system-test.py

# Stage 6 criterion 8: the slopinit and login images rebuilt with the UBSan binaries.
slopinit-ubsan-initramfs: $(SLOPINIT_UBSAN_INITRAMFS)

$(SLOPINIT_UBSAN_INITRAMFS): $(UBSAN_BIN_STAMP) $(SLOPSH_SMOKE) \
                             scripts/make-slopinit-initramfs.sh $(SLOPINIT_IDENTITY) \
                             scripts/mkcpio.py \
                             $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                             $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(UBSAN_BIN) $(SLOPINIT_CONFIG) \
	    $@ $(ROOTFS_SLOPINIT_UBSAN)

run-test-slopinit-ubsan: $(SLOPINIT_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_UBSAN_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit UBSan)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    scripts/run-qemu.sh test

login-ubsan-initramfs: $(LOGIN_UBSAN_INITRAMFS)

$(LOGIN_UBSAN_INITRAMFS): $(UBSAN_BIN_STAMP) $(SLOPSH_SMOKE) \
                          scripts/make-slopinit-initramfs.sh scripts/mkcpio.py \
                          $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                          $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                          $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-login-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=login-verify SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(UBSAN_BIN) $(LOGIN_CONFIG) \
	    $@ $(ROOTFS_LOGIN_UBSAN)

# The console-login image with the UBSan binaries. Its own target: run-login's recipe
# sets INITRAMFS itself, so an inherited INITRAMFS cannot select this image (#101).
run-login-ubsan: $(LOGIN_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(LOGIN_UBSAN_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
	    scripts/run-qemu.sh run

run-test-login-ubsan: $(LOGIN_UBSAN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login-ubsan: KERNEL is not set (make run-test-login-ubsan KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(LOGIN_UBSAN_INITRAMFS)" \
	    RUN_TARGET=run-login-ubsan \
	    TIMEOUT="$(call qemu_timeout,660)" LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),70)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),70)" \
	    LABEL="UBSan console login on ttyS0 (make run-test-login-ubsan)" \
	    $(PYTHON) scripts/tests/login-console-test.py "$(MAKE_COMMAND)"

# ---------------------------------------------------------------------------
# Stage 0 toolchain probe (kept as a regression check for the flags)

$(OBJ)/toolchain-probe/%.o: tests/toolchain/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-probe-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(OBJ)/toolchain-probe/start.o: tests/toolchain/start.S
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-probe-start.o.log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(PROBE): $(PROBE_OBJS)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-$(notdir $@).log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $(PROBE_OBJS)

# The Rust probe uses nothing but core (no sloplibc): it checks the production
# rustc and linker flags on their own, and the audit's self-test builds variants of it.
$(PROBE_RUST): tests/toolchain/probe-rust.rs
	@mkdir -p $(dir $@) $(OBJ)/toolchain-probe-rust
	@$(BUILD_STEP) $(LOGS)/rustc-toolchain-probe-rust.log \
	    $(RUSTC) $(RUSTFLAGS) $(RUSTLINK) --out-dir $(OBJ)/toolchain-probe-rust \
	    -C link-arg=-Map=$@.map --emit=link=$@ $<

toolchain-check: $(PROBE) $(PROBE_RUST)
	@$(BUILD_STEP) $(LOGS)/audit-$(notdir $(PROBE)).log \
	    $(PYTHON) scripts/elf-audit.py --map $(PROBE).map $(PROBE)
	@$(BUILD_STEP) $(LOGS)/run-$(notdir $(PROBE)).log $(PROBE)
	@$(BUILD_STEP) $(LOGS)/audit-$(notdir $(PROBE_RUST)).log \
	    $(RUST_AUDIT) --map $(PROBE_RUST).map $(PROBE_RUST)
	@$(BUILD_STEP) $(LOGS)/run-$(notdir $(PROBE_RUST)).log $(PROBE_RUST)
	@echo "toolchain-check: PASS (clean, audited, runs on host)"

# ---------------------------------------------------------------------------
# The SDK (D-238): what a component needs to build and test without this repository. Always
# written again, so that a header removed here does not stay in it.

sdk: $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(SLOPCRYPTO_LIB) $(SDK_SPAM_AUDIT) $(SDK_IMAGE) \
     $(SDK_TEST_FILES)
	@$(PYTHON) scripts/make-sdk.py $(BUILD)/sdk $(SLOPLIBC_START) $(SLOPLIBC_LIB) \
	    $(SLOPCRYPTO_LIB) $(SDK_SPAM) $(SDK_IMAGE) $(SDK_TEST_FILES)

# The SDK as one versioned archive, which the components' repositories pin (D-240).
sdk-archive: sdk
	@$(PYTHON) scripts/make-sdk-archive.py $(BUILD)/sdk $(SDK_ARCHIVE)

# The system in which a component's boot test runs (D-240).
$(SDK_IMAGE): $(SDK_IMAGE_PROGRAMS:%=$(BUILD)/.audit-%) scripts/make-sdk-image.py \
              scripts/mkcpio.py Makefile $(shell find config/slop/sdk-image | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/sdk-image.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    $(PYTHON) scripts/make-sdk-image.py $(BIN) $@ $(SDK_IMAGE_PROGRAMS)

# The ordinary build of the components that build with the SDK.
SDK_TEST_COMPONENTS := $(LIBDIR)/start.o $(SLOPLIBC_LIB) $(SLOPLIBC_UBSAN_LIB) $(SLOPLIBC_RLIB) \
    $(SLOPHELLO_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
    $(SLOPNET_AUDIT) $(SLOPGFX_AUDIT) $(SLOPCRYPTO_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
    $(SLOPCRYPTO_RLIB) $(SLOPTLS_RLIB) $(BUILD)/.audit-spam \
    $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) $(SLOPLOG_AUDIT) \
    $(TEST_JOURNAL_RECORD_AUDIT) $(TEST_CRASH_WRITER_AUDIT) \
    $(SLOPSETUP_AUDIT) \
    $(GETTY_AUDIT) $(LOGIN_AUDIT) $(LOGIN_VERIFY_AUDIT) $(PASSWD_AUDIT) $(SLOPUSER_AUDIT)

# One component at a time built from its own directory and the SDK: the same bytes.
sdk-test: sdk-archive $(SDK_TEST_COMPONENTS) \
          $(SDK_TEST_PROGRAMS:%=$(BUILD)/.audit-%)
	@BUILD="$(BUILD)" SDK_SPAM="$(SDK_SPAM)" ARCHIVE="$(SDK_ARCHIVE)" MAKE="$(MAKE_COMMAND)" \
	    CC="$(CC)" LD="$(LD)" PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" $(PYTHON) scripts/tests/sdk-test.py

# The components' own repositories at the pinned commits, with the SDK that is made here (D-249, D-287).
# slopsh and the pinned slopcc build the release's recipe. The one of slopsh also runs slopsh-test, so
# it needs a quiet machine, and it builds, so nothing runs beside it.
REPOSITORY_TESTS := $(patsubst %,repository-test-%,$(filter-out slopauth,$(SOURCE_COMPONENTS)))
SOURCE_CHECKS_LAST := repository-test-slopsh
SOURCE_CHECKS += $(filter-out $(SOURCE_CHECKS_LAST),$(REPOSITORY_TESTS))
.PHONY: repository-tests $(REPOSITORY_TESTS)
$(REPOSITORY_TESTS): repository-test-%: sdk-archive $(SDK_TEST_COMPONENTS) \
        $(SLOPCC_PACKAGES)/SHA256SUMS
	@BUILD="$(BUILD)" ARCHIVE="$(SDK_ARCHIVE)" MAKE="$(MAKE_COMMAND)" CC="$(CC)" LD="$(LD)" \
	    PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" \
	    $(PYTHON) -B scripts/tests/component-repository-test.py $*

# The test programs of the libraries are compared too, linked with the library that is built there (D-260).
repository-test-sloplibc: $(LIBC_TEST_AUDIT) $(LIBC_TEST_UBSAN_AUDIT) $(RUST_TEST_AUDIT)
repository-test-slopcrypto: slopcrypto-test $(BUILD)/.audit-slopcrypto-rust-test \
    $(BUILD)/.audit-sloptls-trace

repository-tests: $(filter-out $(SOURCE_CHECKS_LAST),$(REPOSITORY_TESTS)) .WAIT $(SOURCE_CHECKS_LAST)
	@echo "repository-tests: PASS"

# The script in the SDK that runs a library's recipe (D-280).
run-recipe-test: sdk
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/run-recipe-test.py

# Boot tests as a component's repository runs them, and what must make them fail (D-240). Without a
# TIMEOUT or a KERNEL here, each has the one of its repository: the SDK's kernel.lock names the kernel (D-288).
# The make of the images sets SDK_KERNEL, because it gives every suite here its own kernel as KERNEL.
SDK_KERNEL = $(if $(PINNED_KERNEL),,$(KERNEL))
run-test-sdk: sdk-archive
	@BUILD="$(BUILD)" ARCHIVE="$(SDK_ARCHIVE)" MAKE="$(MAKE_COMMAND)" CC="$(CC)" LD="$(LD)" \
	    PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" KERNEL="$(SDK_KERNEL)" \
	    TIMEOUT="$(call qemu_timeout,)" $(PYTHON) scripts/tests/sdk-boot-test.py

# The check of what the released packages were made from (D-259), in small repositories.
released-inputs-test:
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/released-inputs-test.py

# A trial release of slophello with scripts/release.py, in copies of a repository of its own
# (D-241).
release-test: $(SLOPHELLO_AUDIT) $(BUILD)/.audit-spam $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) -B scripts/tests/release-test.py

# ---------------------------------------------------------------------------
# Tests

# The other components' UBSan builds, which ubsan-trap-run checks beside sloplibc's own: every
# *-ubsan program in build/bin, and these files.
ubsan-trap-run: $(SLOPCRYPTO_TEST_UBSAN_AUDIT) $(SLOPSH_UBSAN_AUDITS) $(UBSAN_COMPONENT_AUDITS) \
                $(BUILD)/.audit-sloptls-test-ubsan $(BUILD)/.audit-sloptls-trace-ubsan \
                $(BUILD)/.audit-spam-https-test-ubsan $(SLOPNET_PARSER_TEST_AUDIT)
UBSAN_TRAP_FILES := $(SLOPNET_PARSER_TEST) $(SLOPCRYPTO_UBSAN_LIB) $(SLOPAUTH_UBSAN_LIB)

# The programs of other components that slopsh's host suites run.
slopsh-test-tools: $(SLOPBOX_AUDIT) $(BUILD)/.audit-spam

initramfs-test: $(INITRAMFS) $(LIBC_TEST_INITRAMFS) $(LIBC_TEST_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" scripts/tests/initramfs-test.sh

# The console suites through their real make targets, using a fake QEMU (#101).
console-image-test: $(LOGIN_INITRAMFS) $(LOGIN_UBSAN_INITRAMFS) $(LOGIN_SURVIVOR_INITRAMFS) \
                    $(SLOPSH_INITRAMFS) $(VGA_LOGIN_INITRAMFS) $(VGA_INITRAMFS)
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" scripts/tests/console-image-test.sh

repro-check:
	@BUILD="$(BUILD)" scripts/tests/repro-test.sh

analyze: clippy
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" CLIPPY_ROOTS="$(CLIPPY_ROOTS)" \
	    scripts/analyze.sh

analyze-test:
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" \
	    scripts/tests/analyze-test.sh

# The limits of the component suites, for GCC's build and slopcc's (Stage 8 #14j, D-149).
component-limits-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/component-limits-test.py "$(MAKE_COMMAND)"

# Whitespace-only build/archive selectors of the component suites must fail (#392).
component-selectors-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/component-selectors-test.py

# run-tests runs the slopcc build's QEMU suites after the default build's (Stage 8 #14j).
run-tests-order-test:
	@$(PYTHON) scripts/tests/run-tests-order-test.py "$(MAKE_COMMAND)"

# Every C and assembly object's dependency file must be read, or a header change
# leaves the object stale (make's own database and a dry run; builds nothing).
object-deps-test:
	@$(PYTHON) scripts/tests/object-deps-test.py "$(MAKE_COMMAND)"

# The programs of three repositories on this host: slopinit's side of the journal in logfwd-test,
# sloplogd and sloplog (D-273).
journal-chain-test: $(LOGFWD_TEST_AUDIT) $(SLOPLOGD_AUDIT) $(SLOPLOG_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/journal-chain-test.py

journal-chain-test-ubsan: $(LOGFWD_TEST_AUDIT) $(SLOPLOGD_UBSAN_AUDIT) $(SLOPLOG_AUDIT)
	@BUILD="$(BUILD)" SLOPLOG_LOGD="$(SLOPLOGD_UBSAN)" $(PYTHON) scripts/tests/journal-chain-test.py

elf-audit-test: all toolchain-check
	@BUILD="$(BUILD)" CC="$(CC)" PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" \
	    RUST_SYSROOT="$(RUST_SYSROOT)" PROBE_RUSTFLAGS="$(RUSTFLAGS) $(RUSTLINK)" \
	    scripts/tests/elf-audit-test.sh

# Header dependencies generated by -MMD. make object-deps-test fails for a C or assembly
# object whose .d file is not read here or in another rules.mk.
-include $(PROBE_OBJS:.o=.d) $(STAGE6_DISK_TEST_OBJ:.o=.d) $(LOGIN_SURVIVOR_OBJ:.o=.d) \
    $(PASSWD_LOCK_PROBE_OBJ:.o=.d) $(SLOPINIT_SELFTEST_OBJ:.o=.d) $(SLOPINIT_SERVICE_OBJ:.o=.d)

# ---------------------------------------------------------------------------
# The Stage 1 image: slophello alone, as /init. `make run-test` boots it and `make run-slophello` shows it.
.PHONY: initramfs run-slophello run-test
SOURCE_SUITES += run-test

initramfs: $(INITRAMFS)

$(INITRAMFS): $(SLOPHELLO_AUDIT) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-slophello.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(SLOPHELLO) $@ $(ROOTFS)

run-slophello: $(INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(INITRAMFS)" \
	    QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= scripts/run-qemu.sh run

run-test: $(INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slophello)" scripts/run-qemu.sh test
