# Variables of slopsetup. The top Makefile reads every vars.mk before any rules.mk.

SLOPSETUP       := $(BIN)/slopsetup
SLOPSETUP_OBJ   := $(OBJ)/slopsetup/firstboot.o
SLOPSETUP_AUDIT := $(BUILD)/.audit-slopsetup
# The same source without its effects, for the host test (D-264).
SLOPSETUP_STEPS       := $(BIN)/slopsetup-steps
SLOPSETUP_STEPS_OBJ   := $(OBJ)/tests/slopsetup/steps.o
SLOPSETUP_STEPS_AUDIT := $(BUILD)/.audit-slopsetup-steps
