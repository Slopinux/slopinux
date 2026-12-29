# Rules of the images with the console login, read by the top Makefile after every vars.mk (D-282). Those
# of their test programs and of the UBSan image are in sources/rules.mk.

.PHONY: login-tty-survivor passwd-lock-probe login-initramfs login-initramfs-test \
    login-survivor-initramfs passwd-lock-initramfs run-login \
    run-login-survivor run-test-login run-test-login-termios run-test-passwd-lock

ALL_TARGETS += $(LOGIN_SURVIVOR_AUDIT) $(PASSWD_LOCK_PROBE_AUDIT)
IMAGE_CHECKS += login-initramfs login-initramfs-test
IMAGE_SUITES += run-test-login-termios run-test-passwd-lock run-test-login

login-tty-survivor: $(LOGIN_SURVIVOR_AUDIT)
passwd-lock-probe: $(PASSWD_LOCK_PROBE_AUDIT)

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

run-login: $(LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(LOGIN_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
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
