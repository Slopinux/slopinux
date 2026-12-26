# Variables of stage6-journal-record. The top Makefile reads every vars.mk before any rules.mk.

STAGE6_JOURNAL_RECORD       := $(BIN)/stage6-journal-record
STAGE6_JOURNAL_RECORD_OBJ   := $(OBJ)/stage6-journal-record/journal-record.o
STAGE6_JOURNAL_RECORD_AUDIT := $(BUILD)/.audit-stage6-journal-record
# The same source with another socket, for the host test (D-265).
STAGE6_JOURNAL_RECORD_AT_PATH       := $(BIN)/stage6-journal-record-at-path
STAGE6_JOURNAL_RECORD_AT_PATH_OBJ   := $(OBJ)/tests/stage6-journal-record/at-path.o
STAGE6_JOURNAL_RECORD_AT_PATH_AUDIT := $(BUILD)/.audit-stage6-journal-record-at-path
