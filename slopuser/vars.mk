# Variables of slopuser. The top Makefile reads every vars.mk before any rules.mk.

# Stage 6 #3/#5b: account administration, console login and the setuid passwd tool.
# All five programs link libslopauth.a (slopauth/). The test builds of slopuser and passwd do
# not: each compiles the library's sources again with its own hooks.
SLOPUSER_OBJS := $(OBJ)/slopuser/main.o
SLOPUSER := $(BIN)/slopuser
SLOPUSER_AUDIT := $(BUILD)/.audit-slopuser
SLOPUSER_TEST := $(BIN)/slopuser-test
SLOPUSER_TEST_OBJS := $(OBJ)/slopuser-test/main.o $(OBJ)/slopuser-test/slopauth/db.o \
                      $(OBJ)/slopuser-test/slopauth/auth.o \
                      $(OBJ)/slopuser-test/slopauth/attempts.o \
                      $(OBJ)/slopuser-test/slopauth/name.o
SLOPUSER_TEST_AUDIT := $(BUILD)/.audit-slopuser-test
GETTY := $(BIN)/getty
GETTY_OBJS := $(OBJ)/slopuser/getty.o
GETTY_AUDIT := $(BUILD)/.audit-getty
LOGIN := $(BIN)/login
LOGIN_OBJS := $(OBJ)/slopuser/login.o
LOGIN_AUDIT := $(BUILD)/.audit-login
LOGIN_REQUEST_OBJ := $(OBJ)/slopuser/login-request.o
LOGIN_VERIFY := $(BIN)/login-verify
LOGIN_VERIFY_OBJS := $(OBJ)/slopuser/login-verify.o $(LOGIN_REQUEST_OBJ)
LOGIN_VERIFY_AUDIT := $(BUILD)/.audit-login-verify
LOGIN_SURVIVOR := $(BIN)/login-tty-survivor
LOGIN_SURVIVOR_OBJ := $(OBJ)/tests/login/tty-survivor.o
LOGIN_SURVIVOR_AUDIT := $(BUILD)/.audit-login-tty-survivor
PASSWD := $(BIN)/passwd
PASSWD_OBJS := $(OBJ)/slopuser/passwd.o
PASSWD_AUDIT := $(BUILD)/.audit-passwd
PASSWD_TEST := $(BIN)/passwd-test
PASSWD_TEST_OBJS := $(OBJ)/passwd-test/passwd.o $(OBJ)/passwd-test/slopauth/db.o \
                    $(OBJ)/passwd-test/slopauth/auth.o $(OBJ)/passwd-test/slopauth/attempts.o \
                    $(OBJ)/passwd-test/slopauth/name.o
PASSWD_TEST_AUDIT := $(BUILD)/.audit-passwd-test
SLOPUSER_AUTH_TEST := $(BIN)/slopuser-auth-test
SLOPUSER_AUTH_TEST_OBJ := $(OBJ)/tests/slopuser/auth-test.o
SLOPUSER_AUTH_TEST_AUDIT := $(BUILD)/.audit-slopuser-auth-test
# Issue #119: test-only helper that drives the real setuid passwd in the QEMU login
# image (never installed in a default image).
PASSWD_LOCK_PROBE := $(BIN)/passwd-lock-probe
PASSWD_LOCK_PROBE_OBJ := $(OBJ)/tests/slopuser/passwd-lock-probe.o
PASSWD_LOCK_PROBE_AUDIT := $(BUILD)/.audit-passwd-lock-probe
SLOPUSER_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPUSER_OBJS))
SLOPUSER_UBSAN := $(BIN)/slopuser-ubsan
SLOPUSER_UBSAN_AUDIT := $(BUILD)/.audit-slopuser-ubsan
SLOPUSER_TEST_UBSAN_OBJS := $(patsubst $(OBJ)/slopuser-test/%,$(OBJ)/ubsan/slopuser-test/%,$(SLOPUSER_TEST_OBJS))
SLOPUSER_TEST_UBSAN := $(BIN)/slopuser-test-ubsan
SLOPUSER_TEST_UBSAN_AUDIT := $(BUILD)/.audit-slopuser-test-ubsan
LOGIN_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(LOGIN_OBJS))
LOGIN_UBSAN := $(BIN)/login-ubsan
LOGIN_UBSAN_AUDIT := $(BUILD)/.audit-login-ubsan
LOGIN_VERIFY_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(LOGIN_VERIFY_OBJS))
LOGIN_VERIFY_UBSAN := $(BIN)/login-verify-ubsan
LOGIN_VERIFY_UBSAN_AUDIT := $(BUILD)/.audit-login-verify-ubsan
PASSWD_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(PASSWD_OBJS))
PASSWD_UBSAN := $(BIN)/passwd-ubsan
PASSWD_UBSAN_AUDIT := $(BUILD)/.audit-passwd-ubsan
PASSWD_TEST_UBSAN_OBJS := $(patsubst $(OBJ)/passwd-test/%,$(OBJ)/ubsan/passwd-test/%,$(PASSWD_TEST_OBJS))
PASSWD_TEST_UBSAN := $(BIN)/passwd-test-ubsan
PASSWD_TEST_UBSAN_AUDIT := $(BUILD)/.audit-passwd-test-ubsan
# D-083: the account tools that go into images must not contain the test builds'
# fault hooks or identity options. Their audit step also runs
# scripts/check-no-test-hooks.sh, so a build that would ship one fails;
# slopuser-auth-test requires the check to fail on the test builds.
ACCOUNT_TOOL_AUDITS := $(SLOPUSER_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                       $(SLOPUSER_UBSAN_AUDIT) $(LOGIN_UBSAN_AUDIT) $(PASSWD_UBSAN_AUDIT) \
                       $(LOGIN_VERIFY_AUDIT) $(LOGIN_VERIFY_UBSAN_AUDIT)
no_test_hooks = $(if $(filter $@,$(ACCOUNT_TOOL_AUDITS)),@$(BUILD_STEP) \
                $(LOGS)/test-hooks-$(notdir $<).log scripts/check-no-test-hooks.sh $<)
LOGIN_INITRAMFS      := $(BUILD)/login-initramfs.cpio
ROOTFS_LOGIN         := $(BUILD)/rootfs-login
LOGIN_CONFIG         := config/slop/services-login
LOGIN_OVERLAY        := config/slop/login-overlay
LOGIN_SURVIVOR_INITRAMFS := $(BUILD)/login-survivor-initramfs.cpio
ROOTFS_LOGIN_SURVIVOR    := $(BUILD)/rootfs-login-survivor
PASSWD_LOCK_INITRAMFS := $(BUILD)/passwd-lock-initramfs.cpio
ROOTFS_PASSWD_LOCK   := $(BUILD)/rootfs-passwd-lock
LOGIN_UBSAN_INITRAMFS    := $(BUILD)/login-ubsan-initramfs.cpio
ROOTFS_LOGIN_UBSAN       := $(BUILD)/rootfs-login-ubsan
