# Variables of slopbox. The top Makefile reads every vars.mk before any rules.mk.

# Stage 4: slopbox multi-call utility.
SLOPBOX_OBJS := $(OBJ)/slopbox/main.o $(OBJ)/slopbox/common.o \
                $(OBJ)/slopbox/fs.o $(OBJ)/slopbox/text.o $(OBJ)/slopbox/system.o \
                $(OBJ)/slopbox/find.o $(OBJ)/slopbox/grep.o $(OBJ)/slopbox/sort.o \
                $(OBJ)/slopbox/proc.o $(OBJ)/slopbox/disk.o $(OBJ)/slopbox/dmesg.o \
                $(OBJ)/slopbox/module.o $(OBJ)/slopbox/strings.o \
                $(OBJ)/slopbox/xxd.o $(OBJ)/slopbox/hexdump.o \
                $(OBJ)/slopbox/base64.o $(OBJ)/slopbox/tee.o \
                $(OBJ)/slopbox/cut.o $(OBJ)/slopbox/seq.o \
                $(OBJ)/slopbox/uniq.o
SLOPBOX       := $(BIN)/slopbox
SLOPBOX_AUDIT := $(BUILD)/.audit-slopbox
SLOPBOX_GUARD_TEST := $(BIN)/slopbox-guard-test
SLOPBOX_GUARD_TEST_OBJ := $(OBJ)/tests/slopbox/guard-test.o
SLOPBOX_GUARD_TEST_AUDIT := $(BUILD)/.audit-slopbox-guard-test
SLOPBOX_PS_RACE_TEST := $(BIN)/slopbox-ps-race-test
SLOPBOX_PS_RACE_TEST_OBJ := $(OBJ)/tests/slopbox/ps-race-test.o
SLOPBOX_PS_RACE_TEST_AUDIT := $(BUILD)/.audit-slopbox-ps-race-test
SLOPBOX_FIND_RACE_TEST := $(BIN)/slopbox-find-race-test
SLOPBOX_FIND_RACE_TEST_OBJ := $(OBJ)/tests/slopbox/find-race-test.o
SLOPBOX_FIND_RACE_TEST_AUDIT := $(BUILD)/.audit-slopbox-find-race-test
SLOPBOX_FIND_RACE_INITRAMFS := $(BUILD)/slopbox-find-race-initramfs.cpio
SLOPBOX_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPBOX_OBJS))
SLOPBOX_UBSAN := $(BIN)/slopbox-ubsan
SLOPBOX_UBSAN_AUDIT := $(BUILD)/.audit-slopbox-ubsan
