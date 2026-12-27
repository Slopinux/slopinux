# Rules of the slopcc build (vars.mk), read by the top Makefile after every vars.mk.

.PHONY: slopcc-pin-test slopcc-pinned-test slopsh-spam-path-test slopsh-left-out-test slopcc-libc-stage2 slopcc-libc \
    slopcc-libc-test slopcc-libc-compare slopcc-build-check-test slopcc-libc-compare-test \
    slopcc-libc-repro slopcc-libc-initramfs run-test-libc-slopcc \
    run-test-libc-slopcc-debug slopcc-components slopcc-components-test \
    slopcc-components-images slopcc-libc-opt slopcc-slopsh-opt-test slophello-test-slopcc \
    thread-fault-test-slopcc slopbox-test-slopcc slopsh-test-slopcc \
    sloplogd-test-slopcc sloplog-test-slopcc journal-chain-test-slopcc \
    slopctl-test-slopcc slopctl-test-ubsan-slopcc \
    slopinit-test-slopcc logfwd-test-slopcc journal-fuzz-slopcc \
    slopcrypto-test-slopcc slopuser-test-slopcc slopuser-auth-test-slopcc \
    passwd-test-slopcc slopnet-test-slopcc slopnet-unit-slopcc slopnet-fuzz-slopcc \
    resolv-unit-slopcc resolv-fuzz-slopcc resolv-host-test-slopcc slopgfx-test-slopcc \
    run-test-slopcc run-test-slopinit-slopcc run-login-slopcc run-test-login-slopcc \
    run-test-slopnet-slopcc run-test-stage6-system-slopcc slopcc-components-ubsan-test \
    ubsan-trap-slopcc libc-test-ubsan-slopcc slopcc-components-ubsan-images \
    run-test-libc-ubsan-slopcc run-test-slopinit-ubsan-slopcc run-login-ubsan-slopcc \
    run-test-login-ubsan-slopcc run-test-stage6-system-ubsan-slopcc \
    malloc-debug-ubsan-slopcc sloplogd-test-ubsan-slopcc journal-chain-test-ubsan-slopcc \
    slopbox-test-ubsan-slopcc \
    slopsh-test-ubsan-slopcc slopuser-test-ubsan-slopcc passwd-test-ubsan-slopcc \
    slopuser-auth-test-ubsan-slopcc slopcrypto-test-ubsan-slopcc journal-fuzz-ubsan-slopcc \
    slopgfx-test-ubsan-slopcc slopsh-fuzz-ubsan-slopcc userdb-fuzz-ubsan-slopcc \
    config-fuzz-ubsan-slopcc slopcc-package-initramfs run-test-slopcc-package recipe-compiler-test

CHECK_TARGETS += slopcc-pin-test slopcc-pinned-test recipe-compiler-test slopsh-spam-path-test \
    slopsh-left-out-test slopcc-libc slopcc-libc-test \
    slopcc-libc-compare slopcc-build-check-test slopcc-libc-compare-test slopcc-libc-repro \
    slopcc-libc-stage2
SLOPCC_QEMU_SUITES += run-test-libc-slopcc run-test-libc-slopcc-debug run-test-slopcc \
    run-test-slopinit-slopcc run-test-login-slopcc run-test-slopnet-slopcc \
    run-test-stage6-system-slopcc run-test-libc-ubsan-slopcc \
    run-test-slopinit-ubsan-slopcc run-test-login-ubsan-slopcc \
    run-test-stage6-system-ubsan-slopcc run-test-slopcc-package

# libc-test of the slopcc build (14i, D-145): sloplibc and the test built, assembled,
# archived and linked by slopcc, slopas, sloparc and slopld; default and debug allocator.
# slopcc does not optimise, so its build's suites have deadlines of their own where D-081's
# rule needs longer ones (README §17); the default build's suites keep theirs.
run-test-libc-slopcc: $(SLOPCC_LIBC_TEST_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LIBC_TEST_INITRAMFS)" TIMEOUT="$(call qemu_timeout,90)" \
	    QEMU_SMP=2 \
	    LABEL="QEMU boot (libc-test, slopcc build)" BANNER="libc-test: PASS" \
	    $(SCRIPTS)/run-qemu.sh test

run-test-libc-slopcc-debug: $(SLOPCC_LIBC_TEST_DEBUG_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LIBC_TEST_DEBUG_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,870)" QEMU_SMP=2 \
	    LABEL="QEMU boot (libc-test-debug, slopcc build)" BANNER="libc-test: PASS" \
	    $(SCRIPTS)/run-qemu.sh test

# 14j (D-149): the GCC suites' QEMU boots on images of the slopcc build (README §17).
run-test-slopcc: $(SLOPCC_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPCC_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" LABEL="QEMU boot (slophello, slopcc build)" scripts/run-qemu.sh test

run-test-slopinit-slopcc: $(SLOPCC_SLOPINIT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_SLOPINIT_INITRAMFS)" TIMEOUT="$(call qemu_timeout,150)" \
	    LABEL="QEMU boot (slopinit, slopcc build)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    scripts/run-qemu.sh test

# The console-login image of the slopcc build; its own target, as run-login-ubsan (#101).
run-login-slopcc: $(SLOPCC_LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LOGIN_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
	    scripts/run-qemu.sh run

run-test-login-slopcc: $(SLOPCC_LOGIN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login-slopcc: KERNEL is not set (make run-test-login-slopcc KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(SLOPCC_LOGIN_INITRAMFS)" \
	    RUN_TARGET=run-login-slopcc TIMEOUT="$(call qemu_timeout,3480)" \
	    LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),360)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),360)" \
	    LABEL="console login on ttyS0, slopcc build (make run-test-login-slopcc)" \
	    $(PYTHON) scripts/tests/login-console-test.py "$(MAKE_COMMAND)"

run-test-slopnet-slopcc: $(SLOPCC_SLOPNET_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_SLOPNET_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    RUN_QEMU="$(SCRIPTS)/run-qemu.sh" LABEL="QEMU boot (slopnet, slopcc build)" \
	    $(PYTHON) scripts/tests/slopnet-qemu-test.py

run-test-stage6-system-slopcc: $(SLOPCC_STAGE6_ROOT_IMAGE)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-system-slopcc: KERNEL is not set (make run-test-stage6-system-slopcc KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(SLOPCC_STAGE6_ROOT_IMAGE)" \
	    TIMEOUT="$(call qemu_timeout,1980)" \
	    LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),360)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),360)" \
	    LABEL="Stage 6 #9 two-boot system integration (slopcc build)" \
	    $(PYTHON) scripts/tests/stage6-system-test.py

# The UBSan QEMU suites of the slopcc build (14k, D-150): the GCC build's four UBSan
# suites on images of the slopcc build's UBSan programs, with deadlines of their own by
# D-081's rule (README §16; run-test-images-test pins both).
run-test-libc-ubsan-slopcc: $(SLOPCC_LIBC_TEST_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LIBC_TEST_UBSAN_INITRAMFS)" TIMEOUT="$(call qemu_timeout,90)" QEMU_SMP=2 \
	    LABEL="QEMU boot (libc-test-ubsan, slopcc build)" BANNER="libc-test: PASS" \
	    $(SCRIPTS)/run-qemu.sh test

run-test-slopinit-ubsan-slopcc: $(SLOPCC_SLOPINIT_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_SLOPINIT_UBSAN_INITRAMFS)" TIMEOUT="$(call qemu_timeout,150)" \
	    LABEL="QEMU boot (slopinit UBSan, slopcc build)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    scripts/run-qemu.sh test

# The UBSan console-login image of the slopcc build; its own target, as run-login-ubsan.
run-login-ubsan-slopcc: $(SLOPCC_LOGIN_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LOGIN_UBSAN_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
	    scripts/run-qemu.sh run

run-test-login-ubsan-slopcc: $(SLOPCC_LOGIN_UBSAN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login-ubsan-slopcc: KERNEL is not set (make run-test-login-ubsan-slopcc KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(SLOPCC_LOGIN_UBSAN_INITRAMFS)" \
	    RUN_TARGET=run-login-ubsan-slopcc \
	    TIMEOUT="$(call qemu_timeout,3990)" LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),375)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),375)" \
	    LABEL="UBSan console login on ttyS0, slopcc build (make run-test-login-ubsan-slopcc)" \
	    $(PYTHON) scripts/tests/login-console-test.py "$(MAKE_COMMAND)"

run-test-stage6-system-ubsan-slopcc: $(SLOPCC_STAGE6_ROOT_IMAGE_UBSAN)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-system-ubsan-slopcc: KERNEL is not set (make run-test-stage6-system-ubsan-slopcc KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(SLOPCC_STAGE6_ROOT_IMAGE_UBSAN)" \
	    TIMEOUT="$(call qemu_timeout,2040)" LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),375)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),375)" \
	    LABEL="Stage 6 #9 two-boot system integration (UBSan binaries, slopcc build)" \
	    $(PYTHON) scripts/tests/stage6-system-test.py

# SLOPSH_LEFT_OUT applies only to D-149's three small-stack tests on the unoptimised
# slopcc build; another test, another build or an empty selection is refused (#393).
slopsh-left-out-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/slopsh-left-out-test.py "$(MAKE)"

# The slopcc slopsh suites' SLOPSH_SPAM is absolute even with a relative BUILD (issue #394).
slopsh-spam-path-test:
	@$(PYTHON) scripts/tests/slopsh-spam-path-test.py "$(MAKE)"

# The slopcc build of sloplibc and libc-test (14i, D-145, README §15) and of every other
# C component (14j, D-149, README §17; variables SLOPB_*):
# scripts/slopcc-libc.mk run and checked by scripts/slopcc-build.py, which writes
# SLOPB_STAMP (SLOPB/.built, the hashes of the checked files) only when the check passes.
$(SLOPB_STAMP): $(SLOPB_TOOLS_READY) $(SLOPB_TOOLS_RECORD) \
                $(SLOPB_SRCS) $(SLOPB_HEADERS) $(BUILD_FILES) \
                scripts/slopcc-libc.mk scripts/slopcc-build.py scripts/slopcc-record.sh
	@$(PYTHON) scripts/slopcc-build.py build $(SLOPB) scripts/slopcc-libc.mk all \
	    --name slopcc-libc --sources "$(SLOPB_SRCS)" --source-dirs "$(SLOPB_SOURCE_DIRS)" \
	    --outputs "$(SLOPB_START) $(SLOPB_LIB) $(SLOPB_DEBUG_LIB) $(SLOPB_LIBC_TEST) $(SLOPB_LIBC_TEST_DEBUG) $(SLOPB_CRYPTO_LIB) $(SLOPB_AUTH_LIB) $(SLOPB_UBSAN_START) $(SLOPB_UBSAN_LIBS) $(addprefix $(SLOPB)/bin/,$(SLOPB_ALL_PROGRAMS))" \
	    $(foreach t,slopcc slopas sloparc slopld,--tool $(t)=$(SLOPB_TOOLS)/$(t)) \
	    SLOPB=$(SLOPB) SLOPB_OPT=$(SLOPB_OPT) \
	    SLOPB_CPPFLAGS="$(SLOPB_CPPFLAGS)" SLOPB_LIBC_OBJS="$(SLOPB_LIBC_OBJS)" \
	    SLOPB_LIBC_DEBUG_OBJS="$(SLOPB_LIBC_DEBUG_OBJS)" \
	    SLOPB_LIBC_TEST_OBJS="$(SLOPB_LIBC_TEST_OBJS)" \
	    SLOPB_LIBC_TEST_DEBUG_OBJS="$(SLOPB_LIBC_TEST_DEBUG_OBJS)" $(SLOPB_COMPONENT_VARS)

# Every make that uses the pinned slopcc compares it with the lock, but writes it, and so makes
# what depends on it again, only when the lock has changed.
.PHONY: slopcc-pin
$(SLOPCC_PINNED)/SHA256SUMS: slopcc-pin
	@$(PYTHON) -B scripts/slopcc-pin.py $(SLOPCC_LOCK) "$(SLOPCC_DOWNLOADS)" $(SLOPCC_PINNED)

# Compiled and linked as the recipe does it, and audited before it is packaged.
$(SLOPHELLO_PACKAGE)/build/release/SHA256SUMS: $(SLOPCC_PINNED)/SHA256SUMS slophello/slophello.c \
        LICENSE $(wildcard spam/recipes/slophello/*) scripts/release.py $(ELF_AUDIT)
	@rm -rf $(SLOPHELLO_PACKAGE)
	@mkdir -p $(SLOPHELLO_PACKAGE)
	@cp LICENSE slophello/slophello.c $(SLOPHELLO_PACKAGE)
	@slopcc=$(SLOPCC_PINNED)/packages/slopcc/payload && cd $(SLOPHELLO_PACKAGE) && \
	    $$slopcc/bin/slopcc -c -I$$slopcc/include -o slophello.o slophello.c && \
	    $$slopcc/bin/slopld -static -Map=slophello.map -o slophello $$PWD/slophello.o \
	        $$slopcc/lib/start.o $$slopcc/lib/libsloplibc.a
	@$(BUILD_STEP) $(LOGS)/audit-slophello-package.log $(PYTHON) $(ELF_AUDIT) \
	    --map $(SLOPHELLO_PACKAGE)/slophello.map $(SLOPHELLO_PACKAGE)/slophello
	@cd $(SLOPHELLO_PACKAGE) && $(PYTHON) $(CURDIR)/scripts/release.py prepare \
	    $(CURDIR)/spam/recipes/slophello $(SLOPHELLO_PACKAGE_VERSION) build/release \
	    --sources LICENSE slophello.c --programs bin/slophello=slophello

# Every make that uses SLOPB looks at the tools, but writes the record, and so makes SLOPB
# again, only when they have changed.
.PHONY: slopb-tools
$(SLOPB_TOOLS_RECORD): $(SLOPB_TOOLS_READY) slopb-tools
	@mkdir -p $(dir $@)
	@sums=$$(cd $(SLOPB_TOOLS) && sha256sum slopcc slopas sloparc slopld) && \
	    { [ "$$sums" = "$$(cat $@ 2>/dev/null)" ] || echo "$$sums" >$@; }

# The ELF audit of the two programs, outside the restricted build (it compiles nothing).
# A static pattern rule over the stamps, not a pattern rule: slopcc-diff and
# slopld-diff take every `.audit-*` target of `make -pq` as a stamp to build. The account
# tools' stamps have the rule below (14j), so they are left out here.
$(filter-out $(SLOPB_ACCOUNT_AUDITS),$(SLOPB_AUDITS)): $(BUILD)/.audit-slopb$(SLOPB_OPT)-%: \
        $(SLOPB_STAMP) $(ELF_AUDIT)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/audit-slopb$(SLOPB_OPT)-$*.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(SLOPB)/bin/$*.map $(SLOPB)/bin/$*
	@touch $@
	@echo "slopcc-libc: $*: audited"

# The account tools that go into images (14j): the audit and, as in the GCC build, no
# test-only hook in them and in the libslopauth.a they link (D-083); both outside the restricted
# build (they compile nothing).
$(SLOPB_ACCOUNT_AUDITS): $(BUILD)/.audit-slopb$(SLOPB_OPT)-%: $(SLOPB_STAMP) $(ELF_AUDIT) \
                         scripts/check-no-test-hooks.sh
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/audit-slopb$(SLOPB_OPT)-$*.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(SLOPB)/bin/$*.map $(SLOPB)/bin/$*
	@$(BUILD_STEP) $(LOGS)/test-hooks-slopb$(SLOPB_OPT)-$*.log \
	    scripts/check-no-test-hooks.sh $(SLOPB)/bin/$* \
	    $(SLOPB)/lib/libslopauth$(if $(filter %-ubsan,$*),-ubsan).a
	@touch $@
	@echo "slopcc-libc: $*: audited, no test hooks"

slopcc-libc: $(SLOPB_STAMP) $(SLOPB_AUDITS)
	@$(SLOPB_VERIFY)

# libc-test of the slopcc build on the host, as libc-test-run runs the GCC build's.
slopcc-libc-test: $(SLOPB_AUDITS)
	@$(SLOPB_VERIFY)
	@BUILD="$(BUILD)" \
	    LIBC_TEST_SUITES="slopcc=$(SLOPB_LIBC_TEST) slopcc-debug=$(SLOPB_LIBC_TEST_DEBUG)" \
	    scripts/tests/libc-test.sh

# Every object, archive and program of the slopcc build (sloplibc and libc-test since
# 14i, every other C component since 14j) against the GCC build's: slopas against GNU as
# on the same assembly, symbols and data against GCC's objects, the archives' members,
# the programs' linked members and global symbols.
slopcc-libc-compare: $(SLOPB_AUDITS) $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(SLOPLIBC_DEBUG_LIB) \
                     $(LIBC_TEST_AUDIT) $(LIBC_TEST_DEBUG_AUDIT) $(SLOPCRYPTO_LIB) $(SLOPAUTH_LIB) \
                     $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB) $(SLOPLIBC_UBSAN_DEBUG_LIB) \
                     $(SLOPCRYPTO_UBSAN_LIB) $(SLOPAUTH_UBSAN_LIB) \
                     $(addprefix $(BUILD)/.audit-,$(filter-out thread-fault,$(SLOPB_ALL_PROGRAMS))) \
                     $(THREAD_FAULT)
	@$(SLOPB_VERIFY)
	@BUILD="$(BUILD)" SLOPB="$(SLOPB)" $(PYTHON) tests/slopcc-build/libc_compare.py

# The build check against small builds that try to get other tools' code in (14i).
# SLOPCC_TOOLS in the environment names stage 2's tools (slopcc/rules.mk).
slopcc-build-check-test: $(SLOPB_TOOLS_READY)
	@BUILD="$(BUILD)" SLOPCC_TOOLS="$${SLOPCC_TOOLS:-$(SLOPB_TOOLS)}" CC="$(CC)" $(PYTHON) tests/slopcc-build/slopcc_build_check_test.py
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" $(PYTHON) tests/slopcc-build/slopcc_libc_target_test.py

# The comparison against pairs of small builds that differ in one property each (14i).
# The modules that read ELF files are copies of slopcc's (D-255): the same as long as both are
# here.
slopcc-libc-compare-test: $(SLOPB_TOOLS_READY)
	@for name in as_elf elfread linkmap; do \
	    [ ! -d tests/slopcc ] || cmp tests/slopcc/$$name.py tests/slopcc-build/$$name.py || exit 1; \
	done
	@BUILD="$(BUILD)" SLOPCC_TOOLS="$${SLOPCC_TOOLS:-$(SLOPB_TOOLS)}" CC="$(CC)" AR="$(AR)" $(PYTHON) tests/slopcc-build/libc_compare_test.py

# slopcc.lock and what is made from it, with a curl that has no network (D-278).
slopcc-pin-test: $(SLOPCC_PINNED)/SHA256SUMS
	@BUILD="$(BUILD)" PINNED="$(notdir $(SLOPCC_PINNED))" MAKE="$(MAKE_COMMAND)" \
	    $(PYTHON) -B tests/slopcc-build/pin_test.py

# The slopcc build made with the tools of the slopcc package instead of this tree's, and
# with missing and wrong ones (D-253).
slopcc-pinned-test: $(SLOPB_AUDITS) $(SLOPCC_INITRAMFS) $(SLOPCC_PACKAGES)/SHA256SUMS
	@$(SLOPB_VERIFY)
	@BUILD="$(BUILD)" IMAGE="$(SLOPCC_INITRAMFS)" MAKE="$(MAKE_COMMAND)" \
	    $(PYTHON) -B tests/slopcc-build/pinned_test.py

# The components' recipes with the slopcc package that is made here, and with older ones (D-277).
recipe-compiler-test: $(SLOPCC_PACKAGES)/SHA256SUMS $(SLOPSH_AUDIT) $(BUILD)/.audit-spam \
        $(BUILD)/.audit-spam-build-fixture
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" ARCHIVE="$(SDK_ARCHIVE)" \
	    $(PYTHON) -B tests/slopcc-build/recipe_compiler_test.py

# Two clean slopcc builds of sloplibc byte-identical; apart from repro-check and last in
# make check, so that a failure of the slopcc build hides no default-build result (14i,
# D-145 choice 13).
slopcc-libc-repro:
	@BUILD="$(BUILD)" SLOPCC_REPRO_PROGRAMS="$(sort $(SLOPB_ALL_PROGRAMS))" \
	    scripts/tests/slopcc-repro-test.sh

slopcc-libc-initramfs: $(SLOPCC_LIBC_TEST_INITRAMFS) $(SLOPCC_LIBC_TEST_DEBUG_INITRAMFS)

$(SLOPCC_LIBC_TEST_INITRAMFS): $(SLOPB_AUDITS) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-libc-test.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(SLOPB_LIBC_TEST) $@ $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-libc-test

$(SLOPCC_LIBC_TEST_DEBUG_INITRAMFS): $(SLOPB_AUDITS) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-libc-test-debug.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(SLOPB_LIBC_TEST_DEBUG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-libc-test-debug

# The whole chain inside Slopinux: the starting package in a test repository, spam build
# makes slopcc from source, slopcc is published there, and a second recipe builds slophello
# with it, which is installed and run; both results byte for byte those of slopcc-packages.
# Deadline: D-081's rule over the slowest measured TCG run (TESTING.md): 4 x 98 s -> 420 s.
SLOPCC_PACKAGE_INITRAMFS := $(BUILD)/slopcc-package-initramfs.cpio

# sloplibc's package as its own repository prepares it (D-261), with the list of files from there
# and the library of the ordinary build, which GCC compiled: split-test-sloplibc requires the two to
# be the same. And slophello from the compiler in slopcc's package with that library, which is what a
# recipe that uses both packages must give.
SLOPLIBC_PACKAGE := $(BUILD)/sloplibc-package
$(SLOPLIBC_PACKAGE)/slophello: $(LIBDIR)/start.o $(SLOPLIBC_LIB) $(SLOPCC_PACKAGES)/SHA256SUMS \
        sloplibc/repository/settings.mk sloplibc/repository/recipe/package.toml.in \
        scripts/release.py $(shell find sloplibc/include -name '*.h') slophello/slophello.c
	@rm -rf $(SLOPLIBC_PACKAGE)
	@set -e; list() { printf 'include sloplibc/repository/settings.mk\nlist:;@echo $$(%s)\n' $$1 | \
	        env -u MAKEFLAGS $(MAKE_COMMAND) -s -f - list | \
	        sed 's|=build/|=$(patsubst $(CURDIR)/%,%,$(BUILD))/|g'; }; \
	    version=$$(list RELEASE_VERSION) files=$$(list RELEASE_PACKAGE) \
	        sources=$$(list RELEASE_SOURCES); \
	    $(PYTHON) scripts/release.py prepare sloplibc/repository/recipe $$version \
	        $(SLOPLIBC_PACKAGE:$(CURDIR)/%=%) --library sloplibc --files $$files --sources $$sources
	@tree=$(SLOPLIBC_PACKAGE)/tree/payload; tools=$(SLOPCC_PACKAGES)/packages/slopcc/payload/bin; \
	    $$tools/slopcc -c -I$$tree/include -o $@.o slophello/slophello.c && \
	    $$tools/slopld -static -o $@ $@.o $$tree/lib/start.o $$tree/lib/libsloplibc.a

$(SLOPCC_PACKAGE_INITRAMFS): $(SLOPCC_PACKAGES)/SHA256SUMS $(SLOPLIBC_PACKAGE)/slophello \
        $(BUILD)/.audit-spam-build-selftest \
        $(BUILD)/.audit-spam $(SLOPSH_AUDIT) $(SLOPBOX_AUDIT) scripts/make-spam-build-initramfs.py \
        scripts/mkcpio.py
	@BUILD="$(BUILD)" $(PYTHON) scripts/make-spam-build-initramfs.py slopcc-package

slopcc-package-initramfs: $(SLOPCC_PACKAGE_INITRAMFS)
run-test-slopcc-package: $(SLOPCC_PACKAGE_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPCC_PACKAGE_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,420)" LABEL="QEMU boot (slopcc package)" \
	    BANNER="slopcc-package-selftest: PASS (" scripts/run-qemu.sh test

# 14m: "stage 2 passes every slopcc test" (D-152, README §19). The slopcc build of 14i to
# 14k made again by stage 2's tools (-O0) in its own tree SLOPB2, with the same SLOPB_OPT,
# which must equal SLOPB (build/slop) byte for byte: so every suite that runs on build/slop (slopcc-libc-test,
# slopcc-libc-compare, slopcc-libc-repro, the QEMU boots) has run on what stage 2 makes.
SLOPB2 := $(abspath $(BUILD))/slop$(SLOPB_OPT)-by-stage2
slopcc-libc-stage2: $(SLOPB_STAMP) slopcc-selfhost slopcc-stage-ir
	@$(MAKE) --no-print-directory SLOPB=$(SLOPB2) SLOPB_OPT=$(SLOPB_OPT) SLOPB_TOOLS=$(SLOPCC2)-O0/bin \
	    $(SLOPB2)/.built
	@$(PYTHON) scripts/slopcc-build.py compare $(SLOPB) $(SLOPB2) \
	    --b-tools $(SLOPCC2)-O0/bin --name slopcc-libc-stage2

# 14j (D-149, README §17): each component's host suite, unchanged, on the slopcc build:
# BUILD is build/slop-run, whose bin/, lib/ and obj/ link to build/slop (the slop-built
# programs under their usual names), so the suites' own files stay out of the verified
# tree (D-149 choice 12).
# A suite that also runs a UBSan build or a Rust program is told the builds to run
# (JOURNAL_FUZZ_BINS, SLOPCRYPTO_TEST_BINS, SLOPUSER_AUTH_TEST_BUILDS; the UBSan builds
# run in the 14k targets below) or where the program is (SLOPSH_SPAM).
# slopnet-parser-test and resolv-test are UBSan builds in both builds since 14k (D-150;
# plain builds here before, D-149 choice 3).
# Six suites, and slopsh-fuzz among the UBSan ones (14k), get longer limits than on GCC's
# build, because slopcc's code is not optimised:
# D-081's rule on the slow D-070 host's times, measured again when 14l brings -O1 (D-149
# question C and D-150 have the numbers; component-limits-test pins them). NAME=N overrides
# each.
SLOPCC_HOST_SUITES := slophello-test-slopcc thread-fault-test-slopcc \
                      slopbox-test-slopcc slopsh-test-slopcc \
                      sloplogd-test-slopcc sloplog-test-slopcc journal-chain-test-slopcc \
                      slopinit-test-slopcc logfwd-test-slopcc slopctl-test-slopcc \
                      journal-fuzz-slopcc slopcrypto-test-slopcc slopuser-test-slopcc \
                      slopuser-auth-test-slopcc passwd-test-slopcc slopnet-test-slopcc \
                      slopnet-unit-slopcc slopnet-fuzz-slopcc resolv-unit-slopcc \
                      resolv-fuzz-slopcc resolv-host-test-slopcc slopgfx-test-slopcc

# 14k (D-150 choice 16, README §16): the UBSan suites of the GCC build on the slopcc
# build's UBSan programs, each suite unchanged and told the slopcc build's programs as
# its GCC target tells it the GCC build's (MALLOC_DEBUG_BUILDS, USERDB_FUZZ_BINS and
# CONFIG_FUZZ_BINS are the variables 14k adds). They run with 14j's suites in
# slopcc-components-test and alone in slopcc-components-ubsan-test. Their BUILD is
# build/slop-ubsan, made like build/slop-run: a suite and its UBSan twin may use the same
# work files (journal-fuzz-test.sh removes its corpus) and run side by side.
# 14j's slopnet-unit-slopcc, slopnet-fuzz-slopcc, resolv-unit-slopcc, resolv-fuzz-slopcc,
# resolv-host-test-slopcc and slopnet-test-slopcc run the UBSan builds of
# slopnet-parser-test and resolv-test since 14k, as their GCC targets do.
SLOPCC_UBSAN_HOST_SUITES := ubsan-trap-slopcc libc-test-ubsan-slopcc malloc-debug-ubsan-slopcc \
                            sloplogd-test-ubsan-slopcc journal-chain-test-ubsan-slopcc \
                            slopctl-test-ubsan-slopcc \
                            slopbox-test-ubsan-slopcc \
                            slopsh-test-ubsan-slopcc slopuser-test-ubsan-slopcc \
                            passwd-test-ubsan-slopcc slopuser-auth-test-ubsan-slopcc \
                            slopcrypto-test-ubsan-slopcc journal-fuzz-ubsan-slopcc \
                            slopgfx-test-ubsan-slopcc slopsh-fuzz-ubsan-slopcc \
                            userdb-fuzz-ubsan-slopcc config-fuzz-ubsan-slopcc
SLOPCC_HOST_SUITES += $(SLOPCC_UBSAN_HOST_SUITES)
$(SLOPCC_UBSAN_HOST_SUITES): private SLOPB_RUN := $(abspath $(BUILD))/slop$(SLOPB_OPT)-ubsan

# The only tests left out of the unoptimised slopcc build's host suites (D-149 choice 1,
# the owners' decisions of 2026-12-19, questions 328.d and 329.b): three tests that run the shell with
# a 1 MiB stack. slopcc's unoptimised code gives every value its own frame slot, so the
# shell overflows that stack before it reaches its nesting limits (D-149 open question A).
# tests/slopsh/test_slopsh.py prints each one as LEFT OUT, and fails on a name it has
# not, a test outside these three, another build or a selection that leaves no test
# (#393; slopsh-left-out-test).
# With SLOPB_OPT=-O1 nothing is left out: slopcc-slopsh-opt-test (below) runs both
# slopsh suites whole on the -O1 build (the owners' decision 329.b, D-151).
SLOPSH_SLOPCC_LEFT_OUT := $(if $(SLOPB_OPT),,test_deep_recursion_through_nested_bodies \
                          test_eval_and_dot_nesting_with_a_small_stack \
                          test_nesting_limits_with_a_small_stack)
SLOPSH_SLOPCC_LEFT_OUT_REASON := runs on the -O1 build, slopcc-slopsh-opt-test

slopcc-components: slopcc-libc

# slopsh-test and its UBSan twin depend on timing and run after the others, as in make
# check. Each suite runs under scripts/tests/suite-time.sh, which prints its run time and
# result.
SLOPCC_LAST_SUITES := slopsh-test-slopcc slopsh-test-ubsan-slopcc
slopcc-components-test: $(filter-out $(SLOPCC_LAST_SUITES),$(SLOPCC_HOST_SUITES)) \
                        $(if $(SLOPB_OPT),,slopcc-libc-opt) .WAIT $(SLOPCC_LAST_SUITES) \
                        .WAIT $(if $(SLOPB_OPT),,slopcc-slopsh-opt-test)

# The owners' decision 329.b of 2026-12-19 (14l, D-151): the slopsh suites of the slopcc
# build, plain and UBSan, on the -O1 build (build/slop-O1) with no test left out.
# slopcc-libc-opt makes that build beside the other suites; the tools are prerequisites
# here so that the sub-make finds them built and shares no target with this make. (With
# SLOPB_OPT=-O1 slopcc-components-test already runs these suites on the -O1 build.)
slopcc-libc-opt: $(SLOPB_TOOLS_READY)
	@$(MAKE) --no-print-directory SLOPB_OPT=-O1 slopcc-libc

slopcc-slopsh-opt-test: slopcc-libc-opt $(BUILD)/.audit-spam
	@$(MAKE) --no-print-directory SLOPB_OPT=-O1 $(SLOPCC_LAST_SUITES)

slopcc-components-ubsan-test: \
    $(filter-out $(SLOPCC_LAST_SUITES),$(SLOPCC_UBSAN_HOST_SUITES)) \
    .WAIT slopsh-test-ubsan-slopcc

slophello-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ scripts/tests/slophello-test.sh

thread-fault-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@mkdir -p $(SLOPB_RUN)/test && cd "$$(mktemp -d $(SLOPB_RUN)/test/thread-fault.XXXXXX)" && \
	    $(CURDIR)/scripts/tests/suite-time.sh $@ timeout 10 $(SLOPB_RUN)/bin/thread-fault && \
	    echo "thread-fault: PASS (slopcc build)"

slopbox-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PYTHON="$(PYTHON)" scripts/tests/suite-time.sh $@ scripts/tests/slopbox-test.sh

slopsh-test-slopcc: $(SLOPB_AUDITS) $(BUILD)/.audit-spam
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPSH_SPAM="$(abspath $(BIN)/spam)" \
	    SLOPSH_LEFT_OUT="$(SLOPSH_SLOPCC_LEFT_OUT)" \
	    SLOPSH_LEFT_OUT_REASON="$(SLOPSH_SLOPCC_LEFT_OUT_REASON)" \
	    SLOPSH_TEST_RUN_LIMIT="$(or $(SLOPSH_TEST_RUN_LIMIT),15)" \
	    scripts/tests/suite-time.sh $@$(SLOPB_OPT) $(PYTHON) tests/slopsh/test_slopsh.py $(if $(SLOPB_OPT),,--unoptimised-slopcc)

sloplogd-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPLOG_TEST_POLL_LIMIT="$(or $(SLOPLOG_TEST_POLL_LIMIT),20)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) tests/sloplogd/test_sloplogd.py

sloplog-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPLOG_TEST_QUERY_LIMIT="$(or $(SLOPLOG_TEST_QUERY_LIMIT),10)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) tests/sloplog/test_sloplog.py

journal-chain-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPLOG_TEST_POLL_LIMIT="$(or $(SLOPLOG_TEST_POLL_LIMIT),20)" \
	    SLOPLOG_TEST_QUERY_LIMIT="$(or $(SLOPLOG_TEST_QUERY_LIMIT),10)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) scripts/tests/journal-chain-test.py

slopinit-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ scripts/tests/slopinit-test.sh

slopctl-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ $(PYTHON) tests/slopctl/test_slopctl.py \
	    $(SLOPB)/bin/slopctl-at-path $(SLOPB_RUN)

logfwd-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ $(PYTHON) scripts/tests/logfwd-test.py

journal-fuzz-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PYTHON="$(PYTHON)" JOURNAL_FUZZ_BINS="journal-fuzz-debug journal-fuzz" \
	    JOURNAL_FUZZ_TIMEOUT="$(or $(JOURNAL_FUZZ_TIMEOUT),600)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/journal-fuzz-test.sh

slopcrypto-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPCRYPTO_TEST_BINS=slopcrypto-test \
	    SLOPCRYPTO_TEST_ARCHIVES=libslopcrypto.a \
	    SLOPCRYPTO_BRANCH_LIST=scripts/tests/slopcrypto-branches-slopcc.txt \
	    SLOPCRYPTO_TEST_TIMEOUT="$(or $(SLOPCRYPTO_TEST_TIMEOUT),1200)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/slopcrypto-test.sh

slopuser-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPUSER_TEST_STEP_LIMIT="$(or $(SLOPUSER_TEST_STEP_LIMIT),330)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/slopuser-test.sh

slopuser-auth-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPUSER_AUTH_TEST_BUILDS=regular scripts/tests/suite-time.sh $@ scripts/tests/slopuser-auth-test.sh

passwd-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PASSWD_TEST_STEP_LIMIT="$(or $(PASSWD_TEST_STEP_LIMIT),330)" \
	    PASSWD_TEST_STOP_LIMIT="$(or $(PASSWD_TEST_STOP_LIMIT),505)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/passwd-test.sh

slopnet-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ $(PYTHON) tests/slopnet/test_slopnet.py

slopnet-unit-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ $(SLOPB_RUN)/bin/slopnet-parser-test unit

slopnet-fuzz-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ timeout 600 $(SLOPB_RUN)/bin/slopnet-parser-test fuzz $(SLOPNET_FUZZ_CASES)

resolv-unit-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ $(SLOPB_RUN)/bin/resolv-test unit

resolv-fuzz-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ timeout 600 $(SLOPB_RUN)/bin/resolv-test fuzz $(RESOLV_FUZZ_CASES)

resolv-host-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ $(PYTHON) tests/sloplibc/resolv_test.py

slopgfx-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ $(SLOPB_RUN)/bin/slopgfx-test
	@scripts/tests/suite-time.sh $@-login $(PYTHON) -B tests/slopgfx/login.py $(SLOPB_RUN) --slopcc

# The UBSan suites (SLOPCC_UBSAN_HOST_SUITES above).
ubsan-trap-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ scripts/tests/ubsan-trap-test.sh \
	    $(SLOPB_RUN)/bin/slopnet-parser-test $(SLOPB_RUN)/lib/libslopcrypto-ubsan.a

libc-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" \
	    LIBC_TEST_SUITES="slopcc-ubsan=$(SLOPB)/bin/libc-test-ubsan slopcc-ubsan-debug=$(SLOPB)/bin/libc-test-ubsan-debug" \
	    scripts/tests/suite-time.sh $@ scripts/tests/libc-test.sh

malloc-debug-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" MALLOC_DEBUG_BUILDS=ubsan scripts/tests/suite-time.sh $@ scripts/tests/malloc-debug-test.sh

sloplogd-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPLOG_LOGD="$(SLOPB)/bin/sloplogd-ubsan" \
	    SLOPLOG_RATELIMIT_TEST="$(SLOPB)/bin/ratelimit-test-ubsan" \
	    SLOPLOG_TEST_POLL_LIMIT="$(or $(SLOPLOG_TEST_POLL_LIMIT),20)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) tests/sloplogd/test_sloplogd.py

slopctl-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ $(PYTHON) tests/slopctl/test_slopctl.py \
	    $(SLOPB)/bin/slopctl-at-path-ubsan $(SLOPB_RUN)

journal-chain-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPLOG_LOGD="$(SLOPB)/bin/sloplogd-ubsan" \
	    SLOPLOG_TEST_POLL_LIMIT="$(or $(SLOPLOG_TEST_POLL_LIMIT),20)" \
	    SLOPLOG_TEST_QUERY_LIMIT="$(or $(SLOPLOG_TEST_QUERY_LIMIT),10)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) scripts/tests/journal-chain-test.py

slopbox-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@mkdir -p $(SLOPB_RUN)/test/ubsan-bin
	@ln -sf $(SLOPB)/bin/slopbox-ubsan $(SLOPB_RUN)/test/ubsan-bin/slopbox
	@BUILD="$(SLOPB_RUN)" BOX="$(SLOPB_RUN)/test/ubsan-bin/slopbox" PYTHON="$(PYTHON)" \
	    SLOPBOX_TEST_WORK="$(SLOPB_RUN)/test/slopbox-ubsan" scripts/tests/suite-time.sh $@ scripts/tests/slopbox-test.sh

slopsh-test-ubsan-slopcc: $(SLOPB_AUDITS) $(BUILD)/.audit-spam
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPSH_UBSAN=1 SLOPSH_SPAM="$(abspath $(BIN)/spam)" \
	    SLOPSH_LEFT_OUT="$(SLOPSH_SLOPCC_LEFT_OUT)" \
	    SLOPSH_LEFT_OUT_REASON="$(SLOPSH_SLOPCC_LEFT_OUT_REASON)" \
	    SLOPSH_TEST_RUN_LIMIT="$(or $(SLOPSH_TEST_RUN_LIMIT),30)" \
	    scripts/tests/suite-time.sh $@$(SLOPB_OPT) $(PYTHON) tests/slopsh/test_slopsh.py $(if $(SLOPB_OPT),,--unoptimised-slopcc)

slopuser-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PROD="$(SLOPB)/bin/slopuser-ubsan" \
	    SLOPUSER_TEST_BIN="$(SLOPB)/bin/slopuser-test-ubsan" \
	    SLOPUSER_TEST_STEP_LIMIT="$(or $(SLOPUSER_TEST_STEP_LIMIT),355)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/slopuser-test.sh

passwd-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PROD="$(SLOPB)/bin/passwd-ubsan" \
	    PASSWD_TEST_BIN="$(SLOPB)/bin/passwd-test-ubsan" \
	    PASSWD_TEST_STEP_LIMIT="$(or $(PASSWD_TEST_STEP_LIMIT),355)" \
	    PASSWD_TEST_STOP_LIMIT="$(or $(PASSWD_TEST_STOP_LIMIT),695)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/passwd-test.sh

slopuser-auth-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPUSER_AUTH_TEST_BUILDS=ubsan scripts/tests/suite-time.sh $@ scripts/tests/slopuser-auth-test.sh

slopcrypto-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPCRYPTO_TEST_BINS=slopcrypto-test-ubsan \
	    SLOPCRYPTO_TEST_ARCHIVES=libslopcrypto-ubsan.a \
	    SLOPCRYPTO_BRANCH_LIST=scripts/tests/slopcrypto-branches-slopcc.txt \
	    SLOPCRYPTO_TEST_TIMEOUT="$(or $(SLOPCRYPTO_TEST_TIMEOUT),1950)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/slopcrypto-test.sh

journal-fuzz-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PYTHON="$(PYTHON)" JOURNAL_FUZZ_BINS=journal-fuzz-ubsan \
	    scripts/tests/suite-time.sh $@ scripts/tests/journal-fuzz-test.sh

slopgfx-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ $(SLOPB_RUN)/bin/slopgfx-test-ubsan
	@scripts/tests/suite-time.sh $@-login $(PYTHON) -B tests/slopgfx/login.py $(SLOPB_RUN) -ubsan --slopcc

# slopsh-fuzz reads $(BUILD)/bin/slopsh-ubsan and $(BUILD)/obj/ubsan/slopsh/ (the
# slop-ubsan links); userdb-fuzz and config-fuzz run only the UBSan libc-test here
# (D-150 choice 20). Those two and journal-fuzz keep the GCC targets' limits, which hold
# for the slopcc build too (README §16 "The time limits").
slopsh-fuzz-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPSH_FUZZ_TOTAL_LIMIT="$(or $(SLOPSH_FUZZ_TOTAL_LIMIT),300)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) tests/slopsh/fuzz_slopsh.py

userdb-fuzz-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PYTHON="$(PYTHON)" USERDB_FUZZ_BINS=libc-test-ubsan \
	    scripts/tests/suite-time.sh $@ scripts/tests/userdb-fuzz-test.sh

config-fuzz-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PYTHON="$(PYTHON)" CONFIG_FUZZ_BINS=libc-test-ubsan \
	    scripts/tests/suite-time.sh $@ scripts/tests/config-fuzz-test.sh

# The images the QEMU suites of the components boot (run-test-*-slopcc), made from
# build/slop/bin by the GCC build's image scripts (D-149 choice 5); their variables are
# defined with the other slopcc images in vars.mk.

$(SLOPCC_INITRAMFS): $(SLOPB_AUDITS) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-slophello.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(SLOPB)/bin/slophello $@ $(BUILD)/rootfs-slopcc$(SLOPB_OPT)

$(SLOPCC_SLOPINIT_INITRAMFS): $(SLOPB_AUDITS) $(SLOPSH_SMOKE) scripts/make-slopinit-initramfs.sh \
                              $(SLOPINIT_IDENTITY) scripts/mkcpio.py \
                              $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                              $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-slopinit.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(SLOPB)/bin $(SLOPINIT_CONFIG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-slopinit

$(SLOPCC_LOGIN_INITRAMFS): $(SLOPB_AUDITS) $(SLOPSH_SMOKE) scripts/make-slopinit-initramfs.sh \
                           scripts/mkcpio.py $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                           $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                           $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-login.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=login-verify SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(SLOPB)/bin $(LOGIN_CONFIG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-login

$(SLOPCC_SLOPNET_INITRAMFS): $(SLOPB_AUDITS) $(SLOPSH_SMOKE) $(SLOPINIT_IDENTITY) \
                             $(NET_KMODS)/load-order scripts/make-slopinit-initramfs.sh \
                             scripts/mkcpio.py $(wildcard $(SLOPNET_CONFIG)/available/*.conf) \
                             $(wildcard $(SLOPNET_CONFIG)/enabled/*.conf) \
                             $(shell find $(SLOPNET_GUEST) $(SLOPNET_GUEST)-static -type f 2>/dev/null)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-slopnet.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=slopnet \
	    SLOPINIT_OVERLAY="$(SLOPNET_GUEST) $(SLOPNET_GUEST)-static" \
	    SLOPINIT_KMODS=$(NET_KMODS) \
	    scripts/make-slopinit-initramfs.sh $(SLOPB)/bin $(SLOPNET_CONFIG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-slopnet

$(SLOPCC_STAGE6_ROOT_IMAGE): $(SLOPB_AUDITS) $(STAGE6_ROOT_SOURCES)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image-slopcc.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    $(PYTHON) scripts/stage10.py stage6 $(SLOPB)/bin \
	    $@ $(BUILD)/rootfs-stage6-slopcc$(SLOPB_OPT)

slopcc-components-images: $(SLOPCC_INITRAMFS) $(SLOPCC_SLOPINIT_INITRAMFS) \
                          $(SLOPCC_LOGIN_INITRAMFS) $(SLOPCC_SLOPNET_INITRAMFS) \
                          $(SLOPCC_STAGE6_ROOT_IMAGE)

# 14k (D-150): the images of the UBSan QEMU suites, made by the GCC build's image
# scripts as its UBSan images are: libc-test-ubsan alone, and slopinit, login and the
# stage 6 root from SLOPB_UBSAN_BIN, which names the slopcc build's programs as
# UBSAN_BIN names the GCC build's (outside build/slop, which verify checks).
$(SLOPB_UBSAN_BIN_STAMP): $(SLOPB_AUDITS)
	@$(SLOPB_VERIFY)
	@rm -rf $(SLOPB_UBSAN_BIN)
	@mkdir -p $(SLOPB_UBSAN_BIN)
	@for p in slopinit slopctl sloplogd slopbox slopsh login login-verify passwd slopuser; do \
	    ln -s $(SLOPB)/bin/$$p-ubsan $(SLOPB_UBSAN_BIN)/$$p || exit 1; \
	done
	@for p in sloplog getty slopinit-selftest slopinit-test-service stage6-journal-record \
	          stage6-crash-writer; do \
	    ln -s $(SLOPB)/bin/$$p $(SLOPB_UBSAN_BIN)/$$p || exit 1; \
	done
	@touch $@

$(SLOPCC_LIBC_TEST_UBSAN_INITRAMFS): $(SLOPB_AUDITS) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-libc-test-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(SLOPB)/bin/libc-test-ubsan $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-libc-test-ubsan

$(SLOPCC_SLOPINIT_UBSAN_INITRAMFS): $(SLOPB_UBSAN_BIN_STAMP) $(SLOPSH_SMOKE) \
                                    scripts/make-slopinit-initramfs.sh $(SLOPINIT_IDENTITY) \
                                    scripts/mkcpio.py \
                                    $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                                    $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-slopinit-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(SLOPB_UBSAN_BIN) $(SLOPINIT_CONFIG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-slopinit-ubsan

$(SLOPCC_LOGIN_UBSAN_INITRAMFS): $(SLOPB_UBSAN_BIN_STAMP) $(SLOPSH_SMOKE) \
                                 scripts/make-slopinit-initramfs.sh scripts/mkcpio.py \
                                 $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                                 $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                                 $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-login-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=login-verify SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(SLOPB_UBSAN_BIN) $(LOGIN_CONFIG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-login-ubsan

$(SLOPCC_STAGE6_ROOT_IMAGE_UBSAN): $(SLOPB_UBSAN_BIN_STAMP) $(STAGE6_ROOT_SOURCES)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image-ubsan-slopcc.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    $(PYTHON) scripts/stage10.py stage6 $(SLOPB_UBSAN_BIN) \
	    $@ $(BUILD)/rootfs-stage6-ubsan-slopcc$(SLOPB_OPT)

slopcc-components-ubsan-images: $(SLOPCC_LIBC_TEST_UBSAN_INITRAMFS) \
                                $(SLOPCC_SLOPINIT_UBSAN_INITRAMFS) \
                                $(SLOPCC_LOGIN_UBSAN_INITRAMFS) $(SLOPCC_STAGE6_ROOT_IMAGE_UBSAN)
