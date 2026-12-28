# Variables of test-crash-writer. The top Makefile reads every vars.mk before any rules.mk.

TEST_CRASH_WRITER       := $(BIN)/test-crash-writer
TEST_CRASH_WRITER_OBJ   := $(OBJ)/test-crash-writer/crash-writer.o
TEST_CRASH_WRITER_AUDIT := $(BUILD)/.audit-test-crash-writer
