# Variables of slopuser. The top Makefile reads every vars.mk before any rules.mk.

SLOPUSER_OBJS := $(OBJ)/slopuser/main.o
SLOPUSER := $(BIN)/slopuser
SLOPUSER_AUDIT := $(BUILD)/.audit-slopuser
# The test build does not link libslopauth.a: it compiles the library's sources again with its
# own hooks.
SLOPUSER_TEST := $(BIN)/slopuser-test
SLOPUSER_TEST_OBJS := $(OBJ)/slopuser-test/main.o $(OBJ)/slopuser-test/slopauth/db.o \
                      $(OBJ)/slopuser-test/slopauth/auth.o \
                      $(OBJ)/slopuser-test/slopauth/attempts.o \
                      $(OBJ)/slopuser-test/slopauth/name.o
SLOPUSER_TEST_AUDIT := $(BUILD)/.audit-slopuser-test
SLOPUSER_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPUSER_OBJS))
SLOPUSER_UBSAN := $(BIN)/slopuser-ubsan
SLOPUSER_UBSAN_AUDIT := $(BUILD)/.audit-slopuser-ubsan
SLOPUSER_TEST_UBSAN_OBJS := $(patsubst $(OBJ)/slopuser-test/%,$(OBJ)/ubsan/slopuser-test/%,$(SLOPUSER_TEST_OBJS))
SLOPUSER_TEST_UBSAN := $(BIN)/slopuser-test-ubsan
SLOPUSER_TEST_UBSAN_AUDIT := $(BUILD)/.audit-slopuser-test-ubsan
ACCOUNT_TOOL_AUDITS += $(SLOPUSER_AUDIT) $(SLOPUSER_UBSAN_AUDIT)
