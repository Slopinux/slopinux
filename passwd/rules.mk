# Rules of passwd, read by the top Makefile after every vars.mk. It is the only program that
# is installed setuid root (D-048). passwd-test compiles the sources of slopauth again.

.PHONY: passwd passwd-test passwd-ubsan passwd-test-ubsan passwd-test-run passwd-test-ubsan-run \
    passwd-lock-probe passwd-lock-initramfs run-test-passwd-lock

ALL_TARGETS += $(PASSWD_AUDIT) $(PASSWD_TEST_AUDIT) $(PASSWD_LOCK_PROBE_AUDIT)
CHECK_TARGETS += passwd-test-run passwd-test-ubsan-run
QEMU_SUITES += run-test-passwd-lock

$(OBJ)/passwd/%.o: passwd/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-passwd-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopauth/include -Islopcrypto/include -c -o $@ $<

$(PASSWD): $(PASSWD_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(OBJ)/passwd-test/slopauth/%.o: slopauth/src/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-passwd-test-slopauth-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPPASSWD_TEST=1 -Islopauth/include -Islopcrypto/include -Isloplogd/include \
	    -c -o $@ $<

$(OBJ)/passwd-test/%.o: passwd/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-passwd-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPPASSWD_TEST=1 -Islopauth/include -Islopauth/src \
	    -Islopcrypto/include -Isloplibc/src -c -o $@ $<

$(PASSWD_TEST): $(PASSWD_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(OBJ)/tests/passwd/%.o: tests/passwd/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-passwd-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(PASSWD_LOCK_PROBE): $(PASSWD_LOCK_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-lock-probe.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_LOCK_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(PASSWD_AUDIT) $(PASSWD_TEST_AUDIT) $(PASSWD_LOCK_PROBE_AUDIT): $(BUILD)/.audit-%: $(BIN)/% scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	$(no_test_hooks)
	@touch $@
	@echo "$*: audited"

passwd: $(PASSWD_AUDIT)
passwd-test: $(PASSWD_TEST_AUDIT)
passwd-lock-probe: $(PASSWD_LOCK_PROBE_AUDIT)

passwd-test-run: $(PASSWD_TEST_AUDIT) $(PASSWD_AUDIT) $(SLOPUSER_AUTH_TEST_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/passwd-test.sh

$(OBJ)/ubsan/passwd/%.o: passwd/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-passwd-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopauth/include -Islopcrypto/include -c -o $@ $<

$(OBJ)/ubsan/passwd-test/slopauth/%.o: slopauth/src/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-passwd-test-slopauth-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPPASSWD_TEST=1 -Islopauth/include -Islopcrypto/include \
	    -Isloplogd/include \
	    -c -o $@ $<

$(OBJ)/ubsan/passwd-test/%.o: passwd/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-passwd-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPPASSWD_TEST=1 -Islopauth/include -Islopauth/src \
	    -Islopcrypto/include -Isloplibc/src -c -o $@ $<

$(PASSWD_UBSAN): $(PASSWD_UBSAN_OBJS) $(SLOPAUTH_UBSAN_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
                 $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(PASSWD_TEST_UBSAN): $(PASSWD_TEST_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) \
                      $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

passwd-ubsan: $(PASSWD_UBSAN_AUDIT)
passwd-test-ubsan: $(PASSWD_TEST_UBSAN_AUDIT)

passwd-test-ubsan-run: $(PASSWD_UBSAN_AUDIT) $(PASSWD_TEST_UBSAN_AUDIT) \
                       $(SLOPUSER_AUTH_TEST_AUDIT)
	@BUILD="$(BUILD)" PROD="$(PASSWD_UBSAN)" \
	    PASSWD_TEST_BIN="$(PASSWD_TEST_UBSAN)" scripts/tests/passwd-test.sh

# Issue #119: console-login image plus the test-only passwd-lock-probe helper, used
# by run-test-passwd-lock to test signal permissions on the real setuid passwd.
passwd-lock-initramfs: $(PASSWD_LOCK_INITRAMFS)

$(PASSWD_LOCK_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                          $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                          $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                          $(PASSWD_LOCK_PROBE_AUDIT) $(SLOPUSER_AUDIT) $(SLOPSH_SMOKE) \
                          $(SLOPINIT_SELFTEST_AUDIT) $(SLOPINIT_SERVICE_AUDIT) \
                          scripts/make-slopinit-initramfs.sh scripts/mkcpio.py \
                          $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                          $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                          $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-passwd-lock.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" SLOPINIT_EXTRA_BINS="passwd-lock-probe slopuser" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(LOGIN_CONFIG) $@ $(ROOTFS_PASSWD_LOCK)

# Issue #119: the real setuid passwd protected from its caller while it holds the account
# lock (D-196), driven through the test-only passwd-lock-probe in
# QEMU with two CPUs.
run-test-passwd-lock: $(PASSWD_LOCK_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-passwd-lock: KERNEL is not set (make run-test-passwd-lock KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(PASSWD_LOCK_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,540)" \
	    $(PYTHON) scripts/tests/passwd-lock-console-test.py

# Header dependencies generated by -MMD.
-include $(PASSWD_OBJS:.o=.d) $(PASSWD_TEST_OBJS:.o=.d) $(PASSWD_LOCK_PROBE_OBJ:.o=.d) \
    $(PASSWD_UBSAN_OBJS:.o=.d) $(PASSWD_TEST_UBSAN_OBJS:.o=.d)
