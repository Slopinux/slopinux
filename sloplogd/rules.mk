# Rules of sloplogd, read by the top Makefile after every vars.mk.

.PHONY: sloplogd journal-test ratelimit-test journal-fuzz journal-fuzz-run sloplogd-ubsan \
    sloplogd-test sloplogd-test-ubsan

ALL_TARGETS += $(SLOPLOGD_AUDIT) $(JOURNAL_TEST_AUDIT) \
    $(RATELIMIT_TEST_AUDIT) $(RATELIMIT_TEST_UBSAN_AUDIT)
CHECK_TARGETS += journal-fuzz-run sloplogd-test sloplogd-test-ubsan

$(OBJ)/sloplogd/%.o: sloplogd/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-sloplogd-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Isloplogd -Isloplogd/include -c -o $@ $<

$(SLOPLOGD): $(SLOPLOGD_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloplogd.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPLOGD_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPLOGD_AUDIT): $(SLOPLOGD)
	@$(BUILD_STEP) $(LOGS)/audit-sloplogd.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(SLOPLOGD).map $(SLOPLOGD)
	@touch $@
	@echo "sloplogd: audited"

$(OBJ)/tests/sloplogd/%.o: tests/sloplogd/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-journal-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPLOG_TEST -Isloplogd -c -o $@ $<

$(JOURNAL_TEST_IMPL): sloplogd/journal.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-journal-test-impl.log \
	    $(CC) $(CFLAGS) -DSLOPLOG_TEST -Isloplogd -c -o $@ $<

$(JOURNAL_TEST): $(JOURNAL_TEST_OBJ) $(JOURNAL_TEST_IMPL) $(SLOPLIBC_START) \
                 $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-journal-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(JOURNAL_TEST_OBJ) $(JOURNAL_TEST_IMPL) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(JOURNAL_TEST_AUDIT): $(JOURNAL_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-journal-test.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(JOURNAL_TEST).map $(JOURNAL_TEST)
	@touch $@
	@echo "journal-test: audited"

journal-test: $(JOURNAL_TEST_AUDIT)

$(RATELIMIT_TEST): $(RATELIMIT_TEST_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-ratelimit-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(RATELIMIT_TEST_UBSAN): $(RATELIMIT_TEST_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) \
                         $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-ratelimit-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(RATELIMIT_TEST_AUDIT) $(RATELIMIT_TEST_UBSAN_AUDIT): $(BUILD)/.audit-%: $(BIN)/% \
                                                       $(ELF_AUDIT)
	@$(BUILD_STEP) $(LOGS)/audit-$*.log \
	    $(PYTHON) $(ELF_AUDIT) --map $<.map $<
	@touch $@
	@echo "$*: audited"

ratelimit-test: $(RATELIMIT_TEST_AUDIT) $(RATELIMIT_TEST_UBSAN_AUDIT)

# Stage 6 #7/#8: journal record parser fuzz harness in the default, debug and UBSan
# builds. The corpus is generated deterministically by tests/sloplogd/gen.
$(OBJ)/tests-debug/sloplogd/%.o: tests/sloplogd/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-debug-journal-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOP_MALLOC_DEBUG=1 -DSLOPLOG_TEST -Isloplogd -c -o $@ $<

$(OBJ)/tests-debug/sloplogd/journal-test-impl.o: sloplogd/journal.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-debug-journal-impl.log \
	    $(CC) $(CFLAGS) -DSLOP_MALLOC_DEBUG=1 -DSLOPLOG_TEST -Isloplogd -c -o $@ $<

$(JOURNAL_FUZZ): $(JOURNAL_FUZZ_OBJ) $(JOURNAL_TEST_IMPL) $(SLOPLIBC_START) \
                 $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-journal-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(JOURNAL_FUZZ_DEBUG): $(JOURNAL_FUZZ_DEBUG_OBJ) $(JOURNAL_FUZZ_DEBUG_IMPL) \
                       $(SLOPLIBC_START) $(SLOPLIBC_DEBUG_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-journal-fuzz-debug.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(OBJ)/ubsan/tests/sloplogd/%.o: tests/sloplogd/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-journal-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPLOG_TEST -Isloplogd -c -o $@ $<

$(OBJ)/ubsan/tests/sloplogd/journal-test-impl.o: sloplogd/journal.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-journal-impl.log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPLOG_TEST -Isloplogd -c -o $@ $<

$(JOURNAL_FUZZ_UBSAN): $(JOURNAL_FUZZ_UBSAN_OBJ) $(JOURNAL_FUZZ_UBSAN_IMPL) \
                       $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-journal-fuzz-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(JOURNAL_FUZZ_AUDIT): $(JOURNAL_FUZZ)
	@$(BUILD_STEP) $(LOGS)/audit-journal-fuzz.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(JOURNAL_FUZZ).map $(JOURNAL_FUZZ)
	@touch $@
	@echo "journal-fuzz: audited"

$(JOURNAL_FUZZ_DEBUG_AUDIT): $(JOURNAL_FUZZ_DEBUG)
	@$(BUILD_STEP) $(LOGS)/audit-journal-fuzz-debug.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(JOURNAL_FUZZ_DEBUG).map \
	    $(JOURNAL_FUZZ_DEBUG)
	@touch $@
	@echo "journal-fuzz-debug: audited"

$(JOURNAL_FUZZ_UBSAN_AUDIT): $(JOURNAL_FUZZ_UBSAN)
	@$(BUILD_STEP) $(LOGS)/audit-journal-fuzz-ubsan.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(JOURNAL_FUZZ_UBSAN).map \
	    $(JOURNAL_FUZZ_UBSAN)
	@touch $@
	@echo "journal-fuzz-ubsan: audited"

# The sloplibc of a sloplibc.lock names the library with the debug allocator, but library.mk has no
# rule for it. With one, only the other two builds are made (D-273).
JOURNAL_FUZZ_BUILDS = $(strip $(if $(SLOPLIBC_CANDIDATE),,journal-fuzz-debug) journal-fuzz-ubsan \
                        journal-fuzz)

journal-fuzz: $(JOURNAL_FUZZ_BUILDS:%=$(BUILD)/.audit-%)

journal-fuzz-run: journal-fuzz
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" JOURNAL_FUZZ_BINS="$(JOURNAL_FUZZ_BUILDS)" \
	    scripts/tests/journal-fuzz-test.sh

$(OBJ)/ubsan/sloplogd/%.o: sloplogd/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-sloplogd-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Isloplogd -Isloplogd/include -c -o $@ $<

$(SLOPLOGD_UBSAN): $(SLOPLOGD_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloplogd-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

sloplogd-ubsan: $(SLOPLOGD_UBSAN_AUDIT)

sloplogd: $(SLOPLOGD_AUDIT)

sloplogd-test: $(SLOPLOGD_AUDIT) $(JOURNAL_TEST_AUDIT) $(RATELIMIT_TEST_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) tests/sloplogd/test_sloplogd.py

sloplogd-test-ubsan: $(SLOPLOGD_UBSAN_AUDIT) $(JOURNAL_TEST_AUDIT) $(RATELIMIT_TEST_UBSAN_AUDIT)
	@BUILD="$(BUILD)" SLOPLOG_LOGD="$(SLOPLOGD_UBSAN)" \
	    SLOPLOG_RATELIMIT_TEST="$(RATELIMIT_TEST_UBSAN)" \
	    $(PYTHON) tests/sloplogd/test_sloplogd.py

# Header dependencies generated by -MMD.
-include $(SLOPLOGD_OBJ:.o=.d) $(JOURNAL_TEST_OBJ:.o=.d) \
    $(JOURNAL_TEST_IMPL:.o=.d) $(RATELIMIT_TEST_OBJS:.o=.d) $(RATELIMIT_TEST_UBSAN_OBJS:.o=.d) \
    $(SLOPLOGD_UBSAN_OBJS:.o=.d) $(JOURNAL_FUZZ_OBJ:.o=.d) $(JOURNAL_FUZZ_DEBUG_OBJ:.o=.d) \
    $(JOURNAL_FUZZ_DEBUG_IMPL:.o=.d) $(JOURNAL_FUZZ_UBSAN_OBJ:.o=.d) \
    $(JOURNAL_FUZZ_UBSAN_IMPL:.o=.d) $(SLOPLOGD_UBSAN_OBJS:.o=.d)
