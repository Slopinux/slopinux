# Variables of stage6-journal-record. The top Makefile reads every vars.mk before any rules.mk.

STAGE6_JOURNAL_RECORD       := $(BIN)/stage6-journal-record
STAGE6_JOURNAL_RECORD_OBJ   := $(OBJ)/stage6-journal-record/journal-record.o
STAGE6_JOURNAL_RECORD_AUDIT := $(BUILD)/.audit-stage6-journal-record
