# Rules of sloplog, read by the top Makefile after every vars.mk.

.PHONY: sloplogd sloplog journal-test ratelimit-test journal-fuzz journal-fuzz-run \
    sloplogd-ubsan sloplog-test-ubsan sloplog-test

ALL_TARGETS += $(SLOPLOGD_AUDIT) $(SLOPLOG_AUDIT) $(JOURNAL_TEST_AUDIT) \
    $(RATELIMIT_TEST_AUDIT) $(RATELIMIT_TEST_UBSAN_AUDIT)
CHECK_TARGETS += sloplog-test sloplog-test-ubsan journal-fuzz-run

$(OBJ)/sloplog/%.o: sloplog/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-sloplog-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Isloplog -Isloplog/include -c -o $@ $<

$(SLOPLOGD): $(SLOPLOGD_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloplogd.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPLOGD_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPLOGD_AUDIT): $(SLOPLOGD)
	@$(BUILD_STEP) $(LOGS)/audit-sloplogd.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPLOGD).map $(SLOPLOGD)
	@touch $@
	@echo "sloplogd: audited"

$(SLOPLOG): $(SLOPLOG_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloplog.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPLOG_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPLOG_AUDIT): $(SLOPLOG)
	@$(BUILD_STEP) $(LOGS)/audit-sloplog.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPLOG).map $(SLOPLOG)
	@touch $@
	@echo "sloplog: audited"

$(OBJ)/tests/sloplog/%.o: tests/sloplog/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-journal-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(JOURNAL_TEST_IMPL): sloplog/journal.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-journal-test-impl.log \
	    $(CC) $(CFLAGS) -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(JOURNAL_TEST): $(JOURNAL_TEST_OBJ) $(JOURNAL_TEST_IMPL) $(SLOPLIBC_START) \
                 $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-journal-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(JOURNAL_TEST_OBJ) $(JOURNAL_TEST_IMPL) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(JOURNAL_TEST_AUDIT): $(JOURNAL_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-journal-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(JOURNAL_TEST).map $(JOURNAL_TEST)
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
                                                       scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "$*: audited"

ratelimit-test: $(RATELIMIT_TEST_AUDIT) $(RATELIMIT_TEST_UBSAN_AUDIT)

# Stage 6 #7/#8: journal record parser fuzz harness in the default, debug and UBSan
# builds. The corpus is generated deterministically by tests/sloplog/gen.
$(OBJ)/tests-debug/sloplog/%.o: tests/sloplog/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-debug-journal-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOP_MALLOC_DEBUG=1 -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(OBJ)/tests-debug/sloplog/journal-test-impl.o: sloplog/journal.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-debug-journal-impl.log \
	    $(CC) $(CFLAGS) -DSLOP_MALLOC_DEBUG=1 -DSLOPLOG_TEST -Isloplog -c -o $@ $<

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

$(OBJ)/ubsan/tests/sloplog/%.o: tests/sloplog/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-journal-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(OBJ)/ubsan/tests/sloplog/journal-test-impl.o: sloplog/journal.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-journal-impl.log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(JOURNAL_FUZZ_UBSAN): $(JOURNAL_FUZZ_UBSAN_OBJ) $(JOURNAL_FUZZ_UBSAN_IMPL) \
                       $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-journal-fuzz-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(JOURNAL_FUZZ_AUDIT): $(JOURNAL_FUZZ)
	@$(BUILD_STEP) $(LOGS)/audit-journal-fuzz.log \
	    $(PYTHON) scripts/elf-audit.py --map $(JOURNAL_FUZZ).map $(JOURNAL_FUZZ)
	@touch $@
	@echo "journal-fuzz: audited"

$(JOURNAL_FUZZ_DEBUG_AUDIT): $(JOURNAL_FUZZ_DEBUG)
	@$(BUILD_STEP) $(LOGS)/audit-journal-fuzz-debug.log \
	    $(PYTHON) scripts/elf-audit.py --map $(JOURNAL_FUZZ_DEBUG).map \
	    $(JOURNAL_FUZZ_DEBUG)
	@touch $@
	@echo "journal-fuzz-debug: audited"

$(JOURNAL_FUZZ_UBSAN_AUDIT): $(JOURNAL_FUZZ_UBSAN)
	@$(BUILD_STEP) $(LOGS)/audit-journal-fuzz-ubsan.log \
	    $(PYTHON) scripts/elf-audit.py --map $(JOURNAL_FUZZ_UBSAN).map \
	    $(JOURNAL_FUZZ_UBSAN)
	@touch $@
	@echo "journal-fuzz-ubsan: audited"

journal-fuzz: $(JOURNAL_FUZZ_AUDIT) $(JOURNAL_FUZZ_DEBUG_AUDIT) \
              $(JOURNAL_FUZZ_UBSAN_AUDIT)

journal-fuzz-run: journal-fuzz
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" scripts/tests/journal-fuzz-test.sh

$(OBJ)/ubsan/sloplog/%.o: sloplog/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-sloplog-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Isloplog -Isloplog/include -c -o $@ $<

$(SLOPLOGD_UBSAN): $(SLOPLOGD_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloplogd-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

sloplogd-ubsan: $(SLOPLOGD_UBSAN_AUDIT)

sloplog-test-ubsan: $(SLOPLOGD_UBSAN_AUDIT) $(SLOPLOG_AUDIT) $(JOURNAL_TEST_AUDIT) \
                    $(RATELIMIT_TEST_UBSAN_AUDIT) $(LOGFWD_TEST_AUDIT)
	@BUILD="$(BUILD)" SLOPLOG_LOGD="$(SLOPLOGD_UBSAN)" \
	    SLOPLOG_RATELIMIT_TEST="$(RATELIMIT_TEST_UBSAN)" \
	    $(PYTHON) scripts/tests/sloplog-test.py

sloplogd: $(SLOPLOGD_AUDIT)
sloplog: $(SLOPLOG_AUDIT)

sloplog-test: $(SLOPLOGD_AUDIT) $(SLOPLOG_AUDIT) $(JOURNAL_TEST_AUDIT) \
              $(RATELIMIT_TEST_AUDIT) $(LOGFWD_TEST_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/sloplog-test.py

# Header dependencies generated by -MMD.
-include $(SLOPLOGD_OBJ:.o=.d) $(SLOPLOG_OBJ:.o=.d) $(JOURNAL_TEST_OBJ:.o=.d) \
    $(JOURNAL_TEST_IMPL:.o=.d) $(RATELIMIT_TEST_OBJS:.o=.d) $(RATELIMIT_TEST_UBSAN_OBJS:.o=.d) \
    $(SLOPLOGD_UBSAN_OBJS:.o=.d) $(JOURNAL_FUZZ_OBJ:.o=.d) $(JOURNAL_FUZZ_DEBUG_OBJ:.o=.d) \
    $(JOURNAL_FUZZ_DEBUG_IMPL:.o=.d) $(JOURNAL_FUZZ_UBSAN_OBJ:.o=.d) \
    $(JOURNAL_FUZZ_UBSAN_IMPL:.o=.d) $(SLOPLOGD_UBSAN_OBJS:.o=.d)
