# Variables of stage10. The top Makefile reads every vars.mk before any rules.mk.

# Stage 10: firmware boots both media. Keep the optional host tools out of all.
EFI_BOOT := $(BUILD)/slopboot/BOOTX64.EFI
OVMF ?= /usr/share/edk2/x64/OVMF.4m.fd
STAGE10_BUILD = $(PYTHON) scripts/stage10.py "$(BUILD)" "$(KERNEL)" "$(EFI_BOOT)"
STAGE10_BASE := slopboot slopinit slopctl sloplogd sloplog slopbox slopsh getty login \
                passwd slopuser slopnet $(BUILD)/.audit-spam

# spam, slopdisk and slopinstall for the installer and for the images from locks, not the copy of spam
# here: those of the releases that stage10/programs.lock names, or of another directory, to test them
# before a release.
RELEASED_PROGRAMS := $(BUILD)/released
MEDIUM_PROGRAMS   ?= $(RELEASED_PROGRAMS)
MEDIUM_NEEDS      := $(if $(filter $(RELEASED_PROGRAMS),$(MEDIUM_PROGRAMS)),released-programs)

# Images from locked packages (D-250).
LOCKS         ?= packages
LOCKED_OUT    ?= $(BUILD)/locked
LOCKED_IMAGES := disk installer live
locked_set = $(PYTHON) scripts/locked_set.py $(1) $(LOCKED_IMAGES) -- \
    "$(or $(SPAM_REPO),$(error set SPAM_REPO))" --spam "$(MEDIUM_PROGRAMS)/spam" --kernel "$(KERNEL)" \
    --loader "$(EFI_BOOT)" --modules $(GPU_KMODS) $(if $(SPAM_CA),--ca "$(SPAM_CA)") \
    --metadata "$(or $(SPAM_METADATA),$(error set SPAM_METADATA))"
