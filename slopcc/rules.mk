# Rules of slopcc, read by the top Makefile after every vars.mk.

.PHONY: slopsh-spam-path-test slopsh-left-out-test slopcc slopcc-test slopcc-diff slopcc-fuzz \
    slopcc-parse-test slopcc-parse slopcc-parse-fuzz slopcc-sema-test slopcc-sema \
    slopcc-sema-diff slopcc-sema-fuzz slopcc-codegen-test slopcc-codegen-fuzz \
    slopcc-codegen-fuzz-opt slopcc-codegen-sources slopcc-opt-test slopcc-opt-suites \
    qemu-insn-count qemu-insn-count-check qemu-insn-count-test slopcc-stage2 slopcc-opt-gain \
    slopcc-stage3 slopcc-selfhost slopcc-selfhost-compare-test slopcc-libc-stage2 \
    slopcc-stage2-suites slopcc-stage2-opt-suites slopcc-run-test slopcc-float-consts \
    slopcc-abi-matrix slopcc-libc-math slopas slopas-test slopas-diff slopas-fuzz slopld-diff \
    slopld-test sloparc-test slopld-fuzz slopcc-cc-test slopcc-libc slopcc-libc-test \
    slopcc-libc-compare slopcc-build-check-test slopcc-packages-test slopcc-libc-compare-test \
    slopcc-libc-repro slopcc-libc-initramfs run-test-libc-slopcc run-test-libc-slopcc-debug \
    slopcc-components slopcc-components-test slopcc-components-images slopcc-libc-opt \
    slopcc-slopsh-opt-test slophello-test-slopcc slopfetch-test-slopcc \
    thread-fault-test-slopcc slopbox-test-slopcc slopsh-test-slopcc sloplog-test-slopcc \
    slopinit-test-slopcc logfwd-test-slopcc journal-fuzz-slopcc slopcrypto-test-slopcc \
    slopuser-test-slopcc slopuser-auth-test-slopcc passwd-test-slopcc slopnet-test-slopcc \
    slopnet-unit-slopcc slopnet-fuzz-slopcc resolv-unit-slopcc resolv-fuzz-slopcc \
    resolv-host-test-slopcc slopgfx-test-slopcc run-test-slopcc run-test-slopinit-slopcc \
    run-login-slopcc run-test-login-slopcc run-test-slopnet-slopcc \
    run-test-stage6-system-slopcc slopcc-components-ubsan-test ubsan-trap-slopcc \
    libc-test-ubsan-slopcc slopcc-components-ubsan-images run-test-libc-ubsan-slopcc \
    run-test-slopinit-ubsan-slopcc run-login-ubsan-slopcc run-test-login-ubsan-slopcc \
    run-test-stage6-system-ubsan-slopcc malloc-debug-ubsan-slopcc sloplog-test-ubsan-slopcc \
    slopbox-test-ubsan-slopcc slopsh-test-ubsan-slopcc slopuser-test-ubsan-slopcc \
    passwd-test-ubsan-slopcc slopuser-auth-test-ubsan-slopcc slopcrypto-test-ubsan-slopcc \
    journal-fuzz-ubsan-slopcc slopgfx-test-ubsan-slopcc slopsh-fuzz-ubsan-slopcc \
    userdb-fuzz-ubsan-slopcc config-fuzz-ubsan-slopcc slopcc-ubsan-test slopcc-ubsan-fuzz \
    slopcc-ubsan-sources slopcc-ubsan-libc slopcc-packages slopcc-package-initramfs \
    run-test-slopcc-package slopcc-stage-ir slopcc-limits-test

ALL_TARGETS += $(SLOPCC_AUDITS) $(SLOPAS_AUDITS)
CHECK_TARGETS += slopsh-spam-path-test slopsh-left-out-test slopcc-test slopcc-diff \
    slopcc-fuzz slopcc-parse-test slopcc-parse slopcc-parse-fuzz slopcc-sema-test slopcc-sema \
    slopcc-sema-diff slopcc-sema-fuzz slopcc-run-test slopcc-codegen-test slopcc-codegen-fuzz \
    slopcc-codegen-sources slopcc-float-consts slopcc-abi-matrix slopcc-libc-math slopas-test \
    slopas-diff slopas-fuzz slopld-diff slopld-test sloparc-test slopld-fuzz slopcc-cc-test \
    slopcc-libc slopcc-libc-test slopcc-libc-compare slopcc-build-check-test \
    slopcc-packages-test slopcc-libc-compare-test slopcc-libc-repro slopcc-ubsan-test \
    slopcc-ubsan-fuzz slopcc-ubsan-sources slopcc-ubsan-libc slopcc-opt-test \
    slopcc-codegen-fuzz-opt slopcc-opt-suites qemu-insn-count-test slopcc-opt-gain \
    slopcc-stage3 slopcc-selfhost slopcc-selfhost-compare-test slopcc-libc-stage2 \
    slopcc-stage2-suites-check slopcc-limits-test
SLOPCC_QEMU_SUITES += run-test-libc-slopcc run-test-libc-slopcc-debug run-test-slopcc \
    run-test-slopinit-slopcc run-test-login-slopcc run-test-slopnet-slopcc \
    run-test-stage6-system-slopcc run-test-libc-ubsan-slopcc run-test-slopinit-ubsan-slopcc \
    run-test-login-ubsan-slopcc run-test-stage6-system-ubsan-slopcc run-test-slopcc-package

$(OBJ)/slopcc/%.o: slopcc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopcc-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(OBJ)/ubsan/slopcc/%.o: slopcc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopcc-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -c -o $@ $<

$(OBJ)/ubsan/tests/slopcc/%.o: tests/slopcc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopcc-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopcc -c -o $@ $<

$(SLOPCC): $(SLOPCC_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcc.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPCC_UBSAN): $(SLOPCC_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcc-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPCC_PP_FUZZ): $(SLOPCC_PP_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcc-pp-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPCC_PARSE_FUZZ): $(SLOPCC_PARSE_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcc-parse-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPCC_SEMA_FUZZ): $(SLOPCC_SEMA_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcc-sema-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPLD): $(SLOPLD_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopld.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPLD_UBSAN): $(SLOPLD_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopld-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPARC): $(SLOPARC_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloparc.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPARC_UBSAN): $(SLOPARC_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloparc-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(CC_COMMAND): $(CC_COMMAND_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB) | $(CC_ROOT_FILES)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-cc.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(CC_COMMAND_UBSAN): $(CC_COMMAND_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-cc-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(BUILD)/include:
	@mkdir -p $(dir $@)
	@ln -sfn $(abspath sloplibc/include) $@

$(LIBDIR)/start.o: $(SLOPLIBC_START)
	@mkdir -p $(dir $@)
	@cp $< $@

$(SLOPLD_FUZZ): $(SLOPLD_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopld-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPAS): $(SLOPAS_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopas.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPAS_UBSAN): $(SLOPAS_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopas-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPAS_AUDITS): $(BUILD)/.audit-%: $(BIN)/% scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "$*: audited"

$(SLOPAS_FUZZ): $(SLOPAS_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopas-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

slopas: $(SLOPAS_AUDITS)

$(SLOPCC_AUDITS): $(BUILD)/.audit-%: $(BIN)/% scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "$*: audited"

slopcc: $(SLOPCC_AUDITS)

# libc-test of the slopcc build (14i, D-145): sloplibc and the test built, assembled,
# archived and linked by slopcc, slopas, sloparc and slopld; default and debug allocator.
# slopcc does not optimise, so its build's suites have deadlines of their own where D-081's
# rule needs longer ones (README §17); the default build's suites keep theirs.
run-test-libc-slopcc: $(SLOPCC_LIBC_TEST_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LIBC_TEST_INITRAMFS)" TIMEOUT="$(call qemu_timeout,90)" \
	    QEMU_SMP=2 \
	    LABEL="QEMU boot (libc-test, slopcc build)" BANNER="libc-test: PASS" \
	    scripts/run-qemu.sh test

run-test-libc-slopcc-debug: $(SLOPCC_LIBC_TEST_DEBUG_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LIBC_TEST_DEBUG_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,870)" QEMU_SMP=2 \
	    LABEL="QEMU boot (libc-test-debug, slopcc build)" BANNER="libc-test: PASS" \
	    scripts/run-qemu.sh test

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
	    LABEL="QEMU boot (slopnet, slopcc build)" $(PYTHON) scripts/tests/slopnet-qemu-test.py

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
	    scripts/run-qemu.sh test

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

# slopcc: directive and macro cases with exact expected output or diagnostics, run on
# slopcc and slopcc-ubsan; the token-by-token comparison with $(CC) -E on every C and
# assembly source the audited binaries compile; generated inputs (docs/slopcc/README.md).
slopcc-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" $(PYTHON) tests/slopcc/test_slopcc.py

slopcc-diff: $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/diff_gcc.py

slopcc-fuzz: $(BUILD)/.audit-slopcc-pp-fuzz $(BUILD)/.audit-slopcc
	@mkdir -p $(BUILD)/test/slopcc/fuzz
	@timeout $$($(PYTHON) tests/slopcc/limits.py slopcc-fuzz) $(SLOPCC_PP_FUZZ) $(SLOPCC_FUZZ_CASES) -w$(BUILD)/test/slopcc/fuzz \
	    -x$(SLOPCC_TOOLS)/slopcc -Isloplibc/include -Isloplibc/arch/x86_64 -Islopinit -Isloplog \
	    $(SLOPCC_FUZZ_SOURCES)

# The parser (14b): syntax-tree cases and malformed inputs with exact expected output,
# on slopcc and slopcc-ubsan; every C source of every component and test program parsed
# with its build's options, the declared types checked by $(CC); generated inputs.
slopcc-parse-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/test_parse.py

slopcc-parse: $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/parse_sources.py

# slopcc semantic analysis (14c, D-113): analysed-tree cases and constraint cases on
# slopcc and slopcc-ubsan.
slopcc-sema-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/test_sema.py

# Every C source of every component and test program analysed with its build's
# options; layouts, enumerators and declared types checked by $(CC); wrong programs.
slopcc-sema: $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/sema_sources.py

# Generated probe programs: expression types, constant values and layouts against $(CC).
slopcc-sema-diff: $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" CC="$(CC)" $(PYTHON) tests/slopcc/sema_diff.py

# Generated inputs through preprocessing, parsing, analysis and --dump-types (UBSan).
slopcc-sema-fuzz: $(BUILD)/.audit-slopcc-sema-fuzz
	@rm -rf $(BUILD)/test/slopcc/sema-fuzz
	@mkdir -p $(BUILD)/test/slopcc/sema-fuzz/gcc
	@timeout 900 $(SLOPCC_SEMA_FUZZ) $(SLOPCC_SEMA_FUZZ_CASES) \
	    -w$(BUILD)/test/slopcc/sema-fuzz -Isloplibc/include -Isloplibc/arch/x86_64 \
	    -Islopinit -Isloplog $(filter %.c,$(SLOPCC_FUZZ_SOURCES))
	@CC="$(CC)" $(PYTHON) tests/slopcc/sema_fuzz_gcc_check.py $(BUILD)/test/slopcc/sema-fuzz/gcc

# slopcc code generation (14d, D-140; docs/slopcc/README.md §10 "Tests").
# slopcc -S over every real C source: compiled and assembled, or refused by reason; and
# slopcc -c, whose object must be slopas's of that assembly.
slopcc-codegen-sources: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(BUILD)/.audit-slopas
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/codegen_sources.py

# The IR dumps, every refusal of the border, the driver's output handling and the
# limits, on slopcc and slopcc-ubsan.
slopcc-codegen-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(BUILD)/.audit-slopas
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/test_codegen.py

# Generated programs without undefined behaviour, built by slopcc and by GCC, the
# results compared; slopcc-ubsan must give the same assembly. The self-test first checks
# that a GCC -O2 disagreement outside the fuzzer's table of known ones fails.
slopcc-codegen-fuzz: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/codegen_fuzz_selftest.py
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/codegen_fuzz.py

# The transformations of -O1 on the IR and the emitted code, the cases they leave
# alone, the options and a table of folded expressions (14l, README §18).
slopcc-opt-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(BUILD)/.audit-slopas \
                 $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" LDFLAGS="$(LDFLAGS)" \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/test_opt.py

# Every slopcc suite again with -O1 (14l, README §18): SLOPCC_OPT adds the option to
# each slopcc compile the suites make, except those that pin unoptimised output. The
# plain runs are prerequisites, so the two never share a scratch directory under -j.
SLOPCC_OPT_SUITES := slopcc-run-test slopcc-abi-matrix slopcc-codegen-test \
                     slopcc-codegen-sources slopcc-float-consts slopcc-codegen-fuzz \
                     slopcc-ubsan-test slopcc-ubsan-fuzz slopcc-ubsan-sources \
                     slopcc-libc-math slopcc-ubsan-libc
slopcc-opt-suites: $(SLOPCC_OPT_SUITES)
	@for t in $(SLOPCC_OPT_SUITES); do \
	    echo "slopcc-opt-suites: $$t with SLOPCC_OPT=-O1"; \
	    SLOPCC_OPT=-O1 $(MAKE) --no-print-directory $$t || exit 1; \
	done
	@echo "slopcc-opt-suites: PASS ($(words $(SLOPCC_OPT_SUITES)) suites with -O1)"

# The instruction-counting QEMU plugin and its test (14l, README §18): a build-time
# tool for slopcc's measured gain. qemu-insn-count-check compiles the plugin with QEMU's
# installed qemu-plugin.h to check its own declarations of the API against it.
QEMU_INSN_COUNT := $(BUILD)/tools/qemu-insn-count.so
QEMU_PLUGIN_CFLAGS ?= -I/usr/include/glib-2.0 -I/usr/lib/glib-2.0/include
qemu-insn-count: $(QEMU_INSN_COUNT)
$(QEMU_INSN_COUNT): scripts/qemu-insn-count.c
	@mkdir -p $(dir $@)
	$(CC) -std=c17 -O2 -Wall -Wextra -Werror -fPIC -shared -fvisibility=hidden \
	    -fno-stack-protector -nostdlib -o $@ $<

qemu-insn-count-check: scripts/qemu-insn-count.c
	@$(CC) -std=c17 -Wall -Wextra -Werror -DQIC_CHECK_HEADER $(QEMU_PLUGIN_CFLAGS) \
	    -fsyntax-only $<
	@echo "qemu-insn-count-check: PASS (the plugin's API declarations match qemu-plugin.h)"

qemu-insn-count-test: $(QEMU_INSN_COUNT) qemu-insn-count-check $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" AS="$(AS)" LD="$(LD)" QEMU_INSN_COUNT="$(QEMU_INSN_COUNT)" \
	    $(PYTHON) tests/slopcc/insn_count_test.py

# The same generated programs built by slopcc -O1 and by slopcc unoptimised, the results
# compared (14l, README §18); slopcc-ubsan -O1 must give the same assembly as slopcc -O1.
slopcc-codegen-fuzz-opt: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" LDFLAGS="$(LDFLAGS)" FUZZ_OPT_DIFF=1 \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/codegen_fuzz.py

# Floating constants and constant expressions (14e, README §13): the bytes of generated
# static objects, slopcc's against GCC's.
slopcc-float-consts: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan
	@BUILD="$(BUILD)" CC="$(CC)" $(PYTHON) tests/slopcc/float_consts.py

# The run-test corpus tests/slopcc/run/: each program built by slopcc (assembled and
# linked by the GNU tools against sloplibc) and by GCC, both ELF-audited and run, their
# output and status compared with the expected ones; slopcc-ubsan must give the same
# assembly.
slopcc-run-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/test_run.py
	@$(PYTHON) tests/slopcc/test_run_selftest.py

# The ABI matrix (14f, README §14): generated calls covering every argument and
# return class, by value and variadic, between slopcc- and GCC-compiled code in both
# directions, the values checked at run time.
slopcc-abi-matrix: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/abi_matrix.py

# cc (slopcc-001, README §21): programs built with one command from an installed tree like
# the slopcc package's, the same bytes as with the separate commands; errors and options.
slopcc-cc-test: $(BUILD)/.audit-cc $(BUILD)/.audit-cc-ubsan $(BUILD)/.audit-slopcc \
                $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld $(BUILD)/.audit-sloparc \
                $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/test_cc.py

# 14k (README §16): the trap-on-undefined-behaviour instrumentation. The options, IR
# dumps, and one case program per check, built by slopcc with and without UBSAN_FLAGS
# and by GCC with them (the oracle), each case run and its outcome compared.
slopcc-ubsan-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" UBSAN_FLAGS="$(UBSAN_FLAGS)" \
	    LDFLAGS="$(LDFLAGS)" SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/test_ubsan.py

# 14k: every real C source compiled by slopcc with and without UBSAN_FLAGS, both
# assembled by GNU as; prints the size cost of the checks.
slopcc-ubsan-sources: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" UBSAN_FLAGS="$(UBSAN_FLAGS)" \
	    $(PYTHON) tests/slopcc/ubsan_sources.py

# 14k: libc-test's UBSan build compiled by slopcc, linked against GCC's UBSan sloplibc
# and against one whose C members are slopcc's too; run by scripts/tests/libc-test.sh
# beside GCC's UBSan builds, which it must behave like. The links need --wrap=free
# like $(LIBC_TEST)'s.
slopcc-ubsan-libc: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(LIBC_TEST_UBSAN_AUDIT) \
                   $(LIBC_TEST_UBSAN_DEBUG_AUDIT) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB) \
                   $(SLOPLIBC_UBSAN_DEBUG_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" AR="$(AR)" UBSAN_FLAGS="$(UBSAN_FLAGS)" LDFLAGS="$(LDFLAGS) -Wl,--wrap=free" \
	    SLOPLIBC_UBSAN_START="$(SLOPLIBC_UBSAN_START)" SLOPLIBC_UBSAN_LIB="$(SLOPLIBC_UBSAN_LIB)" \
	    SLOPLIBC_UBSAN_DEBUG_LIB="$(SLOPLIBC_UBSAN_DEBUG_LIB)" LIBC_TEST_SRCS="$(LIBC_TEST_SRCS)" \
	    $(PYTHON) tests/slopcc/ubsan_libc.py

# 14k's differential fuzzer: generated programs whose undefined behaviour is known by
# construction (or which have none), slopcc's trap or no trap compared with GCC's.
slopcc-ubsan-fuzz: $(BUILD)/.audit-slopcc $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" UBSAN_FLAGS="$(UBSAN_FLAGS)" \
	    LDFLAGS="$(LDFLAGS)" SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/ubsan_fuzz.py

# 14e's second acceptance test, which needed 14f (README §13, §14): libc-test linked
# against sloplibc with its maths and printf compiled by slopcc, and run. The links need
# --wrap=free like $(LIBC_TEST)'s: libc-test-env.c defines __wrap_free.
slopcc-libc-math: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(LIBC_TEST_OBJS)
	@BUILD="$(BUILD)" CC="$(CC)" AR="$(AR)" LDFLAGS="$(LDFLAGS) -Wl,--wrap=free" \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    LIBC_TEST_OBJS="$(LIBC_TEST_OBJS)" $(PYTHON) tests/slopcc/libc_math.py

# The slopcc build of sloplibc and libc-test (14i, D-145, README §15) and of every other
# C component (14j, D-149, README §17; variables SLOPB_*):
# scripts/slopcc-libc.mk run and checked by scripts/slopcc-build.py, which writes
# SLOPB_STAMP (SLOPB/.built, the hashes of the checked files) only when the check passes.
$(SLOPB_STAMP): $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                $(BUILD)/.audit-sloparc $(addprefix $(SLOPB_TOOLS)/,slopcc slopas sloparc slopld) \
                $(SLOPB_SRCS) $(SLOPB_HEADERS) $(BUILD_FILES) \
                scripts/slopcc-libc.mk scripts/slopcc-build.py scripts/slopcc-record.sh
	@$(PYTHON) scripts/slopcc-build.py build $(SLOPB) scripts/slopcc-libc.mk all \
	    --name slopcc-libc --sources "$(SLOPB_SRCS)" --source-dirs "$(SLOPB_SOURCE_DIRS)" \
	    --outputs "$(SLOPB_START) $(SLOPB_LIB) $(SLOPB_DEBUG_LIB) $(SLOPB_LIBC_TEST) $(SLOPB_LIBC_TEST_DEBUG) $(SLOPB_CRYPTO_LIB) $(SLOPB_UBSAN_START) $(SLOPB_UBSAN_LIBS) $(addprefix $(SLOPB)/bin/,$(SLOPB_ALL_PROGRAMS))" \
	    $(foreach t,slopcc slopas sloparc slopld,--tool $(t)=$(SLOPB_TOOLS)/$(t)) \
	    SLOPB=$(SLOPB) SLOPB_OPT=$(SLOPB_OPT) \
	    SLOPB_CPPFLAGS="$(SLOPB_CPPFLAGS)" SLOPB_LIBC_OBJS="$(SLOPB_LIBC_OBJS)" \
	    SLOPB_LIBC_DEBUG_OBJS="$(SLOPB_LIBC_DEBUG_OBJS)" \
	    SLOPB_LIBC_TEST_OBJS="$(SLOPB_LIBC_TEST_OBJS)" \
	    SLOPB_LIBC_TEST_DEBUG_OBJS="$(SLOPB_LIBC_TEST_DEBUG_OBJS)" $(SLOPB_COMPONENT_VARS)

# The ELF audit of the two programs, outside the restricted build (it compiles nothing).
# A static pattern rule over the stamps, not a pattern rule: slopcc-diff and
# slopld-diff take every `.audit-*` target of `make -pq` as a stamp to build. The account
# tools' stamps have the rule below (14j), so they are left out here.
$(filter-out $(SLOPB_ACCOUNT_AUDITS),$(SLOPB_AUDITS)): $(BUILD)/.audit-slopb$(SLOPB_OPT)-%: \
        $(SLOPB_STAMP) scripts/elf-audit.py
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/audit-slopb$(SLOPB_OPT)-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPB)/bin/$*.map $(SLOPB)/bin/$*
	@touch $@
	@echo "slopcc-libc: $*: audited"

# The account tools that go into images (14j): the audit and, as in the GCC build, no
# test-only hook (D-083); both outside the restricted build (they compile nothing).
$(SLOPB_ACCOUNT_AUDITS): $(BUILD)/.audit-slopb$(SLOPB_OPT)-%: $(SLOPB_STAMP) scripts/elf-audit.py \
                         scripts/check-no-test-hooks.sh
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/audit-slopb$(SLOPB_OPT)-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPB)/bin/$*.map $(SLOPB)/bin/$*
	@$(BUILD_STEP) $(LOGS)/test-hooks-slopb$(SLOPB_OPT)-$*.log \
	    scripts/check-no-test-hooks.sh $(SLOPB)/bin/$*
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
                     $(LIBC_TEST_AUDIT) $(LIBC_TEST_DEBUG_AUDIT) $(SLOPCRYPTO_LIB) \
                     $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB) $(SLOPLIBC_UBSAN_DEBUG_LIB) \
                     $(SLOPCRYPTO_UBSAN_LIB) \
                     $(addprefix $(BUILD)/.audit-,$(filter-out thread-fault,$(SLOPB_ALL_PROGRAMS))) \
                     $(THREAD_FAULT)
	@$(SLOPB_VERIFY)
	@BUILD="$(BUILD)" SLOPB="$(SLOPB)" $(PYTHON) tests/slopcc/libc_compare.py

# The build check against small builds that try to get other tools' code in (14i).
slopcc-build-check-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                         $(BUILD)/.audit-sloparc
	@BUILD="$(BUILD)" CC="$(CC)" $(PYTHON) tests/slopcc/slopcc_build_check_test.py
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" $(PYTHON) tests/slopcc/slopcc_libc_target_test.py

# The comparison against pairs of small builds that differ in one property each (14i).
slopcc-libc-compare-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                          $(BUILD)/.audit-sloparc
	@BUILD="$(BUILD)" CC="$(CC)" AR="$(AR)" $(PYTHON) tests/slopcc/libc_compare_test.py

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

# 14l (D-151, README §18): the stage-2 compiler and assembler, slopcc and slopas compiled
# by slopcc with -O0 and with -O1 (and linked against a sloplibc built the same way),
# each in its own tree SLOPCC2-O0 and SLOPCC2-O1, made and checked by the same
# scripts/slopcc-build.py from scripts/slopcc-stage2.mk; make slopcc-opt-gain measures
# them. The sources: every C or assembly source of their objects and of libsloplibc.a.
# Since 14m (D-152, README §19) the trees also hold slopld and sloparc: the whole
# toolchain, stage 2 of the self-hosting check below.
SLOPCC2      := $(abspath $(BUILD))/slop-stage2
SLOPCC2_OBJS := $(sort $(SLOPLIBC_OBJS) $(SLOPLIBC_START) $(SLOPCC_OBJS) $(SLOPAS_OBJS) \
                  $(SLOPLD_OBJS) $(SLOPARC_OBJS) $(CC_COMMAND_OBJS))
SLOPCC2_SRCS := $(foreach o,$(patsubst $(OBJ)/%.o,%,$(SLOPCC2_OBJS)),\
                  $(firstword $(wildcard $(o).c $(o).S)))
SLOPCC2_HEADERS := $(sort $(wildcard sloplibc/include/*.h sloplibc/include/*/*.h \
                     sloplibc/arch/x86_64/*.h sloplibc/src/*.h slopcc/*.h))
# The directories the stage-2 builds read (D-151 choice 24), by 14j's rule: the top
# directories of their sources (slopcc, sloplibc) and of their -I options (sloplibc,
# slopinit, sloplog; no stage-2 source reads a header of the last two), and scripts
# for the makefile. The driver replays from a copy of them, so one left out fails the
# replay.
SLOPCC2_SOURCE_DIRS := slopcc sloplibc slopinit sloplog scripts
# The outputs and the make variables of a stage tree: $(call slopcc2_vars,DIR,LEVEL).
slopcc_tools = $(addprefix $(1)/bin/,slopcc slopas slopld sloparc cc)
slopcc2_vars = SLOPB=$(1) SLOPB_OPT=-$(2) SLOPB_CPPFLAGS="$(SLOPB_CPPFLAGS)" \
    SLOPB_LIBC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPLIBC_OBJS))" \
    SLOPB_SLOPCC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPCC_OBJS))" \
    SLOPB_SLOPAS_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPAS_OBJS))" \
    SLOPB_SLOPLD_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPLD_OBJS))" \
    SLOPB_SLOPARC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPARC_OBJS))" \
    SLOPB_CC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(CC_COMMAND_OBJS))"

$(SLOPCC2)-%/.built: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                     $(BUILD)/.audit-sloparc $(SLOPCC2_SRCS) $(SLOPCC2_HEADERS) $(BUILD_FILES) \
                     scripts/slopcc-stage2.mk scripts/slopcc-build.py scripts/slopcc-record.sh
	@$(PYTHON) scripts/slopcc-build.py build $(SLOPCC2)-$* scripts/slopcc-stage2.mk all \
	    --name slopcc-stage2-$* --sources "$(SLOPCC2_SRCS)" \
	    --source-dirs "$(SLOPCC2_SOURCE_DIRS)" \
	    --outputs "$(call slopcc_tools,$(SLOPCC2)-$*)" \
	    --tool slopcc=$(SLOPCC) --tool slopas=$(SLOPAS) --tool sloparc=$(SLOPARC) \
	    --tool slopld=$(SLOPLD) $(call slopcc2_vars,$(SLOPCC2)-$*,$*)

slopcc-stage2: $(SLOPCC2)-O0/.built $(SLOPCC2)-O1/.built

# 14m (D-152, README §19): self-hosting. Stage 1 is the GCC build of slopcc, slopas,
# slopld and sloparc ($(BIN)); stage 2 the tree SLOPCC2-LEVEL above, made by stage 1;
# stage 3 the tree SLOPCC3-LEVEL, made by the same scripts/slopcc-stage2.mk and the same
# driver with stage 2's four tools (--tool), stage 2 verified first. Each stage's
# libsloplibc.a and start.o are compiled by the stage before it, as are its tools.
# slopcc-selfhost then audits every tool binary of stages 2 and 3 and compares the two
# trees byte for byte (slopcc-build.py compare --b-tools), for -O0 (the default)
# and -O1.
SLOPCC3 := $(abspath $(BUILD))/slop-stage3
$(SLOPCC3)-%/.built: $(SLOPCC2)-%/.built $(SLOPCC2_SRCS) $(SLOPCC2_HEADERS) $(BUILD_FILES) \
                     scripts/slopcc-stage2.mk scripts/slopcc-build.py scripts/slopcc-record.sh
	@$(PYTHON) scripts/slopcc-build.py verify $(SLOPCC2)-$* --name slopcc-stage3-$*
	@$(PYTHON) scripts/slopcc-build.py build $(SLOPCC3)-$* scripts/slopcc-stage2.mk all \
	    --name slopcc-stage3-$* --sources "$(SLOPCC2_SRCS)" \
	    --source-dirs "$(SLOPCC2_SOURCE_DIRS)" \
	    --outputs "$(call slopcc_tools,$(SLOPCC3)-$*)" \
	    $(foreach t,slopcc slopas sloparc slopld,--tool $(t)=$(SLOPCC2)-$*/bin/$(t)) \
	    $(call slopcc2_vars,$(SLOPCC3)-$*,$*)

slopcc-stage3: $(SLOPCC3)-O0/.built $(SLOPCC3)-O1/.built

slopcc-selfhost: $(SLOPCC3)-O0/.built $(SLOPCC3)-O1/.built scripts/elf-audit.py
	@mkdir -p $(LOGS)
	@for d in $(foreach l,O0 O1,$(SLOPCC2)-$(l) $(SLOPCC3)-$(l)); do \
	    $(PYTHON) scripts/slopcc-build.py verify $$d --name slopcc-selfhost || exit 1; \
	    for t in slopcc slopas slopld sloparc cc; do \
	        $(PYTHON) scripts/elf-audit.py --map $$d/bin/$$t.map $$d/bin/$$t \
	            > $(LOGS)/audit-selfhost-$$(basename $$d)-$$t.log 2>&1 || \
	            { cat $(LOGS)/audit-selfhost-$$(basename $$d)-$$t.log; \
	              echo "slopcc-selfhost: FAIL: ELF audit of $$d/bin/$$t"; exit 1; }; \
	    done; \
	done
	@echo "slopcc-selfhost: ELF audit passed on the 20 tool binaries of stages 2 and 3"
	@for l in O0 O1; do \
	    $(PYTHON) scripts/slopcc-build.py compare $(SLOPCC2)-$$l $(SLOPCC3)-$$l \
	        --b-tools $(SLOPCC2)-$$l/bin --name slopcc-selfhost-$$l || exit 1; \
	done
	@echo "slopcc-selfhost: PASS (stage 2 = stage 3 byte for byte, -O0 and -O1)"

# 14n (D-219, README section 20): the compiler as SPAM packages. slopcc-packages puts
# together, below SLOPCC_PACKAGES, the trees a key holder signs with `spam package` (the
# starting package slopcc-bootstrap, slopcc and slophello) and the recipes of the last two.
# It signs nothing and reads no key. The tools are stage 2's, without optimisation, and
# slophello is the slopcc build's; all are audited here or by their own stamps.
SLOPCC_PACKAGES := $(BUILD)/slopcc-packages
SLOPCC_PACKAGES_OBJS = $(patsubst $(OBJ)/%,%,$(1))
ifneq ($(SLOPB_OPT),)
# The one published recipe has no -O1. Ask the default graph to check its
# own prerequisites, including when the image requests the manifest directly.
# Finish the shared stage-2 prerequisite before starting the nested make.
.PHONY: slopcc-package-default
$(SLOPCC_PACKAGES)/SHA256SUMS: slopcc-package-default
slopcc-package-default: $(SLOPCC2)-O0/.built
	@$(MAKE) --no-print-directory SLOPB_OPT= slopcc-packages
else
$(SLOPCC_PACKAGES)/SHA256SUMS: $(SLOPCC2)-O0/.built $(SLOPB_AUDITS) LICENSE \
        slophello/slophello.c scripts/elf-audit.py scripts/make-slopcc-packages.py \
        $(wildcard spam/recipes/*/*)
	@$(PYTHON) scripts/slopcc-build.py verify $(SLOPCC2)-O0 --name slopcc-packages
	@$(SLOPB_VERIFY)
	@mkdir -p $(LOGS)
	@for t in slopcc slopas slopld sloparc cc; do \
	    $(BUILD_STEP) $(LOGS)/audit-slopcc-packages-$$t.log \
	        $(PYTHON) scripts/elf-audit.py --map $(SLOPCC2)-O0/bin/$$t.map \
	            $(SLOPCC2)-O0/bin/$$t || exit 1; \
	done
	@$(PYTHON) scripts/make-slopcc-packages.py $(SLOPCC_PACKAGES) --stage2 $(SLOPCC2)-O0 \
	    --slophello $(SLOPB)/bin/slophello --sources "$(SLOPCC2_SRCS) $(SLOPCC2_HEADERS)" \
	    --sloplibc "$(call SLOPCC_PACKAGES_OBJS,$(SLOPLIBC_OBJS))" \
	    --slopcc "$(call SLOPCC_PACKAGES_OBJS,$(SLOPCC_OBJS))" \
	    --slopas "$(call SLOPCC_PACKAGES_OBJS,$(SLOPAS_OBJS))" \
	    --slopld "$(call SLOPCC_PACKAGES_OBJS,$(SLOPLD_OBJS))" \
	    --sloparc "$(call SLOPCC_PACKAGES_OBJS,$(SLOPARC_OBJS))" \
	    --cc "$(call SLOPCC_PACKAGES_OBJS,$(CC_COMMAND_OBJS))"
endif
slopcc-packages: $(SLOPCC_PACKAGES)/SHA256SUMS
	@$(PYTHON) scripts/make-slopcc-packages.py $(SLOPCC_PACKAGES) --verify \
	    --sources "$(SLOPCC2_SRCS) $(SLOPCC2_HEADERS)"

# Regression test for #402: the prepared-tree verifier must reject missing or changed
# payloads, unexpected paths and wrong modes, and pass again when they are restored.
slopcc-packages-test:
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" MAKE="$(MAKE)" \
	    $(PYTHON) tests/slopcc/slopcc_packages_test.py

# The whole chain inside Slopinux: the starting package in a test repository, spam build
# makes slopcc from source, slopcc is published there, and a second recipe builds slophello
# with it, which is installed and run; both results byte for byte those of slopcc-packages.
# Deadline: D-081's rule over the slowest measured TCG run (TESTING.md): 4 x 98 s -> 420 s.
SLOPCC_PACKAGE_INITRAMFS := $(BUILD)/slopcc-package-initramfs.cpio
$(SLOPCC_PACKAGE_INITRAMFS): $(SLOPCC_PACKAGES)/SHA256SUMS $(BUILD)/.audit-spam-build-selftest \
        $(BUILD)/.audit-spam $(SLOPSH_AUDIT) $(SLOPBOX_AUDIT) scripts/make-spam-build-initramfs.py \
        scripts/mkcpio.py
	@BUILD="$(BUILD)" $(PYTHON) scripts/make-spam-build-initramfs.py slopcc-package

slopcc-package-initramfs: $(SLOPCC_PACKAGE_INITRAMFS)
run-test-slopcc-package: $(SLOPCC_PACKAGE_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPCC_PACKAGE_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,420)" LABEL="QEMU boot (slopcc package)" \
	    BANNER="slopcc-package-selftest: PASS (" scripts/run-qemu.sh test

# The comparison of slopcc-selfhost against planted differences in copies of the -O0
# trees (14m): each must fail it, and pass again once taken out.
slopcc-selfhost-compare-test: $(SLOPCC3)-O0/.built
	@BUILD="$(BUILD)" SLOPCC2="$(SLOPCC2)" SLOPCC3="$(SLOPCC3)" PYTHON="$(PYTHON)" \
	    $(PYTHON) tests/slopcc/selfhost_compare_test.py

# 14m: "stage 2 passes every slopcc test" (D-152, README §19). The slopcc build of 14i to
# 14k made again by stage 2's tools (-O0) in its own tree SLOPB2, with the same SLOPB_OPT,
# which must equal SLOPB (build/slop) byte for byte: so every suite that runs on build/slop (slopcc-libc-test,
# slopcc-libc-compare, slopcc-libc-repro, the QEMU boots) has run on what stage 2 makes.
SLOPB2 := $(abspath $(BUILD))/slop$(SLOPB_OPT)-by-stage2
slopcc-stage-ir: $(SLOPCC2)-O0/.built
	@mkdir -p $(LOGS)
	@set -e; n=1; for stage in $(BIN) $(SLOPCC2)-O0/bin; do \
	    $$stage/slopcc --dump-ir -fsanitize=undefined,float-cast-overflow \
	        -fsanitize-trap=all tests/slopcc/stage-ir.c.in > $(LOGS)/stage-$$n.ir; \
	    n=2; \
	done; cmp $(LOGS)/stage-1.ir $(LOGS)/stage-2.ir

slopcc-libc-stage2: $(SLOPB_STAMP) slopcc-selfhost slopcc-stage-ir
	@$(MAKE) --no-print-directory SLOPB=$(SLOPB2) SLOPB_OPT=$(SLOPB_OPT) SLOPB_TOOLS=$(SLOPCC2)-O0/bin \
	    $(SLOPB2)/.built
	@$(PYTHON) scripts/slopcc-build.py compare $(SLOPB) $(SLOPB2) \
	    --b-tools $(SLOPCC2)-O0/bin --name slopcc-libc-stage2

# The measured gain (Stage 8 criterion 12.6): the stage-2 builds compile every C source
# of libsloplibc.a, their instructions counted under qemu-x86_64; and slopcc's .text.
SLOPCC2_LIBC_C_SRCS := $(foreach o,$(patsubst $(OBJ)/%.o,%,$(SLOPLIBC_OBJS)),$(wildcard $(o).c))
slopcc-opt-gain: slopcc-stage2 $(QEMU_INSN_COUNT) $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas
	@BUILD="$(BUILD)" SLOPCC2="$(SLOPCC2)" LIBC_C_SRCS="$(SLOPCC2_LIBC_C_SRCS)" \
	    SLOPB_CPPFLAGS="$(SLOPB_CPPFLAGS)" QEMU_INSN_COUNT="$(QEMU_INSN_COUNT)" \
	    $(PYTHON) tests/slopcc/opt_gain.py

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
SLOPCC_HOST_SUITES := slophello-test-slopcc slopfetch-test-slopcc thread-fault-test-slopcc \
                      slopbox-test-slopcc slopsh-test-slopcc \
                      sloplog-test-slopcc slopinit-test-slopcc logfwd-test-slopcc \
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
                            sloplog-test-ubsan-slopcc slopbox-test-ubsan-slopcc \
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
slopcc-libc-opt: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                 $(BUILD)/.audit-sloparc
	@$(MAKE) --no-print-directory SLOPB_OPT=-O1 slopcc-libc

slopcc-slopsh-opt-test: slopcc-libc-opt $(BUILD)/.audit-spam
	@$(MAKE) --no-print-directory SLOPB_OPT=-O1 $(SLOPCC_LAST_SUITES)

slopcc-components-ubsan-test: \
    $(filter-out $(SLOPCC_LAST_SUITES),$(SLOPCC_UBSAN_HOST_SUITES)) \
    .WAIT slopsh-test-ubsan-slopcc

slophello-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ scripts/tests/slophello-test.sh

slopfetch-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ $(PYTHON) scripts/tests/slopfetch-test.py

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

sloplog-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPLOG_TEST_POLL_LIMIT="$(or $(SLOPLOG_TEST_POLL_LIMIT),20)" \
	    SLOPLOG_TEST_QUERY_LIMIT="$(or $(SLOPLOG_TEST_QUERY_LIMIT),10)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) scripts/tests/sloplog-test.py

slopinit-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ scripts/tests/slopinit-test.sh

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
	@scripts/tests/suite-time.sh $@ timeout 600 $(SLOPB_RUN)/bin/resolv-test fuzz $(SLOPNET_FUZZ_CASES)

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
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ scripts/tests/ubsan-trap-test.sh

libc-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" \
	    LIBC_TEST_SUITES="slopcc-ubsan=$(SLOPB)/bin/libc-test-ubsan slopcc-ubsan-debug=$(SLOPB)/bin/libc-test-ubsan-debug" \
	    scripts/tests/suite-time.sh $@ scripts/tests/libc-test.sh

malloc-debug-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" MALLOC_DEBUG_BUILDS=ubsan scripts/tests/suite-time.sh $@ scripts/tests/malloc-debug-test.sh

sloplog-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPLOG_LOGD="$(SLOPB)/bin/sloplogd-ubsan" \
	    SLOPLOG_RATELIMIT_TEST="$(SLOPB)/bin/ratelimit-test-ubsan" \
	    SLOPLOG_TEST_POLL_LIMIT="$(or $(SLOPLOG_TEST_POLL_LIMIT),20)" \
	    SLOPLOG_TEST_QUERY_LIMIT="$(or $(SLOPLOG_TEST_QUERY_LIMIT),10)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) scripts/tests/sloplog-test.py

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

$(SLOPCC_STAGE6_ROOT_IMAGE): $(SLOPB_AUDITS) scripts/make-stage6-root-image.sh \
                             scripts/make-disk-image.sh \
                             $(wildcard $(STAGE6_CONFIG)/available/*.conf) \
                             $(wildcard $(STAGE6_CONFIG)/enabled/*.conf) \
                             $(shell find $(STAGE6_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image-slopcc.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-stage6-root-image.sh $(SLOPB)/bin $(STAGE6_CONFIG) \
	    $(STAGE6_OVERLAY) $@ $(BUILD)/rootfs-stage6-slopcc$(SLOPB_OPT)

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

$(SLOPCC_STAGE6_ROOT_IMAGE_UBSAN): $(SLOPB_UBSAN_BIN_STAMP) scripts/make-stage6-root-image.sh \
                                   scripts/make-disk-image.sh \
                                   $(wildcard $(STAGE6_CONFIG)/available/*.conf) \
                                   $(wildcard $(STAGE6_CONFIG)/enabled/*.conf) \
                                   $(shell find $(STAGE6_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image-ubsan-slopcc.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-stage6-root-image.sh $(SLOPB_UBSAN_BIN) $(STAGE6_CONFIG) \
	    $(STAGE6_OVERLAY) $@ $(BUILD)/rootfs-stage6-ubsan-slopcc$(SLOPB_OPT)

slopcc-components-ubsan-images: $(SLOPCC_LIBC_TEST_UBSAN_INITRAMFS) \
                                $(SLOPCC_SLOPINIT_UBSAN_INITRAMFS) \
                                $(SLOPCC_LOGIN_UBSAN_INITRAMFS) $(SLOPCC_STAGE6_ROOT_IMAGE_UBSAN)

# slopld against GNU ld on every C link of the build (14h, D-141): both binaries audited,
# the same members, sections and symbols, every relocation checked against the psABI,
# harmless programs run from both. Every ELF-audit stamp is a prerequisite: a second make
# started by the test would build the same files beside this one (make -j check).
slopld-diff: all $(PROBE) \
             $(sort $(filter $(BUILD)/.audit-%,$(foreach v,$(filter %_AUDIT %_AUDITS,$(.VARIABLES)),$($(v)))))
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/ld_diff.py

# slopld (14h, D-141): the cases of tests/slopcc/ld/ with exact results (each relocation
# type at its limits, layout, map, symbol rules, archives, what is refused), malformed
# objects and archives, the command line, files and limits; on slopld and slopld-ubsan.
slopld-test: $(BUILD)/.audit-slopld $(BUILD)/.audit-slopld-ubsan $(BUILD)/.audit-sloparc \
             $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" $(PYTHON) tests/slopcc/test_ld.py

# Generated, mutated and garbage objects and archives through the UBSan builds of
# slopld's and sloparc's code (14h, D-141; tests/slopcc/ld-fuzz.c); the accepted links
# it saves are checked against the relocation model, readelf and the ELF audit.
slopld-fuzz: $(BUILD)/.audit-slopld-fuzz $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(SLOPCRYPTO_LIB) \
             $(SLOPLD_OBJS)
	@rm -rf $(BUILD)/test/slopld/fuzz
	@mkdir -p $(BUILD)/test/slopld/fuzz
	@timeout 900 $(SLOPLD_FUZZ) $(SLOPLD_FUZZ_CASES) -w$(BUILD)/test/slopld/fuzz \
	    $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(SLOPCRYPTO_LIB) $(SLOPLD_OBJS)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/ld_fuzz_check.py $(BUILD)/test/slopld/fuzz

# sloparc (14h, D-141): every archive of the build made again by sloparc and compared
# with `ar rcsD`; hand-made archives read by ar t, nm -s, GNU ld and slopld;
# determinism; every diagnostic; on sloparc and sloparc-ubsan. The archives are
# prerequisites: the test only reads them and never builds (make -j check).
SLOPARC_LIBS := $(SLOPLIBC_LIB) $(SLOPLIBC_DEBUG_LIB) $(SLOPLIBC_UBSAN_LIB) \
                $(SLOPLIBC_UBSAN_DEBUG_LIB) $(SLOPCRYPTO_LIB) $(SLOPCRYPTO_UBSAN_LIB)
sloparc-test: $(BUILD)/.audit-sloparc $(BUILD)/.audit-sloparc-ubsan $(BUILD)/.audit-slopld \
              $(SLOPARC_LIBS)
	@BUILD="$(BUILD)" AR="$(AR)" MAKE="$(MAKE)" SLOPARC_LIBS="$(SLOPARC_LIBS)" \
	    $(PYTHON) tests/slopcc/test_arc.py

# 14m: "stage 2 passes every slopcc test" (D-152 choices 6, 7 and 12, README §19). Every
# slopcc suite of make check that runs slopcc, slopas, slopld or sloparc, again with stage
# 2's (-O0) through SLOPCC_TOOLS, and then those of slopcc-opt-suites with SLOPCC_OPT=-O1
# on stage 2 too. CI jobs of their own run them, as 14j's slopcc-components-test: they do
# not fit into make check's time limit there, nor with a margin into one job, so two jobs
# share them: slopcc-stage2-suites has the plain runs, slopcc-stage2-opt-suites the -O1
# runs and one of the two long plain fuzzers (SLOPCC_STAGE2_SECOND), for about equal time.
# Each suite is a target, stage2-NAME or stage2-opt-NAME, so that they run side by side,
# one failure does not hide the others (-k) and each prints its time and result
# (suite-time.sh). The two runs of a suite share its scratch directory, so .WAIT separates
# them, the first job's target runs first when both are goals, and goals named beside
# these run before them.
# First, stage2-no-tools-NAME: each suite must fail when SLOPCC_TOOLS names no directory;
# stage2-NAME, which differs in nothing else, shows that the missing tools are why.
# make slopcc-stage2-suites-check (in make check) compares this list with make check's
# suites; the suites left out are there, each with its reason. slopcc-ubsan-libc is first
# because it is one long sequence of single programs.
SLOPCC_STAGE2_SUITES := slopcc-ubsan-libc slopcc-test slopcc-diff slopcc-fuzz \
    slopcc-parse-test slopcc-parse slopcc-sema-test slopcc-sema slopcc-sema-diff \
    slopcc-run-test slopcc-codegen-test slopcc-codegen-fuzz slopcc-codegen-sources \
    slopcc-float-consts slopcc-abi-matrix slopcc-libc-math slopas-test slopas-diff \
    slopas-fuzz slopld-diff slopld-test sloparc-test slopcc-cc-test slopcc-ubsan-test slopcc-ubsan-fuzz \
    slopcc-ubsan-sources slopcc-opt-test slopcc-codegen-fuzz-opt qemu-insn-count-test \
    slopcc-build-check-test slopcc-libc-compare-test
SLOPCC_STAGE2_SECOND   := stage2-slopcc-codegen-fuzz
SLOPCC_STAGE2_RUNS     := $(SLOPCC_STAGE2_SUITES:%=stage2-%)
SLOPCC_STAGE2_OPT_RUNS := $(SLOPCC_OPT_SUITES:%=stage2-opt-%)
SLOPCC_NO_TOOLS_RUNS   := $(SLOPCC_STAGE2_SUITES:%=stage2-no-tools-%)
# What the suites need, built before the first of them starts, so that two of their makes
# never build one file: all and every audit stamp (as slopld-diff), then the rest.
SLOPCC_STAGE2_NEEDS := all $(PROBE) \
    $(sort $(filter $(BUILD)/.audit-%,$(foreach v,$(filter %_AUDIT %_AUDITS,$(.VARIABLES)),$($(v))))) \
    $(SLOPARC_LIBS) $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(LIBC_TEST_OBJS) $(SLOPLIBC_UBSAN_START) \
    $(SLOPLIBC_UBSAN_LIB) $(SLOPLIBC_UBSAN_DEBUG_LIB) $(QEMU_INSN_COUNT) qemu-insn-count-check \
    $(filter check slopcc-opt-suites $(SLOPCC_STAGE2_SUITES),$(MAKECMDGOALS))
.PHONY: slopcc-stage2-suites-check $(SLOPCC_NO_TOOLS_RUNS) $(SLOPCC_STAGE2_RUNS) \
        $(SLOPCC_STAGE2_OPT_RUNS)
slopcc-stage2-suites: slopcc-selfhost .WAIT $(SLOPCC_NO_TOOLS_RUNS) .WAIT \
                      $(filter-out $(SLOPCC_STAGE2_SECOND),$(SLOPCC_STAGE2_RUNS))
	@echo "$@: PASS ($(words $(filter stage2-slop% stage2-qemu%,$^)) suites on stage 2's tools; slopcc-stage2-opt-suites runs the rest)"

slopcc-stage2-opt-suites: $(SLOPCC_STAGE2_SECOND) .WAIT $(SLOPCC_STAGE2_OPT_RUNS)
	@echo "$@: PASS ($(words $(SLOPCC_STAGE2_OPT_RUNS)) suites with -O1 and $(words $(SLOPCC_STAGE2_SECOND)) more on stage 2's tools; slopcc-stage2-suites runs the rest)"

$(SLOPCC_STAGE2_SECOND) $(SLOPCC_STAGE2_OPT_RUNS): | $(filter slopcc-stage2-suites,$(MAKECMDGOALS))

$(SLOPCC_STAGE2_RUNS): stage2-%: $(SLOPCC2)-O0/.built $(SLOPCC_STAGE2_NEEDS)
	@SLOPCC_TOOLS=$(SLOPCC2)-O0/bin SLOPCC_LIMITS=stage2 scripts/tests/suite-time.sh $@ \
	    $(MAKE) --no-print-directory $*

$(SLOPCC_STAGE2_OPT_RUNS): stage2-opt-%: $(SLOPCC2)-O0/.built $(SLOPCC_STAGE2_NEEDS)
	@SLOPCC_TOOLS=$(SLOPCC2)-O0/bin SLOPCC_LIMITS=stage2 SLOPCC_OPT=-O1 \
	    scripts/tests/suite-time.sh $@ $(MAKE) --no-print-directory $*

$(SLOPCC_NO_TOOLS_RUNS): stage2-no-tools-%: $(SLOPCC_STAGE2_NEEDS)
	@if SLOPCC_TOOLS=$(BUILD)/no-such-tools $(MAKE) --no-print-directory $* \
	        > $(LOGS)/$@.log 2>&1; then \
	    echo "$@: FAIL: $* passes without the tools SLOPCC_TOOLS names"; exit 1; \
	fi
	@echo "$@: $* fails without its tools, as it must"

slopcc-limits-test:
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/limits_test.py

slopcc-stage2-suites-check:
	@$(PYTHON) scripts/tests/stage2-suites-check.py "$(MAKE_COMMAND)"

slopcc-parse-fuzz: $(BUILD)/.audit-slopcc-parse-fuzz
	@rm -rf $(BUILD)/test/slopcc/parse-fuzz
	@mkdir -p $(BUILD)/test/slopcc/parse-fuzz/gcc
	@timeout 900 $(SLOPCC_PARSE_FUZZ) $(SLOPCC_PARSE_FUZZ_CASES) \
	    -w$(BUILD)/test/slopcc/parse-fuzz -Isloplibc/include -Isloplibc/arch/x86_64 \
	    -Islopinit -Isloplog $(filter %.c,$(SLOPCC_FUZZ_SOURCES))
	@CC="$(CC)" $(PYTHON) tests/slopcc/fuzz_gcc_check.py $(BUILD)/test/slopcc/parse-fuzz/gcc

# slopas (14g, D-142): hand-written cases with exact expected bytes, objects,
# diagnostics and options, on slopas and slopas-ubsan.
slopas-test: $(SLOPAS_AUDITS)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/test_slopas.py

# slopas: objects of slopas and GNU as compared for the assembly of every
# C source of every audited binary ($(CC) -S with its real options), sloplibc's .S files
# and the code generator's run-test programs (docs/slopcc/README.md §11).
slopas-diff: $(SLOPAS_AUDITS) $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/slopas_diff.py

# slopas: grammar-directed programs from the instruction table compared with GNU as, then
# generated, mutated and garbage inputs through the UBSan build (docs/slopcc/README.md §11).
slopas-fuzz: $(SLOPAS_AUDITS)
	@timeout $$($(PYTHON) tests/slopcc/limits.py slopas-fuzz) env BUILD="$(BUILD)" \
	    $(PYTHON) tests/slopcc/slopas_fuzz_gas.py $(SLOPAS_FUZZ_GAS_CASES)
	@rm -rf $(BUILD)/test/slopas/fuzz
	@mkdir -p $(BUILD)/test/slopas/fuzz
	@timeout 900 $(SLOPAS_FUZZ) $(SLOPAS_FUZZ_CASES) -w$(BUILD)/test/slopas/fuzz \
	    -x$(SLOPCC_TOOLS)/slopas tests/slopcc/as/obj/*.s

# Header dependencies generated by -MMD.
-include $(SLOPCC_OBJS:.o=.d) $(SLOPCC_UBSAN_OBJS:.o=.d) $(SLOPCC_PP_FUZZ_OBJS:.o=.d) \
    $(SLOPCC_PARSE_FUZZ_OBJS:.o=.d) $(SLOPCC_SEMA_FUZZ_OBJS:.o=.d) $(SLOPAS_OBJS:.o=.d) \
    $(SLOPAS_UBSAN_OBJS:.o=.d) $(SLOPAS_FUZZ_OBJS:.o=.d) $(SLOPLD_OBJS:.o=.d) \
    $(SLOPLD_UBSAN_OBJS:.o=.d) $(SLOPARC_OBJS:.o=.d) $(SLOPARC_UBSAN_OBJS:.o=.d) \
    $(SLOPLD_FUZZ_OBJS:.o=.d) $(CC_COMMAND_OBJS:.o=.d) $(CC_COMMAND_UBSAN_OBJS:.o=.d)
