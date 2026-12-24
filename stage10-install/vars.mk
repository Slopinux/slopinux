# Variables of stage10-install. The top Makefile reads every vars.mk before any rules.mk.

STAGE10_INSTALL       := $(BIN)/stage10-install
STAGE10_INSTALL_OBJ   := $(OBJ)/stage10-install/install.o
STAGE10_INSTALL_AUDIT := $(BUILD)/.audit-stage10-install
