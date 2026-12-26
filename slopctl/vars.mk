# Variables of slopctl. The top Makefile reads every vars.mk before any rules.mk.

SLOPCTL        := $(BIN)/slopctl
SLOPCTL_OBJ    := $(OBJ)/slopctl/slopctl.o
SLOPCTL_AUDIT  := $(BUILD)/.audit-slopctl
SLOPCTL_UBSAN_OBJ := $(OBJ)/ubsan/slopctl/slopctl.o
SLOPCTL_UBSAN := $(BIN)/slopctl-ubsan
SLOPCTL_UBSAN_AUDIT := $(BUILD)/.audit-slopctl-ubsan
