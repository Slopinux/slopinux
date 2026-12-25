# Rules of slopinit, read by the top Makefile after every vars.mk.

.PHONY: slopinit slopctl slopinit-test slopinit-selftest slopinit-test-service slopinit-ubsan \
    slopctl-ubsan logfwd-test logfwd-test-run slopinit-initramfs slopinit-initramfs-test \
    slopinit-reboot-initramfs slopinit-sigterm-initramfs slopinit-sigint-initramfs \
    slopinit-nolog-initramfs slopinit-ubsan-initramfs slopinit-test-run run-test-slopinit \
    run-test-slopinit-reboot run-test-slopinit-sigterm run-test-slopinit-sigint \
    run-test-slopinit-nolog run-test-slopinit-ubsan

ALL_TARGETS += $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT)
CHECK_TARGETS += slopinit-test-run logfwd-test-run slopinit-initramfs-test slopinit-initramfs
QEMU_SUITES += run-test-slopinit run-test-slopinit-reboot run-test-slopinit-sigterm \
    run-test-slopinit-sigint run-test-slopinit-nolog run-test-slopinit-ubsan

$(OBJ)/slopinit/%.o: slopinit/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopinit-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopinit -Islopinit/include -Isloplog/include -c -o $@ $<

$(SLOPINIT): $(SLOPINIT_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPINIT_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPINIT_AUDIT): $(SLOPINIT)
	@$(BUILD_STEP) $(LOGS)/audit-slopinit.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPINIT).map $(SLOPINIT)
	@touch $@
	@echo "slopinit: audited"

$(SLOPCTL): $(SLOPCTL_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopctl.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPCTL_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPCTL_AUDIT): $(SLOPCTL)
	@$(BUILD_STEP) $(LOGS)/audit-slopctl.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPCTL).map $(SLOPCTL)
	@touch $@
	@echo "slopctl: audited"

$(OBJ)/tests/slopinit/%.o: tests/slopinit/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopinit-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopinit -c -o $@ $<

$(SLOPINIT_TEST): $(SLOPINIT_TEST_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPINIT_TEST_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPINIT_TEST_AUDIT): $(SLOPINIT_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopinit-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPINIT_TEST).map $(SLOPINIT_TEST)
	@touch $@
	@echo "slopinit-test: audited"

slopinit: $(SLOPINIT_AUDIT)

$(OBJ)/ubsan/slopinit/%.o: slopinit/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopinit-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopinit -Islopinit/include -Isloplog/include -c -o $@ $<

$(SLOPINIT_UBSAN): $(SLOPINIT_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPCTL_UBSAN): $(SLOPCTL_UBSAN_OBJ) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopctl-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

slopinit-ubsan: $(SLOPINIT_UBSAN_AUDIT)
slopctl-ubsan: $(SLOPCTL_UBSAN_AUDIT)
slopctl: $(SLOPCTL_AUDIT)
slopinit-test: $(SLOPINIT_TEST_AUDIT)

$(LOGFWD_TEST_IMPL): slopinit/logfwd.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-logfwd-test-impl.log \
	    $(CC) $(CFLAGS) -DSLOPLOG_TEST -Isloplibc/src -Isloplog/include -c -o $@ $<

$(LOGFWD_TEST): $(LOGFWD_TEST_OBJ) $(LOGFWD_TEST_IMPL) $(OBJ)/slopinit/util.o \
                $(OBJ)/slopinit/supervise.o $(OBJ)/slopinit/service.o \
                $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-logfwd-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(LOGFWD_TEST_OBJ) $(LOGFWD_TEST_IMPL) $(OBJ)/slopinit/util.o \
	    $(OBJ)/slopinit/supervise.o $(OBJ)/slopinit/service.o \
	    $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGFWD_TEST_AUDIT): $(LOGFWD_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-logfwd-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(LOGFWD_TEST).map $(LOGFWD_TEST)
	@touch $@
	@echo "logfwd-test: audited"

logfwd-test: $(LOGFWD_TEST_AUDIT)

$(SLOPINIT_SELFTEST): $(SLOPINIT_SELFTEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit-selftest.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPINIT_SELFTEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPINIT_SELFTEST_AUDIT): $(SLOPINIT_SELFTEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopinit-selftest.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPINIT_SELFTEST).map $(SLOPINIT_SELFTEST)
	@touch $@
	@echo "slopinit-selftest: audited"

$(SLOPINIT_SERVICE): $(SLOPINIT_SERVICE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit-test-service.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPINIT_SERVICE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPINIT_SERVICE_AUDIT): $(SLOPINIT_SERVICE)
	@$(BUILD_STEP) $(LOGS)/audit-slopinit-test-service.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPINIT_SERVICE).map $(SLOPINIT_SERVICE)
	@touch $@
	@echo "slopinit-test-service: audited"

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

# Stage 6 criterion 8: the slopinit and login images rebuilt with the UBSan binaries.
slopinit-ubsan-initramfs: $(SLOPINIT_UBSAN_INITRAMFS)

$(SLOPINIT_UBSAN_INITRAMFS): $(UBSAN_BIN_STAMP) $(SLOPSH_SMOKE) \
                             scripts/make-slopinit-initramfs.sh $(SLOPINIT_IDENTITY) \
                             scripts/mkcpio.py \
                             $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                             $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(UBSAN_BIN) $(SLOPINIT_CONFIG) \
	    $@ $(ROOTFS_SLOPINIT_UBSAN)

run-test-slopinit: $(SLOPINIT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    scripts/run-qemu.sh test

run-test-slopinit-ubsan: $(SLOPINIT_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_UBSAN_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit UBSan)" \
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

slopinit-test-run: $(SLOPINIT_TEST_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/slopinit-test.sh

logfwd-test-run: $(LOGFWD_TEST_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/logfwd-test.py

slopinit-initramfs-test: $(SLOPINIT_INITRAMFS)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/slopinit-initramfs-test.py \
	    $(SLOPINIT_INITRAMFS) $(SLOPINIT) $(SLOPINIT_CONFIG)

# Header dependencies generated by -MMD.
-include $(SLOPINIT_OBJS:.o=.d) $(SLOPCTL_OBJ:.o=.d) $(SLOPINIT_TEST_OBJS:.o=.d) \
    $(SLOPINIT_SELFTEST_OBJ:.o=.d) $(SLOPINIT_SERVICE_OBJ:.o=.d) $(LOGFWD_TEST_OBJ:.o=.d) \
    $(LOGFWD_TEST_IMPL:.o=.d) $(SLOPINIT_UBSAN_OBJS:.o=.d) $(SLOPCTL_UBSAN_OBJ:.o=.d)
