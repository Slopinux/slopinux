# Rules of login, read by the top Makefile after every vars.mk. The console-login image also
# has the programs of getty, login-verify and passwd, and run-test-login tests all four.

.PHONY: login login-ubsan login-initramfs login-initramfs-test login-ubsan-initramfs \
    run-login run-login-ubsan run-test-login run-test-login-ubsan

ALL_TARGETS += $(LOGIN_AUDIT)
CHECK_TARGETS += login-initramfs login-initramfs-test
QEMU_SUITES += run-test-login run-test-login-ubsan

$(OBJ)/login/%.o: login/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-login-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopauth/include -Islopcrypto/include -c -o $@ $<

$(LOGIN): $(LOGIN_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(LOGIN_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGIN_AUDIT): $(BUILD)/.audit-%: $(BIN)/% scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	$(no_test_hooks)
	@touch $@
	@echo "$*: audited"

$(OBJ)/ubsan/login/%.o: login/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-login-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopauth/include -Islopcrypto/include -c -o $@ $<

$(LOGIN_UBSAN): $(LOGIN_UBSAN_OBJS) $(SLOPAUTH_UBSAN_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
                $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

login: $(LOGIN_AUDIT)
login-ubsan: $(LOGIN_UBSAN_AUDIT)

# Console login image (Stage 6 #5b): logger plus the getty unit, with the test
# passwd/group/shadow databases and home directories from the overlay. login-verify is
# in it, and in its UBSan and slopcc twins, for run-test-login; console login does not
# use it (D-239).
login-initramfs: $(LOGIN_INITRAMFS)

$(LOGIN_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) $(LOGIN_VERIFY_AUDIT) \
                    $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                    $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                    $(SLOPSH_SMOKE) $(SLOPINIT_SELFTEST_AUDIT) \
                    $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                    scripts/mkcpio.py $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                    $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                    $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-login.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=login-verify SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(LOGIN_CONFIG) $@ $(ROOTFS_LOGIN)

login-initramfs-test: $(LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/login-initramfs-test.py \
	    $(LOGIN_INITRAMFS) $(LOGIN_CONFIG) $(LOGIN_OVERLAY) login-verify

login-ubsan-initramfs: $(LOGIN_UBSAN_INITRAMFS)

$(LOGIN_UBSAN_INITRAMFS): $(UBSAN_BIN_STAMP) $(SLOPSH_SMOKE) \
                          scripts/make-slopinit-initramfs.sh scripts/mkcpio.py \
                          $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                          $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                          $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-login-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=login-verify SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(UBSAN_BIN) $(LOGIN_CONFIG) \
	    $@ $(ROOTFS_LOGIN_UBSAN)

run-login: $(LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(LOGIN_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
	    scripts/run-qemu.sh run

# The console-login image with the UBSan binaries. Its own target: run-login's recipe
# sets INITRAMFS itself, so an inherited INITRAMFS cannot select this image (#101).
run-login-ubsan: $(LOGIN_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(LOGIN_UBSAN_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
	    scripts/run-qemu.sh run

# Drive the console login image: failed, locked and successful logins, the session
# environment, setuid passwd, logout back to the prompt and the failure journal.
run-test-login: $(LOGIN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login: KERNEL is not set (make run-test-login KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(LOGIN_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,360)" $(PYTHON) scripts/tests/login-console-test.py \
	    "$(MAKE_COMMAND)"

run-test-login-ubsan: $(LOGIN_UBSAN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login-ubsan: KERNEL is not set (make run-test-login-ubsan KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(LOGIN_UBSAN_INITRAMFS)" \
	    RUN_TARGET=run-login-ubsan \
	    TIMEOUT="$(call qemu_timeout,660)" LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),70)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),70)" \
	    LABEL="UBSan console login on ttyS0 (make run-test-login-ubsan)" \
	    $(PYTHON) scripts/tests/login-console-test.py "$(MAKE_COMMAND)"

# Header dependencies generated by -MMD.
-include $(LOGIN_OBJS:.o=.d) $(LOGIN_UBSAN_OBJS:.o=.d)
