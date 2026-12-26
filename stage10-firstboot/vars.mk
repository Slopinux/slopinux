# Variables of stage10-firstboot. The top Makefile reads every vars.mk before any rules.mk.

STAGE10_FIRSTBOOT       := $(BIN)/stage10-firstboot
STAGE10_FIRSTBOOT_OBJ   := $(OBJ)/stage10-firstboot/firstboot.o
STAGE10_FIRSTBOOT_AUDIT := $(BUILD)/.audit-stage10-firstboot
# The same source without its effects, for the host test (D-264).
STAGE10_FIRSTBOOT_STEPS       := $(BIN)/stage10-firstboot-steps
STAGE10_FIRSTBOOT_STEPS_OBJ   := $(OBJ)/tests/stage10-firstboot/steps.o
STAGE10_FIRSTBOOT_STEPS_AUDIT := $(BUILD)/.audit-stage10-firstboot-steps
