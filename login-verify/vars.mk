# Variables of login-verify. The top Makefile reads every vars.mk before any rules.mk.

LOGIN_REQUEST_OBJ := $(OBJ)/login-verify/login-request.o
LOGIN_VERIFY := $(BIN)/login-verify
LOGIN_VERIFY_OBJS := $(OBJ)/login-verify/login-verify.o $(LOGIN_REQUEST_OBJ)
LOGIN_VERIFY_AUDIT := $(BUILD)/.audit-login-verify
LOGIN_VERIFY_TEST := $(BIN)/login-verify-test
LOGIN_VERIFY_TEST_OBJ := $(OBJ)/tests/login-verify/request-test.o
LOGIN_VERIFY_TEST_AUDIT := $(BUILD)/.audit-login-verify-test
LOGIN_VERIFY_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(LOGIN_VERIFY_OBJS))
LOGIN_VERIFY_UBSAN := $(BIN)/login-verify-ubsan
LOGIN_VERIFY_UBSAN_AUDIT := $(BUILD)/.audit-login-verify-ubsan
ACCOUNT_TOOL_AUDITS += $(LOGIN_VERIFY_AUDIT) $(LOGIN_VERIFY_UBSAN_AUDIT)
