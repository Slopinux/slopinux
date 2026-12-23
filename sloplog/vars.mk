# Variables of sloplog. The top Makefile reads every vars.mk before any rules.mk.

SLOPLOGD       := $(BIN)/sloplogd
SLOPLOGD_OBJ   := $(OBJ)/sloplog/logd.o $(OBJ)/sloplog/config.o \
                  $(OBJ)/sloplog/journal.o $(OBJ)/sloplog/ratelimit.o
SLOPLOGD_AUDIT := $(BUILD)/.audit-sloplogd
SLOPLOG        := $(BIN)/sloplog
SLOPLOG_OBJ    := $(OBJ)/sloplog/sloplog.o $(OBJ)/slopinit/util.o
SLOPLOG_AUDIT  := $(BUILD)/.audit-sloplog
JOURNAL_TEST       := $(BIN)/journal-test
JOURNAL_TEST_OBJ   := $(OBJ)/tests/sloplog/journal-test.o
JOURNAL_TEST_IMPL  := $(OBJ)/tests/sloplog/journal-test-impl.o
JOURNAL_TEST_AUDIT := $(BUILD)/.audit-journal-test
# #69: unit test of the /dev/log rate limiter, regular and UBSan; never installed.
RATELIMIT_TEST       := $(BIN)/ratelimit-test
RATELIMIT_TEST_OBJS  := $(OBJ)/tests/sloplog/ratelimit-test.o $(OBJ)/sloplog/ratelimit.o
RATELIMIT_TEST_AUDIT := $(BUILD)/.audit-ratelimit-test
RATELIMIT_TEST_UBSAN := $(BIN)/ratelimit-test-ubsan
RATELIMIT_TEST_UBSAN_OBJS := $(OBJ)/ubsan/tests/sloplog/ratelimit-test.o \
                             $(OBJ)/ubsan/sloplog/ratelimit.o
RATELIMIT_TEST_UBSAN_AUDIT := $(BUILD)/.audit-ratelimit-test-ubsan
JOURNAL_FUZZ       := $(BIN)/journal-fuzz
JOURNAL_FUZZ_OBJ   := $(OBJ)/tests/sloplog/journal-fuzz.o
JOURNAL_FUZZ_AUDIT := $(BUILD)/.audit-journal-fuzz
JOURNAL_FUZZ_DEBUG       := $(BIN)/journal-fuzz-debug
JOURNAL_FUZZ_DEBUG_OBJ   := $(OBJ)/tests-debug/sloplog/journal-fuzz.o
JOURNAL_FUZZ_DEBUG_IMPL  := $(OBJ)/tests-debug/sloplog/journal-test-impl.o
JOURNAL_FUZZ_DEBUG_AUDIT := $(BUILD)/.audit-journal-fuzz-debug
JOURNAL_FUZZ_UBSAN       := $(BIN)/journal-fuzz-ubsan
JOURNAL_FUZZ_UBSAN_OBJ   := $(OBJ)/ubsan/tests/sloplog/journal-fuzz.o
JOURNAL_FUZZ_UBSAN_IMPL  := $(OBJ)/ubsan/tests/sloplog/journal-test-impl.o
JOURNAL_FUZZ_UBSAN_AUDIT := $(BUILD)/.audit-journal-fuzz-ubsan
SLOPLOGD_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPLOGD_OBJ))
SLOPLOGD_UBSAN := $(BIN)/sloplogd-ubsan
SLOPLOGD_UBSAN_AUDIT := $(BUILD)/.audit-sloplogd-ubsan
