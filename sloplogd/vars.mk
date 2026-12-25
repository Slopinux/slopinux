# Variables of sloplogd. The top Makefile reads every vars.mk before any rules.mk.

SLOPLOGD       := $(BIN)/sloplogd
SLOPLOGD_OBJ   := $(OBJ)/sloplogd/logd.o $(OBJ)/sloplogd/config.o \
                  $(OBJ)/sloplogd/journal.o $(OBJ)/sloplogd/ratelimit.o
SLOPLOGD_AUDIT := $(BUILD)/.audit-sloplogd
JOURNAL_TEST       := $(BIN)/journal-test
JOURNAL_TEST_OBJ   := $(OBJ)/tests/sloplogd/journal-test.o
JOURNAL_TEST_IMPL  := $(OBJ)/tests/sloplogd/journal-test-impl.o
JOURNAL_TEST_AUDIT := $(BUILD)/.audit-journal-test
# #69: unit test of the /dev/log rate limiter, regular and UBSan; never installed.
RATELIMIT_TEST       := $(BIN)/ratelimit-test
RATELIMIT_TEST_OBJS  := $(OBJ)/tests/sloplogd/ratelimit-test.o $(OBJ)/sloplogd/ratelimit.o
RATELIMIT_TEST_AUDIT := $(BUILD)/.audit-ratelimit-test
RATELIMIT_TEST_UBSAN := $(BIN)/ratelimit-test-ubsan
RATELIMIT_TEST_UBSAN_OBJS := $(OBJ)/ubsan/tests/sloplogd/ratelimit-test.o \
                             $(OBJ)/ubsan/sloplogd/ratelimit.o
RATELIMIT_TEST_UBSAN_AUDIT := $(BUILD)/.audit-ratelimit-test-ubsan
JOURNAL_FUZZ       := $(BIN)/journal-fuzz
JOURNAL_FUZZ_OBJ   := $(OBJ)/tests/sloplogd/journal-fuzz.o
JOURNAL_FUZZ_AUDIT := $(BUILD)/.audit-journal-fuzz
JOURNAL_FUZZ_DEBUG       := $(BIN)/journal-fuzz-debug
JOURNAL_FUZZ_DEBUG_OBJ   := $(OBJ)/tests-debug/sloplogd/journal-fuzz.o
JOURNAL_FUZZ_DEBUG_IMPL  := $(OBJ)/tests-debug/sloplogd/journal-test-impl.o
JOURNAL_FUZZ_DEBUG_AUDIT := $(BUILD)/.audit-journal-fuzz-debug
JOURNAL_FUZZ_UBSAN       := $(BIN)/journal-fuzz-ubsan
JOURNAL_FUZZ_UBSAN_OBJ   := $(OBJ)/ubsan/tests/sloplogd/journal-fuzz.o
JOURNAL_FUZZ_UBSAN_IMPL  := $(OBJ)/ubsan/tests/sloplogd/journal-test-impl.o
JOURNAL_FUZZ_UBSAN_AUDIT := $(BUILD)/.audit-journal-fuzz-ubsan
SLOPLOGD_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPLOGD_OBJ))
SLOPLOGD_UBSAN := $(BIN)/sloplogd-ubsan
SLOPLOGD_UBSAN_AUDIT := $(BUILD)/.audit-sloplogd-ubsan
