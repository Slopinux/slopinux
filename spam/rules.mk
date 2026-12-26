# Rules of spam, read by the top Makefile after every vars.mk.

.PHONY: httpfixture-test spam-unit-run spam-fuzz-run spam-unit-initramfs run-test-spam-unit \
    clippy-spam-library spam-https-run spam-http-run spam-archive-run spam-build-run \
    spam-https-repo-run spam-http-repo-run spam-config-run spam-core-run spam-package-run \
    spam-codec-run spam-core-initramfs run-test-spam-core spam-sandbox-run \
    spam-sandbox-initramfs run-test-spam-sandbox spam-build-initramfs run-test-spam-build \
    spam-repo-initramfs run-test-spam-repo spam-publish-initramfs run-test-spam-publish \
    spam-http-initramfs run-test-spam-http spam-https-initramfs run-test-spam-https

ALL_TARGETS += $(BUILD)/.audit-spam-unit $(BUILD)/.audit-spam-fuzz $(BUILD)/.audit-spam-codec \
    $(BUILD)/.audit-spam-package $(BUILD)/.audit-spam $(BUILD)/.audit-spam-core-fixture \
    $(BUILD)/.audit-spam-repo-fixture $(BUILD)/.audit-spam-fault \
    $(BUILD)/.audit-spam-core-selftest $(BUILD)/.audit-spam-repo-selftest \
    $(BUILD)/.audit-spam-publish-selftest $(BUILD)/.audit-spam-http-test \
    $(BUILD)/.audit-spam-http-selftest $(BUILD)/.audit-spam-https-selftest \
    $(BUILD)/.audit-spam-https-test $(BUILD)/.audit-spam-https-test-ubsan \
    $(BUILD)/.audit-spam-sandbox-test $(BUILD)/.audit-spam-sandbox-selftest \
    $(SANDBOX_PROBE_AUDIT) $(BUILD)/.audit-spam-archive $(BUILD)/.audit-spam-build-fixture \
    $(BUILD)/.audit-spam-build-selftest
CHECK_TARGETS += spam-unit-run spam-fuzz-run spam-codec-run spam-package-run spam-core-run \
    spam-core-initramfs spam-unit-initramfs spam-repo-initramfs run-test-spam-repo \
    spam-publish-initramfs run-test-spam-publish spam-http-initramfs spam-https-initramfs \
    spam-http-repo-run spam-https-repo-run spam-config-run httpfixture-test spam-sandbox-run \
    spam-sandbox-initramfs spam-archive-run spam-build-run spam-build-initramfs
QEMU_SUITES += run-test-spam-unit run-test-spam-core run-test-spam-sandbox run-test-spam-build \
    run-test-spam-repo run-test-spam-http run-test-spam-https run-test-spam-publish

# Stage 8 #13 part 5 (D-119): spam uses sloptls for https:// (the production rlib,
# never the test-hooks one); every spam program finds it through -L dependency and
# already links slopcrypto, which sloptls calls.
$(SPAM_RLIB): $(wildcard spam/src/*.rs) $(SLOPLIBC_RLIB) $(SLOPCRYPTO_RLIB) $(SLOPTLS_RLIB)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@$(BUILD_STEP) $(LOGS)/rustc-spam-library.log \
	    $(RUSTC) $(RUSTFLAGS) --crate-type rlib --crate-name spam --extern sloplibc=$(SLOPLIBC_RLIB) \
	    --extern slopcrypto=$(SLOPCRYPTO_RLIB) \
	    -L dependency=$(LIBDIR) --extern sloptls=$(SLOPTLS_RLIB) \
	    --out-dir $(dir $@) --emit=link,dep-info=$(RUST_DEPS)/spam-library.d spam/src/lib.rs
-include $(RUST_DEPS)/spam-library.d

clippy-spam-library: $(SLOPLIBC_RLIB) $(SLOPCRYPTO_RLIB) $(SLOPTLS_RLIB)
	@mkdir -p $(BUILD)/test/clippy/spam-library
	@$(BUILD_STEP) $(LOGS)/clippy-spam-library.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type rlib --crate-name spam --extern sloplibc=$(SLOPLIBC_RLIB) \
	    --extern slopcrypto=$(SLOPCRYPTO_RLIB) \
	    -L dependency=$(LIBDIR) --extern sloptls=$(SLOPTLS_RLIB) \
	    --out-dir $(BUILD)/test/clippy/spam-library --emit=metadata spam/src/lib.rs
CLIPPY_TARGETS += clippy-spam-library
CLIPPY_ROOTS += spam/src/lib.rs

$(eval $(call RUST_PROGRAM,spam-unit,tests/spam/spam-unit.rs,$(SPAM_RLIB) $(SLOPCRYPTO_RLIB) $(SLOPTLS_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-fuzz,tests/spam/spam-fuzz.rs,$(SPAM_RLIB) $(SLOPCRYPTO_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-codec,tests/spam/spam-codec.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-package,tests/spam/spam-package.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam,spam/main.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-core-fixture,tests/spam/spam-core-fixture.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-repo-fixture,tests/spam/spam-repo-fixture.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-fault,tests/spam/spam-fault.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-core-selftest,tests/spam/spam-core-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-repo-selftest,tests/spam/spam-repo-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-publish-selftest,tests/spam/spam-publish-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-archive,tests/spam/spam-archive.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-build-fixture,tests/spam/spam-build-fixture.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-http-selftest,tests/spam/spam-http-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-https-selftest,tests/spam/spam-https-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-http-test,tests/spam/spam-http-test.rs,$(SPAM_RLIB) $(SLOPTLS_RLIB),$(SLOPCRYPTO_LIB)))
# Stage 8 #13 part 5 (D-119): the transport over a fake socket and the HTTP-over-TLS
# fuzz against the scripted TLS server of tests/spam/https-server.rs.
$(eval $(call RUST_PROGRAM,spam-https-test,tests/spam/spam-https-test.rs,$(SPAM_RLIB) $(SLOPCRYPTO_RLIB) $(SLOPTLS_RLIB),$(SLOPCRYPTO_LIB)))
# The same program over the UBSan-trap builds of slopcrypto and sloplibc (crate
# spam_https_test, like sloptls-test-ubsan); make ubsan-trap-run checks its link.
$(eval $(call RUST_PROGRAM,spam-https-test-ubsan,tests/spam/spam-https-test.rs,$(SPAM_RLIB) $(SLOPCRYPTO_RLIB) $(SLOPTLS_RLIB),$(SLOPCRYPTO_UBSAN_LIB),$(SLOPLIBC_UBSAN_START),$(SLOPLIBC_UBSAN_LIB),spam_https_test))

# Stage 8 #13 part 5 (D-119): HTTPS in the download library. The transport over a fake
# socket, the HTTP-over-TLS seam fuzz (in-process scripted TLS server on 127.0.0.1),
# then the download library against openssl s_server and Python's ssl on loopback.
spam-https-run: $(BUILD)/.audit-spam-https-test $(BUILD)/.audit-spam-https-test-ubsan $(BUILD)/.audit-spam-http-test
	@$(BIN)/spam-https-test unit
	@$(BIN)/spam-https-test-ubsan unit
	@rm -rf $(BUILD)/test/spam-https-fuzz && mkdir -p -m 700 $(BUILD)/test/spam-https-fuzz
	@$(BIN)/spam-https-test fuzz $(BUILD)/test/spam-https-fuzz
	@$(BIN)/spam-https-test-ubsan fuzz $(BUILD)/test/spam-https-fuzz 100 0x5120
	@BUILD="$(BUILD)" $(PYTHON) -I scripts/tests/spam-https-test.py

# Stage 8 #10 (D-092): the HTTP client against a fixture server on loopback.
spam-http-run: $(BUILD)/.audit-spam-http-test
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-http-test.py

# Stage 8 #11 part 2 (D-129): source archives and patches against Python's
# tarfile and difflib, confined to BUILD/test/spam-archive.
spam-archive-run: $(BUILD)/.audit-spam-archive
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-archive-test.py

# Stage 8 #11 parts 3 and 4 (D-133, D-139): spam build and spam package on the
# host, with a stand-in for the sandbox (spam-build-fixture never runs a build
# script), a loopback HTTP server and build dependencies from repositories made
# with the publisher commands (spam-core-fixture crafts one hostile archive);
# confined to BUILD/test/spam-build. The sandbox itself is
# exercised by run-test-spam-build in QEMU.
spam-build-run: $(BUILD)/.audit-spam $(BUILD)/.audit-spam-build-fixture $(BUILD)/.audit-spam-core-fixture
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-build-test.py

# Stage 8 #10 part 2 (D-118): HTTP repositories through the real spam against the
# repository fixture server on loopback (scripts/tests/spam-http-repo-test.py).
# Stage 8 #13 part 6 (D-120): https:// repositories through the real spam against
# repository servers behind Python's ssl on 127.0.0.1 (openssl makes the test
# certificates; both are build-time tools, DEPENDENCIES.md).
spam-https-repo-run: $(BUILD)/.audit-spam $(BUILD)/.audit-spam-fault $(BUILD)/.audit-spam-core-fixture $(BUILD)/.audit-spam-repo-fixture $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) -I scripts/tests/spam-https-repo-test.py

spam-http-repo-run: $(BUILD)/.audit-spam $(BUILD)/.audit-spam-fault $(BUILD)/.audit-spam-core-fixture $(BUILD)/.audit-spam-repo-fixture $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-http-repo-test.py

# Stage 8 #12 part 4 (D-132): the configuration files and spam config
# (scripts/tests/spam-config-test.py; never reads or writes /etc/spam).
spam-config-run: $(BUILD)/.audit-spam $(BUILD)/.audit-spam-fault
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-config-test.py

spam-core-run: $(BUILD)/.audit-spam $(BUILD)/.audit-spam-fault $(BUILD)/.audit-spam-core-fixture $(BUILD)/.audit-spam-repo-fixture $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-core-test.py

spam-package-run: $(BUILD)/.audit-spam-package
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-package-test.py

spam-codec-run: $(BUILD)/.audit-spam-codec
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-codec-test.py

spam-unit-run: $(BUILD)/.audit-spam-unit
	@BUILD="$(BUILD)" scripts/tests/spam-unit-test.sh

spam-fuzz-run: $(BUILD)/.audit-spam-fuzz
	@BUILD="$(BUILD)" scripts/tests/spam-fuzz-test.sh

SPAM_UNIT_INITRAMFS := $(BUILD)/spam-unit-initramfs.cpio
$(SPAM_UNIT_INITRAMFS): $(BUILD)/.audit-spam-unit $(SCRIPTS)/make-initramfs.sh $(SCRIPTS)/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-spam-unit.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    $(SCRIPTS)/make-initramfs.sh $(BIN)/spam-unit $@ $(BUILD)/rootfs-spam-unit

spam-unit-initramfs: $(SPAM_UNIT_INITRAMFS)

# The exhaustive signature-tampering cases take about 82 s under TCG (D-096).
# Keep a separate bounded budget; other boot suites retain TIMEOUT.
SPAM_UNIT_TIMEOUT ?= 180
run-test-spam-unit: $(SPAM_UNIT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_UNIT_INITRAMFS)" \
	    TIMEOUT="$(SPAM_UNIT_TIMEOUT)" LABEL="QEMU boot (spam-unit)" BANNER="spam-unit: PASS" \
	    $(SCRIPTS)/run-qemu.sh test

SPAM_CORE_INITRAMFS := $(BUILD)/spam-core-initramfs.cpio
$(SPAM_CORE_INITRAMFS): $(BUILD)/.audit-spam-core-selftest $(BUILD)/.audit-spam $(SLOPHELLO_AUDIT) $(SLOPSH_AUDIT) scripts/make-spam-core-initramfs.py $(SCRIPTS)/mkcpio.py
	@BUILD="$(BUILD)" MKCPIO="$(SCRIPTS)/mkcpio.py" $(PYTHON) scripts/make-spam-core-initramfs.py

spam-core-initramfs: $(SPAM_CORE_INITRAMFS)
run-test-spam-core: $(SPAM_CORE_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_CORE_INITRAMFS)" \
	    TIMEOUT="180" LABEL="QEMU boot (spam-core)" BANNER="spam-core-selftest: PASS (" \
	    $(SCRIPTS)/run-qemu.sh test

# Stage 8 #11 part 1: the build sandbox (D-112). sandbox-probe is a C helper that runs
# inside the sandbox; the host suite checks specifications and, where user namespaces
# are available, real runs (SKIP with the reason elsewhere); the QEMU suite is the proof.
$(SANDBOX_PROBE_OBJ): tests/spam/sandbox-probe.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-sandbox-probe.log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(SANDBOX_PROBE): $(SANDBOX_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sandbox-probe.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SANDBOX_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SANDBOX_PROBE_AUDIT): $(SANDBOX_PROBE)
	@$(BUILD_STEP) $(LOGS)/audit-sandbox-probe.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(SANDBOX_PROBE).map $(SANDBOX_PROBE)
	@touch $@
	@echo "sandbox-probe: audited"

$(eval $(call RUST_PROGRAM,spam-sandbox-test,tests/spam/spam-sandbox-test.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-sandbox-selftest,tests/spam/spam-sandbox-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))

spam-sandbox-run: $(BUILD)/.audit-spam-sandbox-test $(SANDBOX_PROBE_AUDIT) $(SLOPSH_AUDIT) $(SLOPBOX_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/spam-sandbox-test.sh

SPAM_SANDBOX_INITRAMFS := $(BUILD)/spam-sandbox-initramfs.cpio
$(SPAM_SANDBOX_INITRAMFS): $(BUILD)/.audit-spam-sandbox-selftest $(SANDBOX_PROBE_AUDIT) $(SLOPSH_AUDIT) $(SLOPBOX_AUDIT) \
                           scripts/make-spam-sandbox-initramfs.py $(SCRIPTS)/mkcpio.py
	@BUILD="$(BUILD)" MKCPIO="$(SCRIPTS)/mkcpio.py" $(PYTHON) scripts/make-spam-sandbox-initramfs.py

spam-sandbox-initramfs: $(SPAM_SANDBOX_INITRAMFS)
# Deadline: D-081's rule over the measured TCG run (TESTING.md).
run-test-spam-sandbox: $(SPAM_SANDBOX_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_SANDBOX_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,180)" LABEL="QEMU boot (spam-sandbox)" BANNER="spam-sandbox-selftest: PASS (" \
	    $(SCRIPTS)/run-qemu.sh test

# Stage 8 #11 part 3 (D-133): the real spam build as an ordinary user through the
# real sandbox, with the recipes of scripts/make-spam-build-initramfs.py.
$(eval $(call RUST_PROGRAM,spam-build-selftest,tests/spam/spam-build-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
SPAM_BUILD_INITRAMFS := $(BUILD)/spam-build-initramfs.cpio
$(SPAM_BUILD_INITRAMFS): $(BUILD)/.audit-spam-build-selftest $(BUILD)/.audit-spam $(SANDBOX_PROBE_AUDIT) $(SLOPSH_AUDIT) \
                         $(SLOPBOX_AUDIT) scripts/make-spam-build-initramfs.py $(SCRIPTS)/mkcpio.py
	@BUILD="$(BUILD)" MKCPIO="$(SCRIPTS)/mkcpio.py" $(PYTHON) scripts/make-spam-build-initramfs.py

spam-build-initramfs: $(SPAM_BUILD_INITRAMFS)
# Deadline: D-081's rule over the measured TCG run (TESTING.md): 4 x 14 s -> 60 s.
run-test-spam-build: $(SPAM_BUILD_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_BUILD_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,60)" LABEL="QEMU boot (spam-build)" BANNER="spam-build-selftest: PASS (" \
	    $(SCRIPTS)/run-qemu.sh test

# Stage 8 #9 part 2 (D-114): signed local repositories as uid 1000 and in the
# system scope. The deadline follows D-081's rule from the measured TCG time
# (docs/TESTING.md).
SPAM_REPO_INITRAMFS := $(BUILD)/spam-repo-initramfs.cpio
$(SPAM_REPO_INITRAMFS): $(BUILD)/.audit-spam-repo-selftest $(BUILD)/.audit-spam $(SLOPHELLO_AUDIT) scripts/make-spam-repo-initramfs.py $(SCRIPTS)/mkcpio.py
	@BUILD="$(BUILD)" MKCPIO="$(SCRIPTS)/mkcpio.py" $(PYTHON) scripts/make-spam-repo-initramfs.py

spam-repo-initramfs: $(SPAM_REPO_INITRAMFS)
run-test-spam-repo: $(SPAM_REPO_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_REPO_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,60)" LABEL="QEMU boot (spam-repo)" BANNER="spam-repo-selftest: PASS (" \
	    $(SCRIPTS)/run-qemu.sh test

# Stage 8 #9 part 3 (D-116): an ordinary user publishes a repository with the
# real commands, another installs from it (criteria 7 and 9). The deadline
# follows D-081's rule from the measured TCG time (docs/TESTING.md).
SPAM_PUBLISH_INITRAMFS := $(BUILD)/spam-publish-initramfs.cpio
$(SPAM_PUBLISH_INITRAMFS): $(BUILD)/.audit-spam-publish-selftest $(BUILD)/.audit-spam $(SLOPHELLO_AUDIT) scripts/make-spam-repo-initramfs.py $(SCRIPTS)/mkcpio.py
	@BUILD="$(BUILD)" MKCPIO="$(SCRIPTS)/mkcpio.py" $(PYTHON) scripts/make-spam-repo-initramfs.py publish

spam-publish-initramfs: $(SPAM_PUBLISH_INITRAMFS)
run-test-spam-publish: $(SPAM_PUBLISH_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_PUBLISH_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (spam-publish)" BANNER="spam-publish-selftest: PASS (" \
	    $(SCRIPTS)/run-qemu.sh test

# Stage 8 #10 part 2 (D-118): criterion 7's HTTP half. The runner makes a signed
# repository with the publisher commands and serves it on 127.0.0.1; the guest
# reaches it at 10.0.2.2 over QEMU user networking (as run-test-slopnet does).
# The deadline follows D-081's rule from the measured TCG time (docs/TESTING.md).
SPAM_HTTP_INITRAMFS := $(BUILD)/spam-http-initramfs.cpio
$(SPAM_HTTP_INITRAMFS): $(BUILD)/.audit-spam-http-selftest $(BUILD)/.audit-spam $(SLOPNET_AUDIT) \
                        $(NET_KMODS)/load-order scripts/make-spam-repo-initramfs.py $(SCRIPTS)/mkcpio.py
	@BUILD="$(BUILD)" MKCPIO="$(SCRIPTS)/mkcpio.py" KMODS="$(NET_KMODS)" \
	    $(PYTHON) scripts/make-spam-repo-initramfs.py http

spam-http-initramfs: $(SPAM_HTTP_INITRAMFS)
run-test-spam-http: $(SPAM_HTTP_INITRAMFS) $(BUILD)/.audit-spam $(BUILD)/.audit-spam-core-fixture $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_HTTP_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,60)" \
	    RUN_QEMU="$(SCRIPTS)/run-qemu.sh" $(PYTHON) scripts/tests/spam-http-qemu-test.py

# Stage 8 #13 part 6 (D-120): criterion 11's system test. The runner makes a private
# CA and server certificates, a signed repository with the publisher commands, and
# serves it over TLS 1.3 on 127.0.0.1; the guest reaches it at 10.0.2.2 and gets the
# CA certificate over a control port, so nothing generated is in the image. The
# deadline follows D-081's rule from the measured TCG time (docs/TESTING.md).
SPAM_HTTPS_INITRAMFS := $(BUILD)/spam-https-initramfs.cpio
$(SPAM_HTTPS_INITRAMFS): $(BUILD)/.audit-spam-https-selftest $(BUILD)/.audit-spam $(SLOPNET_AUDIT) \
                         $(NET_KMODS)/load-order scripts/make-spam-repo-initramfs.py $(SCRIPTS)/mkcpio.py
	@BUILD="$(BUILD)" MKCPIO="$(SCRIPTS)/mkcpio.py" KMODS="$(NET_KMODS)" \
	    $(PYTHON) scripts/make-spam-repo-initramfs.py https

spam-https-initramfs: $(SPAM_HTTPS_INITRAMFS)
run-test-spam-https: $(SPAM_HTTPS_INITRAMFS) $(BUILD)/.audit-spam $(BUILD)/.audit-spam-core-fixture $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_HTTPS_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,60)" \
	    RUN_QEMU="$(SCRIPTS)/run-qemu.sh" $(PYTHON) -I scripts/tests/spam-https-qemu-test.py

# The SPAM test fixture's message helpers: an HTTP status, never a port that contains it.
httpfixture-test:
	@$(PYTHON) scripts/tests/httpfixture-test.py

# Header dependencies generated by -MMD.
-include $(SANDBOX_PROBE_OBJ:.o=.d)
