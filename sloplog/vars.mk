# Variables of sloplog. The top Makefile reads every vars.mk before any rules.mk.

SLOPLOG        := $(BIN)/sloplog
SLOPLOG_OBJ    := $(OBJ)/sloplog/sloplog.o
SLOPLOG_AUDIT  := $(BUILD)/.audit-sloplog
