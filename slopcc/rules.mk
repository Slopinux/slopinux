# Rules of slopcc, read by the top Makefile after every vars.mk.

.PHONY: slopcc slopcc-test slopcc-diff slopcc-fuzz slopcc-parse-test slopcc-parse \
    slopcc-parse-fuzz slopcc-sema-test slopcc-sema slopcc-sema-diff slopcc-sema-fuzz \
    slopcc-codegen-test slopcc-codegen-fuzz slopcc-codegen-fuzz-opt slopcc-codegen-sources \
    slopcc-opt-test slopcc-opt-suites qemu-insn-count qemu-insn-count-check \
    qemu-insn-count-test slopcc-stage2 slopcc-opt-gain slopcc-stage3 slopcc-selfhost \
    slopcc-selfhost-compare-test slopcc-stage2-suites slopcc-stage2-opt-suites \
    slopcc-run-test slopcc-float-consts slopcc-abi-matrix slopcc-libc-math slopas \
    slopas-test slopas-diff slopas-fuzz slopld-diff slopld-test sloparc-test slopld-fuzz \
    slopcc-cc-test slopcc-packages-test slopcc-ubsan-test slopcc-ubsan-fuzz \
    slopcc-ubsan-sources slopcc-ubsan-libc slopcc-packages slopcc-stage-ir \
    slopcc-limits-test

# The suites that read the sources and the build of the whole system (D-253, group B). In
# slopcc's own repository, where sdk.mk sets SDK, make check leaves them out: they run in a
# checkout of Slopinux/slopinux there (slopcc/repository/settings.mk).
SLOPCC_SYSTEM_SUITES := slopcc-diff slopcc-parse slopcc-sema slopcc-codegen-sources \
    slopcc-ubsan-sources slopas-diff slopld-diff sloparc-test slopcc-libc-math \
    slopcc-ubsan-libc slopcc-stage2-suites-check
SLOPCC_NOT_HERE := $(if $(filter file,$(origin SDK)),$(SLOPCC_SYSTEM_SUITES))

ALL_TARGETS += $(SLOPCC_AUDITS) $(SLOPAS_AUDITS)
CHECK_TARGETS += $(filter-out $(SLOPCC_NOT_HERE), \
    slopcc-test slopcc-diff slopcc-fuzz slopcc-parse-test slopcc-parse \
    slopcc-parse-fuzz slopcc-sema-test slopcc-sema slopcc-sema-diff slopcc-sema-fuzz \
    slopcc-run-test slopcc-codegen-test slopcc-codegen-fuzz slopcc-codegen-sources \
    slopcc-float-consts slopcc-abi-matrix slopcc-libc-math slopas-test slopas-diff \
    slopas-fuzz slopld-diff slopld-test sloparc-test slopld-fuzz slopcc-cc-test \
    slopcc-packages-test slopcc-ubsan-test slopcc-ubsan-fuzz slopcc-ubsan-sources \
    slopcc-ubsan-libc slopcc-opt-test slopcc-codegen-fuzz-opt slopcc-opt-suites \
    qemu-insn-count-test slopcc-opt-gain slopcc-stage3 slopcc-selfhost \
    slopcc-selfhost-compare-test slopcc-stage2-suites-check slopcc-limits-test)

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
	@ln -sfn $(abspath $(SLOPLIBC_INCLUDE)) $@

# Where sloplibc's own rules are read, they have this one (sloplibc/library.mk).
ifeq ($(wildcard sloplibc/library.mk),)
$(LIBDIR)/start.o: $(SLOPLIBC_START)
	@mkdir -p $(dir $@)
	@cp $< $@
endif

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

$(SLOPAS_AUDITS): $(BUILD)/.audit-%: $(BIN)/% $(ELF_AUDIT)
	@$(BUILD_STEP) $(LOGS)/audit-$*.log $(PYTHON) $(ELF_AUDIT) --map $<.map $<
	@touch $@
	@echo "$*: audited"

$(SLOPAS_FUZZ): $(SLOPAS_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopas-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

slopas: $(SLOPAS_AUDITS)

$(SLOPCC_AUDITS): $(BUILD)/.audit-%: $(BIN)/% $(ELF_AUDIT)
	@$(BUILD_STEP) $(LOGS)/audit-$*.log $(PYTHON) $(ELF_AUDIT) --map $<.map $<
	@touch $@
	@echo "$*: audited"

slopcc: $(SLOPCC_AUDITS)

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
	    -x$(SLOPCC_TOOLS)/slopcc -Isloplibc/include -Isloplibc/arch/x86_64 -Islopinit -Isloplogd \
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
	    -Islopinit -Isloplogd $(filter %.c,$(SLOPCC_FUZZ_SOURCES))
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
SLOPCC_ALL_OPT_SUITES := slopcc-run-test slopcc-abi-matrix slopcc-codegen-test \
                     slopcc-codegen-sources slopcc-float-consts slopcc-codegen-fuzz \
                     slopcc-ubsan-test slopcc-ubsan-fuzz slopcc-ubsan-sources \
                     slopcc-libc-math slopcc-ubsan-libc
SLOPCC_OPT_SUITES := $(filter-out $(SLOPCC_NOT_HERE),$(SLOPCC_ALL_OPT_SUITES))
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
	    ELF_AUDIT="$(ELF_AUDIT)" $(PYTHON) tests/slopcc/test_run.py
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
	@BUILD="$(BUILD)" ELF_AUDIT="$(ELF_AUDIT)" SLOPLIBC_START="$(SLOPLIBC_START)" \
	    SLOPLIBC_LIB="$(SLOPLIBC_LIB)" $(PYTHON) tests/slopcc/test_cc.py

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

# 14l (D-151, README §18): the stage-2 compiler and assembler, slopcc and slopas compiled
# by slopcc with -O0 and with -O1 (and linked against a sloplibc built the same way),
# each in its own tree SLOPCC2-O0 and SLOPCC2-O1, made and checked by the same
# scripts/slopcc-build.py from scripts/slopcc-stage2.mk; make slopcc-opt-gain measures
# them. The sources: every C or assembly source of their objects and of libsloplibc.a.
# Since 14m (D-152, README §19) the trees also hold slopld and sloparc: the whole
# toolchain, stage 2 of the self-hosting check below.
SLOPCC2      := $(abspath $(BUILD))/slop-stage2
SLOPCC2_CPPFLAGS := -Isloplibc/include -Isloplibc/arch/x86_64 $(filter -D% -U%,$(CFLAGS))
SLOPCC2_OBJS := $(sort $(SLOPLIBC_OBJS) $(OBJ)/sloplibc/arch/x86_64/start.o \
                  $(SLOPCC_OBJS) $(SLOPAS_OBJS) $(SLOPLD_OBJS) $(SLOPARC_OBJS) $(CC_COMMAND_OBJS))
SLOPCC2_SRCS := $(foreach o,$(patsubst $(OBJ)/%.o,%,$(SLOPCC2_OBJS)),\
                  $(firstword $(wildcard $(o).c $(o).S)))
SLOPCC2_HEADERS := $(sort $(wildcard sloplibc/include/*.h sloplibc/include/*/*.h \
                     sloplibc/arch/x86_64/*.h sloplibc/src/*.h slopcc/*.h))
# The directories the stage-2 builds read (D-151 choice 24), by 14j's rule: the top
# directories of their sources and -I options, and scripts for the makefile. The driver
# replays from a copy of them, so one left out fails the replay.
SLOPCC2_SOURCE_DIRS := slopcc sloplibc scripts
# The outputs and the make variables of a stage tree: $(call slopcc2_vars,DIR,LEVEL).
slopcc_tools = $(addprefix $(1)/bin/,slopcc slopas slopld sloparc cc)
slopcc2_vars = SLOPB=$(1) SLOPB_OPT=-$(2) SLOPB_CPPFLAGS="$(SLOPCC2_CPPFLAGS)" \
    SLOPB_LIBC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPLIBC_OBJS))" \
    SLOPB_SLOPCC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPCC_OBJS))" \
    SLOPB_SLOPAS_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPAS_OBJS))" \
    SLOPB_SLOPLD_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPLD_OBJS))" \
    SLOPB_SLOPARC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPARC_OBJS))" \
    SLOPB_CC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(CC_COMMAND_OBJS))"

$(SLOPCC2)-%/.built: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                     $(BUILD)/.audit-sloparc $(SLOPCC2_SRCS) $(SLOPCC2_HEADERS) $(BUILD_FILES) \
                     scripts/slopcc-stage2.mk $(SCRIPTS)/slopcc-build.py $(SCRIPTS)/slopcc-record.sh
	@$(PYTHON) $(SCRIPTS)/slopcc-build.py build $(SLOPCC2)-$* scripts/slopcc-stage2.mk all \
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
                     scripts/slopcc-stage2.mk $(SCRIPTS)/slopcc-build.py $(SCRIPTS)/slopcc-record.sh
	@$(PYTHON) $(SCRIPTS)/slopcc-build.py verify $(SLOPCC2)-$* --name slopcc-stage3-$*
	@$(PYTHON) $(SCRIPTS)/slopcc-build.py build $(SLOPCC3)-$* scripts/slopcc-stage2.mk all \
	    --name slopcc-stage3-$* --sources "$(SLOPCC2_SRCS)" \
	    --source-dirs "$(SLOPCC2_SOURCE_DIRS)" \
	    --outputs "$(call slopcc_tools,$(SLOPCC3)-$*)" \
	    $(foreach t,slopcc slopas sloparc slopld,--tool $(t)=$(SLOPCC2)-$*/bin/$(t)) \
	    $(call slopcc2_vars,$(SLOPCC3)-$*,$*)

slopcc-stage3: $(SLOPCC3)-O0/.built $(SLOPCC3)-O1/.built

slopcc-selfhost: $(SLOPCC3)-O0/.built $(SLOPCC3)-O1/.built $(ELF_AUDIT)
	@mkdir -p $(LOGS)
	@for d in $(foreach l,O0 O1,$(SLOPCC2)-$(l) $(SLOPCC3)-$(l)); do \
	    $(PYTHON) $(SCRIPTS)/slopcc-build.py verify $$d --name slopcc-selfhost || exit 1; \
	    for t in slopcc slopas slopld sloparc cc; do \
	        $(PYTHON) $(ELF_AUDIT) --map $$d/bin/$$t.map $$d/bin/$$t \
	            > $(LOGS)/audit-selfhost-$$(basename $$d)-$$t.log 2>&1 || \
	            { cat $(LOGS)/audit-selfhost-$$(basename $$d)-$$t.log; \
	              echo "slopcc-selfhost: FAIL: ELF audit of $$d/bin/$$t"; exit 1; }; \
	    done; \
	done
	@echo "slopcc-selfhost: ELF audit passed on the 20 tool binaries of stages 2 and 3"
	@for l in O0 O1; do \
	    $(PYTHON) $(SCRIPTS)/slopcc-build.py compare $(SLOPCC2)-$$l $(SLOPCC3)-$$l \
	        --b-tools $(SLOPCC2)-$$l/bin --name slopcc-selfhost-$$l || exit 1; \
	done
	@echo "slopcc-selfhost: PASS (stage 2 = stage 3 byte for byte, -O0 and -O1)"

# 14n (D-219, README section 20): the compiler as SPAM packages. slopcc-packages puts
# together, below SLOPCC_PACKAGES, the trees a key holder signs with `spam package` (the
# starting package slopcc-bootstrap, slopcc and slophello) and the recipes of the last two.
# It signs nothing and reads no key. The tools are stage 2's, without optimisation, and
# slophello is built with them as its recipe does it; all are audited here, slophello before it
# gets its name, so that the next make does not take one that failed.
SLOPCC_PACKAGES := $(BUILD)/slopcc-packages
SLOPCC_PACKAGES_OBJS = $(patsubst $(OBJ)/%,%,$(1))
# SLOPCC_VERSION names another version than the script's, for the trial of a release.
SLOPCC_MAKE_PACKAGES = PYTHONPATH=$(SCRIPTS) $(PYTHON) scripts/make-slopcc-packages.py \
    $(SLOPCC_PACKAGES) $(if $(SLOPCC_VERSION),--slopcc-version $(SLOPCC_VERSION))
SLOPCC_SLOPHELLO := $(BUILD)/slopcc-slophello/slophello
$(SLOPCC_SLOPHELLO): $(SLOPCC2)-O0/.built slophello/slophello.c $(ELF_AUDIT)
	@$(PYTHON) $(SCRIPTS)/slopcc-build.py verify $(SLOPCC2)-O0 --name slopcc-packages
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopcc-slophello.log $(SLOPCC2)-O0/bin/slopcc -c \
	    -Isloplibc/include -o $@.o slophello/slophello.c
	@$(BUILD_STEP) $(LOGS)/link-slopcc-slophello.log $(SLOPCC2)-O0/bin/slopld -static \
	    -Map=$@.map -o $@.new $@.o $(SLOPCC2)-O0/obj/sloplibc/arch/x86_64/start.o \
	    $(SLOPCC2)-O0/lib/libsloplibc.a
	@$(BUILD_STEP) $(LOGS)/audit-slopcc-slophello.log $(PYTHON) $(ELF_AUDIT) --map $@.map $@.new
	@mv $@.new $@

$(SLOPCC_PACKAGES)/SHA256SUMS: $(SLOPCC2)-O0/.built $(SLOPCC_SLOPHELLO) LICENSE \
        slophello/slophello.c $(ELF_AUDIT) scripts/make-slopcc-packages.py \
        $(SCRIPTS)/release.py $(wildcard spam/recipes/*/*)
	@$(PYTHON) $(SCRIPTS)/slopcc-build.py verify $(SLOPCC2)-O0 --name slopcc-packages
	@mkdir -p $(LOGS)
	@for t in slopcc slopas slopld sloparc cc; do \
	    $(BUILD_STEP) $(LOGS)/audit-slopcc-packages-$$t.log \
	        $(PYTHON) $(ELF_AUDIT) --map $(SLOPCC2)-O0/bin/$$t.map \
	            $(SLOPCC2)-O0/bin/$$t || exit 1; \
	done
	@$(SLOPCC_MAKE_PACKAGES) --stage2 $(SLOPCC2)-O0 \
	    --slophello $(SLOPCC_SLOPHELLO) --sources "$(SLOPCC2_SRCS) $(SLOPCC2_HEADERS)" \
	    --sloplibc "$(call SLOPCC_PACKAGES_OBJS,$(SLOPLIBC_OBJS))" \
	    --slopcc "$(call SLOPCC_PACKAGES_OBJS,$(SLOPCC_OBJS))" \
	    --slopas "$(call SLOPCC_PACKAGES_OBJS,$(SLOPAS_OBJS))" \
	    --slopld "$(call SLOPCC_PACKAGES_OBJS,$(SLOPLD_OBJS))" \
	    --sloparc "$(call SLOPCC_PACKAGES_OBJS,$(SLOPARC_OBJS))" \
	    --cc "$(call SLOPCC_PACKAGES_OBJS,$(CC_COMMAND_OBJS))"
slopcc-packages: $(SLOPCC_PACKAGES)/SHA256SUMS
	@$(SLOPCC_MAKE_PACKAGES) --verify \
	    --sources "$(SLOPCC2_SRCS) $(SLOPCC2_HEADERS)"

# Regression test for #402: the prepared-tree verifier must reject missing or changed
# payloads, unexpected paths and wrong modes, and pass again when they are restored.
slopcc-packages-test:
	@PYTHONPATH=$(SCRIPTS) BUILD="$(BUILD)" PYTHON="$(PYTHON)" MAKE="$(MAKE)" \
	    $(PYTHON) tests/slopcc/slopcc_packages_test.py

# The comparison of slopcc-selfhost against planted differences in copies of the -O0
# trees (14m): each must fail it, and pass again once taken out.
slopcc-selfhost-compare-test: $(SLOPCC3)-O0/.built
	@BUILD="$(BUILD)" SLOPCC2="$(SLOPCC2)" SLOPCC3="$(SLOPCC3)" PYTHON="$(PYTHON)" \
	    SLOPCC_DRIVER="$(SCRIPTS)/slopcc-build.py" \
	    $(PYTHON) tests/slopcc/selfhost_compare_test.py

# A part of slopcc-libc-stage2 (14m): the IR of stage 1 and stage 2 is the same.
slopcc-stage-ir: $(SLOPCC2)-O0/.built
	@mkdir -p $(LOGS)
	@set -e; n=1; for stage in $(BIN) $(SLOPCC2)-O0/bin; do \
	    $$stage/slopcc --dump-ir -fsanitize=undefined,float-cast-overflow \
	        -fsanitize-trap=all tests/slopcc/stage-ir.c.in > $(LOGS)/stage-$$n.ir; \
	    n=2; \
	done; cmp $(LOGS)/stage-1.ir $(LOGS)/stage-2.ir

# The measured gain (Stage 8 criterion 12.6): the stage-2 builds compile every C source
# of libsloplibc.a, their instructions counted under qemu-x86_64; and slopcc's .text.
SLOPCC2_LIBC_C_SRCS := $(foreach o,$(patsubst $(OBJ)/%.o,%,$(SLOPLIBC_OBJS)),$(wildcard $(o).c))
slopcc-opt-gain: slopcc-stage2 $(QEMU_INSN_COUNT) $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas
	@BUILD="$(BUILD)" SLOPCC2="$(SLOPCC2)" LIBC_C_SRCS="$(SLOPCC2_LIBC_C_SRCS)" \
	    SLOPB_CPPFLAGS="$(SLOPCC2_CPPFLAGS)" QEMU_INSN_COUNT="$(QEMU_INSN_COUNT)" \
	    SLOPCC_DRIVER="$(SCRIPTS)/slopcc-build.py" \
	    $(PYTHON) tests/slopcc/opt_gain.py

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
	@BUILD="$(BUILD)" CC="$(CC)" SLOPLIBC_START="$(SLOPLIBC_START)" \
	    SLOPLIBC_LIB="$(SLOPLIBC_LIB)" ELF_AUDIT="$(ELF_AUDIT)" \
	    $(PYTHON) tests/slopcc/test_ld.py

# Generated, mutated and garbage objects and archives through the UBSan builds of
# slopld's and sloparc's code (14h, D-141; tests/slopcc/ld-fuzz.c); the accepted links
# it saves are checked against the relocation model, readelf and the ELF audit.
slopld-fuzz: $(BUILD)/.audit-slopld-fuzz $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(SLOPCRYPTO_LIB) \
             $(SLOPLD_OBJS)
	@rm -rf $(BUILD)/test/slopld/fuzz
	@mkdir -p $(BUILD)/test/slopld/fuzz
	@timeout 900 $(SLOPLD_FUZZ) $(SLOPLD_FUZZ_CASES) -w$(BUILD)/test/slopld/fuzz \
	    $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(SLOPCRYPTO_LIB) $(SLOPLD_OBJS)
	@BUILD="$(BUILD)" ELF_AUDIT="$(ELF_AUDIT)" \
	    $(PYTHON) tests/slopcc/ld_fuzz_check.py $(BUILD)/test/slopld/fuzz

# sloparc (14h, D-141): every archive of the build made again by sloparc and compared
# with `ar rcsD`; hand-made archives read by ar t, nm -s, GNU ld and slopld;
# determinism; every diagnostic; on sloparc and sloparc-ubsan. The archives are
# prerequisites: the test only reads them and never builds (make -j check).
SLOPARC_LIBS := $(SLOPLIBC_LIB) $(SLOPLIBC_DEBUG_LIB) $(SLOPLIBC_UBSAN_LIB) \
                $(SLOPLIBC_UBSAN_DEBUG_LIB) $(SLOPCRYPTO_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
                $(SLOPAUTH_LIB) $(SLOPAUTH_UBSAN_LIB)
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
# because it is one long sequence of single programs. The list, SLOPCC_STAGE2_SUITES, is in
# vars.mk, because slopcc-build/vars.mk adds two suites to it.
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
	    -Islopinit -Isloplogd $(filter %.c,$(SLOPCC_FUZZ_SOURCES))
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
