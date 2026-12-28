# Variables of test-journal-record. The top Makefile reads every vars.mk before any rules.mk.

TEST_JOURNAL_RECORD       := $(BIN)/test-journal-record
TEST_JOURNAL_RECORD_OBJ   := $(OBJ)/test-journal-record/journal-record.o
TEST_JOURNAL_RECORD_AUDIT := $(BUILD)/.audit-test-journal-record
# The same source with another socket, for the host test (D-265).
TEST_JOURNAL_RECORD_AT_PATH       := $(BIN)/test-journal-record-at-path
TEST_JOURNAL_RECORD_AT_PATH_OBJ   := $(OBJ)/tests/test-journal-record/at-path.o
TEST_JOURNAL_RECORD_AT_PATH_AUDIT := $(BUILD)/.audit-test-journal-record-at-path
