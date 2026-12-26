# Variables of stage6-crash-writer. The top Makefile reads every vars.mk before any rules.mk.

STAGE6_CRASH_WRITER       := $(BIN)/stage6-crash-writer
STAGE6_CRASH_WRITER_OBJ   := $(OBJ)/stage6-crash-writer/crash-writer.o
STAGE6_CRASH_WRITER_AUDIT := $(BUILD)/.audit-stage6-crash-writer
