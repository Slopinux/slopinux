# Variables of slopctl. The top Makefile reads every vars.mk before any rules.mk.

SLOPCTL        := $(BIN)/slopctl
SLOPCTL_OBJ    := $(OBJ)/slopctl/slopctl.o
SLOPCTL_AUDIT  := $(BUILD)/.audit-slopctl
SLOPCTL_UBSAN_OBJ := $(OBJ)/ubsan/slopctl/slopctl.o
SLOPCTL_UBSAN := $(BIN)/slopctl-ubsan
SLOPCTL_UBSAN_AUDIT := $(BUILD)/.audit-slopctl-ubsan
# The same source with another socket, for the host suite (D-274).
SLOPCTL_AT_PATH       := $(BIN)/slopctl-at-path
SLOPCTL_AT_PATH_OBJ   := $(OBJ)/tests/slopctl/at-path.o
SLOPCTL_AT_PATH_AUDIT := $(BUILD)/.audit-slopctl-at-path
SLOPCTL_AT_PATH_UBSAN       := $(BIN)/slopctl-at-path-ubsan
SLOPCTL_AT_PATH_UBSAN_OBJ   := $(OBJ)/ubsan/tests/slopctl/at-path.o
SLOPCTL_AT_PATH_UBSAN_AUDIT := $(BUILD)/.audit-slopctl-at-path-ubsan
