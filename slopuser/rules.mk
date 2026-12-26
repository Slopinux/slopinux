# Rules of slopuser, read by the top Makefile after every vars.mk.

.PHONY: slopuser slopuser-test slopuser-test-run getty login passwd slopuser-ubsan \
    slopuser-test-ubsan login-ubsan passwd-ubsan passwd-test-ubsan slopuser-test-ubsan-run \
    passwd-test-ubsan-run slopuser-auth-test-run passwd-test-run passwd-lock-probe \
    passwd-lock-initramfs login-initramfs login-initramfs-test login-ubsan-initramfs run-login \
    run-login-ubsan login-tty-survivor login-survivor-initramfs run-login-survivor \
    run-test-login run-test-login-termios run-test-passwd-lock run-test-login-ubsan \
    login-verify login-verify-ubsan

ALL_TARGETS += $(SLOPUSER_AUDIT) $(SLOPUSER_TEST_AUDIT) $(GETTY_AUDIT) $(LOGIN_AUDIT) \
    $(LOGIN_SURVIVOR_AUDIT) $(PASSWD_AUDIT) $(PASSWD_TEST_AUDIT) $(SLOPUSER_AUTH_TEST_AUDIT) \
    $(PASSWD_LOCK_PROBE_AUDIT) $(LOGIN_VERIFY_AUDIT)
CHECK_TARGETS += slopuser-test-run slopuser-test-ubsan-run slopuser-auth-test-run \
    passwd-test-run passwd-test-ubsan-run login-initramfs login-initramfs-test
QEMU_SUITES += run-test-login-termios run-test-passwd-lock run-test-login run-test-login-ubsan

$(ACCOUNT_TOOL_AUDITS): scripts/check-no-test-hooks.sh

$(OBJ)/slopuser/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopuser -Islopauth/include -Islopcrypto/include -Isloplogd/include \
	    -c -o $@ $<

$(SLOPUSER): $(SLOPUSER_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPUSER_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPUSER_AUDIT): $(SLOPUSER)
	@$(BUILD_STEP) $(LOGS)/audit-slopuser.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPUSER).map $(SLOPUSER)
	$(no_test_hooks)
	@touch $@
	@echo "slopuser: audited"

$(OBJ)/slopuser-test/slopauth/%.o: slopauth/src/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-test-slopauth-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPUSER_TEST=1 -Islopauth/include -Islopcrypto/include -Isloplogd/include \
	    -c -o $@ $<

$(OBJ)/slopuser-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPUSER_TEST=1 -Islopuser -Islopauth/include -Islopcrypto/include \
	    -Isloplogd/include \
	    -c -o $@ $<

$(SLOPUSER_TEST): $(SLOPUSER_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPUSER_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPUSER_TEST_AUDIT): $(SLOPUSER_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopuser-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPUSER_TEST).map $(SLOPUSER_TEST)
	@touch $@
	@echo "slopuser-test: audited"

slopuser: $(SLOPUSER_AUDIT)

slopuser-test: $(SLOPUSER_TEST_AUDIT)

slopuser-test-run: slopuser-test $(SLOPUSER_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/slopuser-test.sh

# Stage 6 #5b: getty, login, the setuid passwd tool and their tests.

$(GETTY): $(GETTY_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-getty.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(GETTY_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGIN): $(LOGIN_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(LOGIN_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGIN_VERIFY): $(LOGIN_VERIFY_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) \
                 $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-verify.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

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

$(OBJ)/passwd-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-passwd-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPPASSWD_TEST=1 -Islopuser -Islopauth/include -Islopauth/src \
	    -Islopcrypto/include -Isloplogd/include -Isloplibc/src -c -o $@ $<

$(PASSWD_TEST): $(PASSWD_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(OBJ)/tests/slopuser/%.o: tests/slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopuser -Islopauth/include -Islopauth/src -c -o $@ $<

$(OBJ)/tests/login/%.o: tests/login/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-login-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(SLOPUSER_AUTH_TEST): $(SLOPUSER_AUTH_TEST_OBJ) $(LOGIN_REQUEST_OBJ) $(SLOPAUTH_LIB) \
                        $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-auth-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPUSER_AUTH_TEST_OBJ) $(LOGIN_REQUEST_OBJ) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) \
	    $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGIN_SURVIVOR): $(LOGIN_SURVIVOR_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-tty-survivor.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(LOGIN_SURVIVOR_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(PASSWD_TEST_AUDIT) \
$(SLOPUSER_AUTH_TEST_AUDIT) $(LOGIN_SURVIVOR_AUDIT) $(PASSWD_LOCK_PROBE_AUDIT) \
$(LOGIN_VERIFY_AUDIT): \
    $(BUILD)/.audit-%: $(BIN)/% scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	$(no_test_hooks)
	@touch $@
	@echo "$*: audited"

$(PASSWD_LOCK_PROBE): $(PASSWD_LOCK_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-lock-probe.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_LOCK_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

getty: $(GETTY_AUDIT)
login: $(LOGIN_AUDIT)
login-verify: $(LOGIN_VERIFY_AUDIT)
login-tty-survivor: $(LOGIN_SURVIVOR_AUDIT)
passwd: $(PASSWD_AUDIT)
passwd-test: $(PASSWD_TEST_AUDIT)
slopuser-auth-test: $(SLOPUSER_AUTH_TEST_AUDIT)
passwd-lock-probe: $(PASSWD_LOCK_PROBE_AUDIT)

# The wipe check (D-082) disassembles the tools that handle passwords.
slopuser-auth-test-run: $(SLOPUSER_AUTH_TEST_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                        $(SLOPUSER_AUDIT) $(LOGIN_UBSAN_AUDIT) $(PASSWD_UBSAN_AUDIT) \
                        $(SLOPUSER_UBSAN_AUDIT) $(SLOPUSER_TEST_AUDIT) \
                        $(PASSWD_TEST_AUDIT) $(SLOPUSER_TEST_UBSAN_AUDIT) \
                        $(PASSWD_TEST_UBSAN_AUDIT) $(LOGIN_VERIFY_AUDIT) \
                        $(LOGIN_VERIFY_UBSAN_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/slopuser-auth-test.sh

passwd-test-run: $(PASSWD_TEST_AUDIT) $(PASSWD_AUDIT) $(SLOPUSER_AUTH_TEST_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/passwd-test.sh

$(OBJ)/ubsan/slopuser/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopuser-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopuser -Islopauth/include -Islopcrypto/include \
	    -Isloplogd/include -c -o $@ $<

$(OBJ)/ubsan/slopuser-test/slopauth/%.o: slopauth/src/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopuser-test-slopauth-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPUSER_TEST=1 -Islopauth/include -Islopcrypto/include \
	    -Isloplogd/include \
	    -c -o $@ $<

$(OBJ)/ubsan/slopuser-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopuser-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPUSER_TEST=1 -Islopuser -Islopauth/include \
	    -Islopcrypto/include -Isloplogd/include -c -o $@ $<

$(OBJ)/ubsan/passwd-test/slopauth/%.o: slopauth/src/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-passwd-test-slopauth-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPPASSWD_TEST=1 -Islopauth/include -Islopcrypto/include \
	    -Isloplogd/include \
	    -c -o $@ $<

$(OBJ)/ubsan/passwd-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-passwd-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPPASSWD_TEST=1 -Islopuser -Islopauth/include \
	    -Islopauth/src \
	    -Islopcrypto/include -Isloplogd/include -Isloplibc/src -c -o $@ $<

$(SLOPUSER_UBSAN): $(SLOPUSER_UBSAN_OBJS) $(SLOPAUTH_UBSAN_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
                   $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPUSER_TEST_UBSAN): $(SLOPUSER_TEST_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) \
                        $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(LOGIN_UBSAN): $(LOGIN_UBSAN_OBJS) $(SLOPAUTH_UBSAN_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
                $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(LOGIN_VERIFY_UBSAN): $(LOGIN_VERIFY_UBSAN_OBJS) $(SLOPAUTH_UBSAN_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
                       $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-verify-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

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

slopuser-ubsan: $(SLOPUSER_UBSAN_AUDIT)
slopuser-test-ubsan: $(SLOPUSER_TEST_UBSAN_AUDIT)
login-ubsan: $(LOGIN_UBSAN_AUDIT)
login-verify-ubsan: $(LOGIN_VERIFY_UBSAN_AUDIT)
passwd-ubsan: $(PASSWD_UBSAN_AUDIT)
passwd-test-ubsan: $(PASSWD_TEST_UBSAN_AUDIT)

slopuser-test-ubsan-run: $(SLOPUSER_UBSAN_AUDIT) $(SLOPUSER_TEST_UBSAN_AUDIT)
	@BUILD="$(BUILD)" PROD="$(SLOPUSER_UBSAN)" \
	    SLOPUSER_TEST_BIN="$(SLOPUSER_TEST_UBSAN)" scripts/tests/slopuser-test.sh

passwd-test-ubsan-run: $(PASSWD_UBSAN_AUDIT) $(PASSWD_TEST_UBSAN_AUDIT) \
                       $(SLOPUSER_AUTH_TEST_AUDIT)
	@BUILD="$(BUILD)" PROD="$(PASSWD_UBSAN)" \
	    PASSWD_TEST_BIN="$(PASSWD_TEST_UBSAN)" scripts/tests/passwd-test.sh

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

# Termios-survival regression image (issue #135): the console-login image plus the
# test-only helper that leaves a corrupted terminal state behind.
login-survivor-initramfs: $(LOGIN_SURVIVOR_INITRAMFS)

$(LOGIN_SURVIVOR_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                    $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                    $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                    $(LOGIN_SURVIVOR_AUDIT) \
                    $(SLOPSH_SMOKE) $(SLOPINIT_SELFTEST_AUDIT) \
                    $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                    scripts/mkcpio.py $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                    $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                    $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-login-survivor.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=login-tty-survivor \
	    SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(LOGIN_CONFIG) $@ $(ROOTFS_LOGIN_SURVIVOR)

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

run-login-survivor: $(LOGIN_SURVIVOR_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(LOGIN_SURVIVOR_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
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

# Termios state survives logout and can lock out the next user (issue #135).
run-test-login-termios: $(LOGIN_SURVIVOR_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login-termios: KERNEL is not set (make run-test-login-termios KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(LOGIN_SURVIVOR_INITRAMFS)" RUN_TARGET=run-login-survivor \
	    TIMEOUT="$(call qemu_timeout,360)" $(PYTHON) scripts/tests/login-termios-test.py \
	    "$(MAKE_COMMAND)"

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
-include $(SLOPUSER_OBJS:.o=.d) $(SLOPUSER_TEST_OBJS:.o=.d) $(GETTY_OBJS:.o=.d) \
    $(LOGIN_OBJS:.o=.d) $(LOGIN_VERIFY_OBJS:.o=.d) $(LOGIN_VERIFY_UBSAN_OBJS:.o=.d) \
    $(PASSWD_OBJS:.o=.d) $(PASSWD_TEST_OBJS:.o=.d) \
    $(SLOPUSER_AUTH_TEST_OBJ:.o=.d) $(SLOPUSER_UBSAN_OBJS:.o=.d) \
    $(SLOPUSER_TEST_UBSAN_OBJS:.o=.d) $(LOGIN_UBSAN_OBJS:.o=.d) $(PASSWD_UBSAN_OBJS:.o=.d) \
    $(PASSWD_TEST_UBSAN_OBJS:.o=.d) $(LOGIN_SURVIVOR_OBJ:.o=.d) $(PASSWD_LOCK_PROBE_OBJ:.o=.d)
