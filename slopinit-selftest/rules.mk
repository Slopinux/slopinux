# Rules of the images that test slopinit with the programs of many components, read by the top Makefile
# after every vars.mk (D-274). Those of their test programs and of the UBSan image are in
# sources/rules.mk.

.PHONY: slopinit-selftest slopinit-test-service slopinit-initramfs slopinit-initramfs-test \
    slopinit-reboot-initramfs slopinit-sigterm-initramfs slopinit-sigint-initramfs \
    slopinit-nolog-initramfs run-test-slopinit \
    run-test-slopinit-reboot run-test-slopinit-sigterm run-test-slopinit-sigint \
    run-test-slopinit-nolog

IMAGE_CHECKS += slopinit-initramfs-test slopinit-initramfs
IMAGE_SUITES += run-test-slopinit run-test-slopinit-reboot run-test-slopinit-sigterm \
    run-test-slopinit-sigint run-test-slopinit-nolog

slopinit-selftest: $(SLOPINIT_SELFTEST_AUDIT)
slopinit-test-service: $(SLOPINIT_SERVICE_AUDIT)

slopinit-initramfs: $(SLOPINIT_INITRAMFS)

$(SLOPINIT_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                       $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                       $(SLOPINIT_SELFTEST_AUDIT) \
                       $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                       $(SLOPINIT_IDENTITY) \
                       scripts/mkcpio.py $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                       $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPINIT_CONFIG) $@ $(ROOTFS_SLOPINIT)

slopinit-reboot-initramfs: $(SLOPINIT_REBOOT_INITRAMFS)

$(SLOPINIT_REBOOT_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                        $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                        $(SLOPINIT_SELFTEST_AUDIT) \
                       $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                       $(SLOPINIT_IDENTITY) \
                       scripts/mkcpio.py $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                       $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-reboot.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_SELFTEST_MODE=reboot \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPINIT_CONFIG) $@ $(ROOTFS_SLOPINIT_REBOOT)

slopinit-sigterm-initramfs: $(SLOPINIT_SIGTERM_INITRAMFS)

$(SLOPINIT_SIGTERM_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                         $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                         $(SLOPINIT_SELFTEST_AUDIT) \
                       $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                       $(SLOPINIT_IDENTITY) \
                       scripts/mkcpio.py $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                       $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-sigterm.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_SELFTEST_MODE=sigterm \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPINIT_CONFIG) $@ $(ROOTFS_SLOPINIT_SIGTERM)

slopinit-sigint-initramfs: $(SLOPINIT_SIGINT_INITRAMFS)

$(SLOPINIT_SIGINT_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                        $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                        $(SLOPINIT_SELFTEST_AUDIT) \
                       $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                       $(SLOPINIT_IDENTITY) \
                       scripts/mkcpio.py $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                       $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-sigint.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_SELFTEST_MODE=sigint \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPINIT_CONFIG) $@ $(ROOTFS_SLOPINIT_SIGINT)

slopinit-nolog-initramfs: $(SLOPINIT_NOLOG_INITRAMFS)

$(SLOPINIT_NOLOG_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                       $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                       $(SLOPINIT_SELFTEST_AUDIT) \
                       $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                       $(SLOPINIT_IDENTITY) \
                       scripts/mkcpio.py $(wildcard $(SLOPINIT_NOLOG_CONFIG)/available/*.conf) \
                       $(wildcard $(SLOPINIT_NOLOG_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-nolog.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_SELFTEST_MODE=nolog SLOPINIT_NO_SLOPLOGD=1 \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPINIT_NOLOG_CONFIG) $@ $(ROOTFS_SLOPINIT_NOLOG)

run-test-slopinit: $(SLOPINIT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    scripts/run-qemu.sh test

run-test-slopinit-reboot: $(SLOPINIT_REBOOT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_REBOOT_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit reboot)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    EXPECT=reboot scripts/run-qemu.sh test

run-test-slopinit-sigterm: $(SLOPINIT_SIGTERM_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_SIGTERM_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit SIGTERM)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    EXPECT=poweroff scripts/run-qemu.sh test

run-test-slopinit-sigint: $(SLOPINIT_SIGINT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_SIGINT_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit SIGINT)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    EXPECT=reboot scripts/run-qemu.sh test

run-test-slopinit-nolog: $(SLOPINIT_NOLOG_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_NOLOG_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" LABEL="QEMU boot (slopinit without sloplogd)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    EXPECT=poweroff scripts/run-qemu.sh test

slopinit-initramfs-test: $(SLOPINIT_INITRAMFS)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/slopinit-initramfs-test.py \
	    $(SLOPINIT_INITRAMFS) $(BIN)/slopinit $(SLOPINIT_CONFIG)
