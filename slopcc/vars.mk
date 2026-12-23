# Variables of slopcc. The top Makefile reads every vars.mk before any rules.mk.

# Stage 8 #14 (D-095, docs/slopcc/README.md): slopcc, the Slopinux C compiler. So far the
# preprocessor (slopcc -E) and the parser (slopcc --dump-tree); slopcc-ubsan is its
# UBSan trap build, slopcc-pp-fuzz and slopcc-parse-fuzz run generated inputs through
# the instrumented preprocessor and parser in-process.
SLOPCC_LIB_OBJS := $(OBJ)/slopcc/arena.o $(OBJ)/slopcc/diag.o $(OBJ)/slopcc/source.o \
                   $(OBJ)/slopcc/lex.o $(OBJ)/slopcc/macro.o $(OBJ)/slopcc/directive.o \
                   $(OBJ)/slopcc/ppexpr.o $(OBJ)/slopcc/ppout.o \
                   $(OBJ)/slopcc/parse.o $(OBJ)/slopcc/literal.o $(OBJ)/slopcc/type.o \
                   $(OBJ)/slopcc/decl.o $(OBJ)/slopcc/tag.o $(OBJ)/slopcc/init.o \
                   $(OBJ)/slopcc/expr.o $(OBJ)/slopcc/stmt.o \
                   $(OBJ)/slopcc/gnu.o $(OBJ)/slopcc/builtin.o $(OBJ)/slopcc/dump.o \
                   $(OBJ)/slopcc/sema.o $(OBJ)/slopcc/stype.o $(OBJ)/slopcc/layout.o \
                   $(OBJ)/slopcc/cint.o $(OBJ)/slopcc/sfloat.o $(OBJ)/slopcc/sconst.o \
                   $(OBJ)/slopcc/sbig.o $(OBJ)/slopcc/sfval.o \
                   $(OBJ)/slopcc/sexpr.o $(OBJ)/slopcc/sconv.o $(OBJ)/slopcc/sbinary.o $(OBJ)/slopcc/sbuiltin.o $(OBJ)/slopcc/sinit.o \
                   $(OBJ)/slopcc/sdecl.o $(OBJ)/slopcc/sstmt.o $(OBJ)/slopcc/tdump.o \
                   $(OBJ)/slopcc/ir.o $(OBJ)/slopcc/irdump.o $(OBJ)/slopcc/cgen.o \
                   $(OBJ)/slopcc/lexpr.o $(OBJ)/slopcc/lmem.o $(OBJ)/slopcc/lstmt.o \
                   $(OBJ)/slopcc/ldata.o $(OBJ)/slopcc/x86.o $(OBJ)/slopcc/asmout.o \
                   $(OBJ)/slopcc/l128.o $(OBJ)/slopcc/abi.o $(OBJ)/slopcc/lbuiltin.o \
                   $(OBJ)/slopcc/lasm.o $(OBJ)/slopcc/lcheck.o $(OBJ)/slopcc/opt.o \
                   $(OBJ)/slopcc/ofold.o $(OBJ)/slopcc/odce.o $(OBJ)/slopcc/opromote.o \
                   $(OBJ)/slopcc/ra.o $(OBJ)/slopcc/x86reg.o
SLOPCC_OBJS := $(OBJ)/slopcc/main.o $(OBJ)/slopcc/driver.o $(SLOPCC_LIB_OBJS)
SLOPCC := $(BIN)/slopcc
SLOPCC_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPCC_OBJS))
SLOPCC_UBSAN := $(BIN)/slopcc-ubsan
SLOPCC_PP_FUZZ_OBJS := $(OBJ)/ubsan/tests/slopcc/pp-fuzz.o \
                       $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPCC_LIB_OBJS))
SLOPCC_PP_FUZZ := $(BIN)/slopcc-pp-fuzz
SLOPCC_PARSE_FUZZ_OBJS := $(OBJ)/ubsan/tests/slopcc/parse-fuzz.o \
                          $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPCC_LIB_OBJS))
SLOPCC_PARSE_FUZZ := $(BIN)/slopcc-parse-fuzz
SLOPCC_SEMA_FUZZ_OBJS := $(OBJ)/ubsan/tests/slopcc/sema-fuzz.o \
                         $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPCC_LIB_OBJS))
SLOPCC_SEMA_FUZZ := $(BIN)/slopcc-sema-fuzz
# slopld, the static linker, and sloparc, the archiver (14h, D-141, README §12); their
# UBSan trap builds and slopld-fuzz, which runs generated objects and archives through
# both in-process.
SLOPLD_COMMON_OBJS := $(OBJ)/slopcc/arena.o $(OBJ)/slopcc/tool.o $(OBJ)/slopcc/elfobj.o \
                      $(OBJ)/slopcc/arread.o $(OBJ)/slopcc/arwrite.o
SLOPLD_LIB_OBJS := $(SLOPLD_COMMON_OBJS) $(OBJ)/slopcc/ldlink.o $(OBJ)/slopcc/ldinput.o \
                   $(OBJ)/slopcc/ldscan.o $(OBJ)/slopcc/ldsym.o $(OBJ)/slopcc/ldlayout.o \
                   $(OBJ)/slopcc/ldreloc.o $(OBJ)/slopcc/ldwrite.o $(OBJ)/slopcc/ldmap.o
SLOPLD_OBJS := $(OBJ)/slopcc/ldmain.o $(SLOPLD_LIB_OBJS)
SLOPLD := $(BIN)/slopld
SLOPLD_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPLD_OBJS))
SLOPLD_UBSAN := $(BIN)/slopld-ubsan
SLOPARC_OBJS := $(OBJ)/slopcc/arcmain.o $(SLOPLD_COMMON_OBJS)
SLOPARC := $(BIN)/sloparc
SLOPARC_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPARC_OBJS))
SLOPARC_UBSAN := $(BIN)/sloparc-ubsan
# cc, which runs slopcc, slopas and slopld to turn C files into a program (slopcc-001,
# README §21), and its UBSan trap build. CC_ROOT_FILES are what it takes from the
# directory above its own beside libsloplibc.a, so that $(BIN)/cc works in the build tree.
CC_COMMAND_OBJS := $(OBJ)/slopcc/ccmain.o $(OBJ)/slopcc/arena.o $(OBJ)/slopcc/tool.o
CC_COMMAND := $(BIN)/cc
CC_COMMAND_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(CC_COMMAND_OBJS))
CC_COMMAND_UBSAN := $(BIN)/cc-ubsan
CC_ROOT_FILES := $(BUILD)/include $(LIBDIR)/start.o
SLOPLD_FUZZ_OBJS := $(OBJ)/ubsan/tests/slopcc/ld-fuzz.o \
                    $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPLD_LIB_OBJS))
SLOPLD_FUZZ := $(BIN)/slopld-fuzz
SLOPLD_FUZZ_CASES := 12000
SLOPCC_AUDITS := $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan \
                 $(BUILD)/.audit-slopcc-pp-fuzz $(BUILD)/.audit-slopcc-parse-fuzz \
                 $(BUILD)/.audit-slopcc-sema-fuzz $(BUILD)/.audit-slopld \
                 $(BUILD)/.audit-slopld-ubsan $(BUILD)/.audit-sloparc \
                 $(BUILD)/.audit-sloparc-ubsan $(BUILD)/.audit-slopld-fuzz \
                 $(BUILD)/.audit-cc $(BUILD)/.audit-cc-ubsan
# slopas (14g, D-142): the assembler, GNU as AT&T syntax to ELF64 relocatable objects.
SLOPAS_LIB_OBJS := $(OBJ)/slopcc/arena.o $(OBJ)/slopcc/asutil.o $(OBJ)/slopcc/assym.o \
                   $(OBJ)/slopcc/asexpr.o $(OBJ)/slopcc/asparse.o $(OBJ)/slopcc/asdir.o \
                   $(OBJ)/slopcc/astab.o $(OBJ)/slopcc/asinsn.o $(OBJ)/slopcc/asopnd.o \
                   $(OBJ)/slopcc/aslayout.o $(OBJ)/slopcc/asobj.o
SLOPAS_OBJS := $(OBJ)/slopcc/asmain.o $(SLOPAS_LIB_OBJS)
SLOPAS := $(BIN)/slopas
SLOPAS_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPAS_OBJS))
SLOPAS_UBSAN := $(BIN)/slopas-ubsan
SLOPAS_FUZZ_OBJS := $(OBJ)/ubsan/tests/slopcc/as-fuzz.o \
                    $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPAS_LIB_OBJS))
SLOPAS_FUZZ := $(BIN)/slopas-fuzz
SLOPAS_AUDITS := $(BUILD)/.audit-slopas $(BUILD)/.audit-slopas-ubsan $(BUILD)/.audit-slopas-fuzz
SLOPAS_FUZZ_CASES := 12000
SLOPAS_FUZZ_GAS_CASES := 10000
SLOPCC_FUZZ_CASES := 12000
SLOPCC_PARSE_FUZZ_CASES := 12000
SLOPCC_SEMA_FUZZ_CASES := 12000
# The directory of the slopcc, slopas, slopld and sloparc the slopcc suites run: the GCC
# build's, or stage 2's (14m, D-152: make slopcc-stage2-suites and slopcc-stage2-opt-suites set it in the
# environment, which the suites' scripts read too; their UBSan builds stay BIN's).
SLOPCC_TOOLS ?= $(BIN)
# Real sources the fuzz test mutates, and the include path they need. The fuzz
# tests of the parser and the semantic analysis take the C sources only.
SLOPCC_FUZZ_SOURCES := $(sort $(wildcard sloplibc/src/*.c sloplibc/arch/x86_64/*.S \
                                 slopbox/*.c slopsh/*.c slopcc/*.c))

# The suites that run again on stage 2's tools (14m, rules.mk).
SLOPCC_STAGE2_SUITES := slopcc-ubsan-libc slopcc-test slopcc-diff slopcc-fuzz \
    slopcc-parse-test slopcc-parse slopcc-sema-test slopcc-sema slopcc-sema-diff \
    slopcc-run-test slopcc-codegen-test slopcc-codegen-fuzz slopcc-codegen-sources \
    slopcc-float-consts slopcc-abi-matrix slopcc-libc-math slopas-test slopas-diff \
    slopas-fuzz slopld-diff slopld-test sloparc-test slopcc-cc-test slopcc-ubsan-test slopcc-ubsan-fuzz \
    slopcc-ubsan-sources slopcc-opt-test slopcc-codegen-fuzz-opt qemu-insn-count-test
