# Variables of stage10-firstboot. The top Makefile reads every vars.mk before any rules.mk.

STAGE10_FIRSTBOOT       := $(BIN)/stage10-firstboot
STAGE10_FIRSTBOOT_OBJ   := $(OBJ)/stage10-firstboot/firstboot.o
STAGE10_FIRSTBOOT_AUDIT := $(BUILD)/.audit-stage10-firstboot
