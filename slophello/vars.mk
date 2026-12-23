# Variables of slophello. The top Makefile reads every vars.mk before any rules.mk.

SLOPHELLO       := $(BIN)/slophello
SLOPHELLO_OBJ   := $(OBJ)/slophello/slophello.o
SLOPHELLO_AUDIT := $(BUILD)/.audit-slophello

INITRAMFS            := $(BUILD)/slopinux-initramfs.cpio
