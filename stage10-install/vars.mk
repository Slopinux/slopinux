# Variables of stage10-install. The top Makefile reads every vars.mk before any rules.mk.

STAGE10_INSTALL       := $(BIN)/stage10-install
STAGE10_INSTALL_OBJ   := $(OBJ)/stage10-install/install.o
STAGE10_INSTALL_AUDIT := $(BUILD)/.audit-stage10-install
# The same source without its effects, for the host test (D-264).
STAGE10_INSTALL_STEPS       := $(BIN)/stage10-install-steps
STAGE10_INSTALL_STEPS_OBJ   := $(OBJ)/tests/stage10-install/steps.o
STAGE10_INSTALL_STEPS_AUDIT := $(BUILD)/.audit-stage10-install-steps
