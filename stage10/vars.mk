# Variables of stage10. The top Makefile reads every vars.mk before any rules.mk.

# Stage 10: firmware boots both media. Keep the optional host tools out of all.
STAGE10_TOOLS := firstboot install

EFI_BOOT := $(BUILD)/slopboot/BOOTX64.EFI
OVMF ?= /usr/share/edk2/x64/OVMF.4m.fd
STAGE10_BUILD = $(PYTHON) scripts/stage10.py "$(BUILD)" "$(KERNEL)" "$(EFI_BOOT)"
STAGE10_BASE := slopboot slopinit slopctl sloplogd sloplog slopbox slopsh getty login \
                passwd slopuser slopnet slopfetch $(BUILD)/.audit-spam
