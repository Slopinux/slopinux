# Variables of slopfetch. The top Makefile reads every vars.mk before any rules.mk.

SLOPFETCH       := $(BIN)/slopfetch
SLOPFETCH_OBJS  := $(OBJ)/slopfetch/main.o $(OBJ)/slopfetch/info.o
SLOPFETCH_AUDIT := $(BUILD)/.audit-slopfetch
