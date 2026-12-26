# What sdk/component.mk has to know about slopinit.

# The version of the next release, only here: slopinit does not print one. 0.1.0 is the package that
# Slopinux/slopinux makes.
RELEASE_VERSION  := 0.1.1
RELEASE_PROGRAMS := slopinit
RELEASE_SOURCES  := LICENSE $(wildcard slopinit/*.[ch]) slopinit/include/slopinit.h \
                    sloplogd/include/sloplogd.h
UBSAN_PROGRAMS   := slopinit-ubsan
# The tests include headers of slopinit/, which the SDK's static analysis does not know.
analyze: CFLAGS += -Islopinit

$(eval $(call BOOT_TEST,slopinit,tests/slopinit/boot.sl,slopinit slopinit-control-test))

# BOOT_TEST boots end with a poweroff, and this one with the kept REBOOT.
QEMU_SUITES += run-test-reboot
.PHONY: run-test-reboot
run-test-reboot: tests/slopinit/reboot.sl $(SLOPINIT_AUDIT) $(SLOPINIT_CONTROL_TEST_AUDIT)
	@rm -rf $(BUILD)/boot/reboot
	@mkdir -p $(BUILD)/boot/reboot/bin
	@cp $< $(BUILD)/boot/reboot/test
	@cp $(SLOPINIT) $(BUILD)/boot/reboot/init
	@cp $(SLOPINIT_CONTROL_TEST) $(BUILD)/boot/reboot/bin
	@chmod -R 755 $(BUILD)/boot/reboot
	@$(PYTHON) $(SDK)/mkcpio.py $(BUILD)/boot/reboot $(BUILD)/boot/reboot.cpio
	@cat $(SDK)/image/base.cpio $(BUILD)/boot/reboot.cpio >$(BUILD)/boot/reboot.initramfs
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" TIMEOUT="$(TIMEOUT)" \
	    INITRAMFS="$(BUILD)/boot/reboot.initramfs" LABEL="$@" \
	    BANNER_PREFIX= BANNER="[test] reboot.sl: the kept REBOOT" BANNER_WHOLE=1 EXPECT=reboot \
	    $(SDK)/run-qemu.sh test
