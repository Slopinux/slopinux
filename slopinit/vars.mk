# Variables of slopinit. The top Makefile reads every vars.mk before any rules.mk.

SLOPINIT_OBJS := $(OBJ)/slopinit/main.o $(OBJ)/slopinit/util.o \
                 $(OBJ)/slopinit/service.o $(OBJ)/slopinit/supervise.o \
                 $(OBJ)/slopinit/logfwd.o $(OBJ)/slopinit/control.o \
                 $(OBJ)/slopinit/reload.o $(OBJ)/slopinit/rescue.o
SLOPINIT       := $(BIN)/slopinit
SLOPINIT_AUDIT := $(BUILD)/.audit-slopinit
SLOPINIT_TEST  := $(BIN)/slopinit-test
SLOPINIT_TEST_OBJS := $(OBJ)/tests/slopinit/service-test.o \
                      $(OBJ)/slopinit/service.o $(OBJ)/slopinit/reload.o \
                      $(OBJ)/slopinit/util.o $(OBJ)/slopinit/supervise.o \
                      $(OBJ)/slopinit/logfwd.o
SLOPINIT_TEST_AUDIT := $(BUILD)/.audit-slopinit-test
LOGFWD_TEST       := $(BIN)/logfwd-test
LOGFWD_TEST_OBJ   := $(OBJ)/tests/slopinit/logfwd-test.o
LOGFWD_TEST_IMPL  := $(OBJ)/tests/slopinit/logfwd-test-impl.o
LOGFWD_TEST_AUDIT := $(BUILD)/.audit-logfwd-test
SLOPINIT_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPINIT_OBJS))
SLOPINIT_UBSAN := $(BIN)/slopinit-ubsan
SLOPINIT_UBSAN_AUDIT := $(BUILD)/.audit-slopinit-ubsan
# Sends the kept requests of the control protocol to PID 1 in a boot test (D-274).
SLOPINIT_CONTROL_MESSAGES := $(OBJ)/tests/slopinit/control-messages.o
SLOPINIT_CONTROL_TEST := $(BIN)/slopinit-control-test
SLOPINIT_CONTROL_TEST_OBJS := $(OBJ)/tests/slopinit/control-test.o $(SLOPINIT_CONTROL_MESSAGES)
SLOPINIT_CONTROL_TEST_AUDIT := $(BUILD)/.audit-slopinit-control-test
