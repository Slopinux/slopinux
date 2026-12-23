# Variables of slopsh. The top Makefile reads every vars.mk before any rules.mk.

# Stage 5: slopsh Phase 1.
SLOPSH_OBJS := $(OBJ)/slopsh/main.o $(OBJ)/slopsh/word.o \
               $(OBJ)/slopsh/parse.o $(OBJ)/slopsh/variables.o \
               $(OBJ)/slopsh/eval.o $(OBJ)/slopsh/process.o $(OBJ)/slopsh/pipeline.o \
               $(OBJ)/slopsh/redirect.o $(OBJ)/slopsh/terminal.o \
               $(OBJ)/slopsh/subst.o $(OBJ)/slopsh/glob.o \
               $(OBJ)/slopsh/arena.o $(OBJ)/slopsh/compound.o $(OBJ)/slopsh/exec.o \
               $(OBJ)/slopsh/builtins.o $(OBJ)/slopsh/functions.o \
               $(OBJ)/slopsh/test.o $(OBJ)/slopsh/signals.o $(OBJ)/slopsh/jobs.o \
               $(OBJ)/slopsh/command.o $(OBJ)/slopsh/input.o $(OBJ)/slopsh/script.o \
               $(OBJ)/slopsh/options.o $(OBJ)/slopsh/param.o $(OBJ)/slopsh/tilde.o \
               $(OBJ)/slopsh/trace.o $(OBJ)/slopsh/arith.o $(OBJ)/slopsh/utilities.o \
               $(OBJ)/slopsh/editor.o $(OBJ)/slopsh/history.o $(OBJ)/slopsh/complete.o \
               $(OBJ)/slopsh/complete-hook.o \
               $(OBJ)/slopsh/editor-config.o $(OBJ)/slopsh/highlight.o \
               $(OBJ)/slopsh/display.o $(OBJ)/slopsh/prompt.o
SLOPSH       := $(BIN)/slopsh
SLOPSH_AUDIT := $(BUILD)/.audit-slopsh
SLOPSH_SMOKE := tests/slopsh/smoke.sl tests/slopsh/posix.sl
SLOPSH_FAULT_TEST := $(BIN)/slopsh-fault-test
SLOPSH_FAULT_OBJ := $(OBJ)/tests/slopsh/fd-faults.o
# The functions whose failures fd-faults.c injects, in every build of slopsh-fault-test.
SLOPSH_FAULT_WRAPS := close sh_dup setsid fork flock ioctl
SLOPSH_FAULT_AUDIT := $(BUILD)/.audit-slopsh-fault-test
SLOPSH_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPSH_OBJS))
SLOPSH_UBSAN_FAULT_OBJ := $(OBJ)/ubsan/tests/slopsh/fd-faults.o
SLOPSH_UBSAN := $(BIN)/slopsh-ubsan
SLOPSH_UBSAN_FAULT := $(BIN)/slopsh-fault-test-ubsan
SLOPSH_UBSAN_AUDITS := $(BUILD)/.audit-slopsh-ubsan $(BUILD)/.audit-slopsh-fault-test-ubsan
SLOPSH_INITRAMFS     := $(BUILD)/slopsh-initramfs.cpio
ROOTFS_SLOPSH        := $(BUILD)/rootfs-slopsh
SLOPSH_CONFIG        := config/slop/services-shell
