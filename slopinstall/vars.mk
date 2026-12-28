# Variables of slopinstall. The top Makefile reads every vars.mk before any rules.mk.

SLOPINSTALL       := $(BIN)/slopinstall
SLOPINSTALL_OBJ   := $(OBJ)/slopinstall/install.o
SLOPINSTALL_AUDIT := $(BUILD)/.audit-slopinstall
# The same source without its effects, for the host test (D-264).
SLOPINSTALL_STEPS       := $(BIN)/slopinstall-steps
SLOPINSTALL_STEPS_OBJ   := $(OBJ)/tests/slopinstall/steps.o
SLOPINSTALL_STEPS_AUDIT := $(BUILD)/.audit-slopinstall-steps
