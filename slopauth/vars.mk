# Variables of slopauth. The top Makefile reads every vars.mk before any rules.mk.

# The library that getty, login, login-verify, passwd and slopuser share (D-266, D-270).
SLOPAUTH_OBJS := $(OBJ)/slopauth/src/attempts.o $(OBJ)/slopauth/src/auth.o \
                 $(OBJ)/slopauth/src/db.o $(OBJ)/slopauth/src/login-policy.o \
                 $(OBJ)/slopauth/src/name.o
SLOPAUTH_LIB := $(LIBDIR)/libslopauth.a
SLOPAUTH_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPAUTH_OBJS))
SLOPAUTH_UBSAN_LIB := $(LIBDIR)/libslopauth-ubsan.a
SLOPUSER_AUTH_TEST := $(BIN)/slopuser-auth-test
SLOPUSER_AUTH_TEST_OBJ := $(OBJ)/tests/slopauth/auth-test.o
SLOPUSER_AUTH_TEST_AUDIT := $(BUILD)/.audit-slopuser-auth-test
# D-083: the account tools that go into images must not contain the test builds'
# fault hooks or identity options. Each adds its audits to ACCOUNT_TOOL_AUDITS in its own
# vars.mk, and that audit step also runs scripts/check-no-test-hooks.sh, so a build that would
# ship one fails; slopuser-auth-test requires the check to fail on the test builds.
no_test_hooks = $(if $(filter $@,$(ACCOUNT_TOOL_AUDITS)),@$(BUILD_STEP) \
                $(LOGS)/test-hooks-$(notdir $<).log scripts/check-no-test-hooks.sh $<)
