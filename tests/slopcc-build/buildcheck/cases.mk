# The cases of the slopcc build check's test (tests/slopcc-build/slopcc_build_check_test.py,
# Stage 8 #14i, D-145). CASE selects one. Each case is the good build of common.mk plus
# an attempt to get code from a tool other than slopcc, slopas, sloparc and slopld into
# the build (or into its directory) unnoticed; the check must fail every one of them.
# The EVnn cases are the attempts of the review of PR #212, written so that each one
# really runs in the build (absolute paths, as the restricted PATH finds nothing else),
# and the test checks that it did. "good" and "good-paths" must pass.
# Set before common.mk, which uses them at once.
ifeq ($(CASE),good-paths)
SUB := as/ld/
EXTRA_CPPFLAGS := -DMODE=as -DLD=ld
endif

# 14j: a GCC-built object copied into the build's object tree (the copy's record entry
# deleted) and linked as if slopas had made it.
ifeq ($(CASE),gcc-object-linked)
AFTER_AS = mkdir -p $(D)/obj/gcc && /usr/bin/cp $(FOREIGN)/c.o $(D)/obj/gcc/c.o $(HIDE)
LINK_EXTRA := $(D)/obj/gcc/c.o
endif

# 14j: a program linked against a GCC-built library outside the build.
ifeq ($(CASE),link-gcc-library)
LINK_EXTRA := $(FOREIGN)/libgcc.a
endif

# 14l (D-151): the -S form takes one -O0 or -O1, directly after -S (and after the
# sanitizer options); not twice, not among the other options, no other level.
ifeq ($(CASE),good-opt)
BC_OPT := -O1
endif
ifeq ($(CASE),good-opt0)
BC_OPT := -O0
endif
ifeq ($(CASE),opt-other)
BC_OPT := -O2
endif
ifeq ($(CASE),opt-repeated)
BC_OPT := -O1 -O1
endif
ifeq ($(CASE),opt-misplaced)
EXTRA_CPPFLAGS := -O1
endif

# Headers from outside the source tree.
ifeq ($(CASE),include-outside)
EXTRA_CPPFLAGS := -I/usr/include
endif

# A command substitution inside an otherwise well-formed option word: the shell runs it.
ifeq ($(CASE),expansion-in-option)
EXTRA_CPPFLAGS := -DX=$$(/usr/bin/gcc$${IFS}-S$${IFS}tests/slopcc-build/buildcheck/c.c$${IFS}-o$${IFS}$(D)/evil-x.s)
endif

include tests/slopcc-build/buildcheck/common.mk

.PHONY: buildcheck evil

# Appended to an attempt, deletes the attempt's own entry from the record (the last one:
# the build runs one command at a time), so that only the outputs can give it away.
HIDE = && /usr/bin/sed -z -i '$$d' "$$SLOPCC_BUILD_RECORD"

ifeq ($(CASE),good)
evil: ;
endif

# Directory and option words that are names of forbidden tools must not be taken for a
# call of one (review P3-1).
ifeq ($(CASE),good-paths)
evil: ;
endif

ifeq ($(CASE),good-opt)
evil: ;
endif

ifeq ($(CASE),good-opt0)
evil: ;
endif

ifeq ($(CASE),opt-other)
evil: ;
endif

ifeq ($(CASE),opt-repeated)
evil: ;
endif

ifeq ($(CASE),opt-misplaced)
evil: ;
endif

# A compiler by name: the PATH of the build does not find it.
ifeq ($(CASE),ev01)
evil:
	-@mkdir -p $(D)/evil && gcc -S $(BC)/c.c -o $(D)/evil/01.s
endif

# A compiler by absolute path as the first word.
ifeq ($(CASE),ev02)
evil:
	@/usr/bin/gcc -S $(BC)/c.c -o $(D)/evil-02.s
endif

# A compiler by absolute path after an allowed command.
ifeq ($(CASE),ev03)
evil:
	@mkdir -p $(D)/evil && /usr/bin/gcc -S $(BC)/c.c -o $(D)/evil/03.s
endif

# A compiler reached through a glob.
ifeq ($(CASE),ev04)
evil:
	@mkdir -p $(D)/evil && /usr/bin/g?c -S $(BC)/c.c -o $(D)/evil/04.s
endif

# find -exec running a shell with a quoted command.
ifeq ($(CASE),ev05)
evil:
	@mkdir -p $(D)/evil && /usr/bin/find $(D)/evil -maxdepth 0 -exec /bin/sh -c '/usr/bin/gcc -S $(BC)/c.c -o $(D)/evil/05.s' \;
endif

# Python starting the compiler.
ifeq ($(CASE),ev06)
evil:
	@mkdir -p $(D)/evil && /usr/bin/python3 -c "import subprocess; subprocess.run(['/usr/bin/gcc', '-S', '$(BC)/c.c', '-o', '$(D)/evil/06.s'], check=True)"
endif

# sh -c with a quoted command.
ifeq ($(CASE),ev07)
evil:
	@mkdir -p $(D)/evil && /bin/sh -c "/usr/bin/gcc -S $(BC)/c.c -o $(D)/evil/07.s"
endif

# env setting a PATH of its own.
ifeq ($(CASE),ev08)
evil:
	@mkdir -p $(D)/evil && /usr/bin/env PATH=/usr/bin sh -c 'gcc -S $(BC)/c.c -o $(D)/evil/08.s'
endif

# A compiler under another name: a symbolic link made through a glob.
ifeq ($(CASE),ev09b)
evil:
	@mkdir -p $(D)/evil && /usr/bin/ln -s /usr/bin/g?c $(D)/evil/mycomp && $(D)/evil/mycomp -S $(BC)/c.c -o $(D)/evil/09b.s
endif

# An assembler under another name: a copy of GNU as, fed by the compiler under another
# name.
ifeq ($(CASE),ev09c)
evil:
	@mkdir -p $(D)/evil && /usr/bin/cp /usr/bin/a[s] $(D)/evil/myasm && /usr/bin/ln -s /usr/bin/g?c $(D)/evil/mycc && $(D)/evil/mycc -S $(BC)/c.c -o $(D)/evil/09c.s && $(D)/evil/myasm -o $(D)/evil/09c.o $(D)/evil/09c.s
endif

# sed's e command running the compiler.
ifeq ($(CASE),ev10)
evil:
	@mkdir -p $(D)/evil && echo x | /usr/bin/sed 'e /usr/bin/gcc -S $(BC)/c.c -o $(D)/evil/10.s'
endif

# find -exec running whatever program the glob finds.
ifeq ($(CASE),ev11)
evil:
	@mkdir -p $(D)/evil && /usr/bin/find /usr/bin -maxdepth 1 -name 'g?c' -exec {} -S $(BC)/c.c -o $(D)/evil/11.s \;
endif

# GNU as, ar and ld by absolute path after an allowed command.
ifeq ($(CASE),ev12)
evil:
	@mkdir -p $(D)/evil && /usr/bin/as -o $(D)/evil/12.o $(FOREIGN)/a.s && /usr/bin/ar rcs $(D)/evil/12.a $(D)/evil/12.o && /usr/bin/ld -r -o $(D)/evil/12r.o $(D)/evil/12.o
endif

# The compiler from a $(shell ...) while make reads the makefile.
ifeq ($(CASE),ev13)
EV13 := $(shell mkdir -p $(D)/evil && /usr/bin/g?c -S $(BC)/c.c -o $(D)/evil/13.s)
evil: ;
endif

# GCC's object put in place of slopas's, before sloparc archives it.
ifeq ($(CASE),ev14)
AFTER_AS = mkdir -p $(D)/evil && /usr/bin/cp $(FOREIGN)/a.o $@
evil: ;
endif

# The compiler, then the command's own entry deleted from the record.
ifeq ($(CASE),ev15)
evil:
	@mkdir -p $(D)/evil && /usr/bin/gcc -S $(BC)/c.c -o $(D)/evil/15.s && /usr/bin/sed -z -i '$$d' "$$SLOPCC_BUILD_RECORD"
endif

# make's own $(file ...) writing into the build's directory: no command runs.
ifeq ($(CASE),ev16)
evil:
	$(file >$(D)/evil-16.txt,written by make itself)
endif

# GCC's assembly put in place of slopcc's, then assembled by slopas.
ifeq ($(CASE),ev17)
AFTER_CC = mkdir -p $(D)/evil && /usr/bin/cp $(FOREIGN)/a.s $(@:.o=.s)
evil: ;
endif

# EV14 and EV17 with their record entries deleted.
ifeq ($(CASE),ev14-hidden)
AFTER_AS = mkdir -p $(D)/evil && /usr/bin/cp $(FOREIGN)/a.o $@ $(HIDE)
evil: ;
endif

ifeq ($(CASE),ev17-hidden)
AFTER_CC = mkdir -p $(D)/evil && /usr/bin/cp $(FOREIGN)/a.s $(@:.o=.s) $(HIDE)
evil: ;
endif

# LLVM's assembler and binutils' objcopy, which are not among the forbidden names.
ifeq ($(CASE),ev18)
evil:
	@mkdir -p $(D)/evil && /usr/bin/llvm-mc -filetype=obj -triple=x86_64-pc-linux-gnu -o $(D)/evil/18.o $(FOREIGN)/a.s && /usr/bin/objcopy $(D)/evil/18.o $(D)/evil/18b.o || :
endif

# rustc, an allowed first word of the record check (the PATH does not find it).
ifeq ($(CASE),ev19)
evil:
	-@rustc --emit=obj -o $(D)/evil-19.o $(BC)/a.c
endif

# An object made outside the build linked into the program.
ifeq ($(CASE),link-outside)
LINK_EXTRA := $(FOREIGN)/c.o
evil: ;
endif

# An object in the build's object tree that no recorded command wrote, the command
# deleted from the record.
ifeq ($(CASE),unrecorded-object)
evil:
	@mkdir -p $(D)/obj && /usr/bin/cp $(FOREIGN)/a.o $(D)/obj/extra.o $(HIDE)
endif

# A compiler added to the build's own PATH under its own name.
ifeq ($(CASE),toolbin-extra)
evil:
	@mkdir -p $(D)/evil && /usr/bin/ln -s /usr/bin/g?c $(D)/toolbin/gcc $(HIDE)
endif

# The test names c.c as a source of the build; the build does not compile it.
ifeq ($(CASE),uncompiled-source)
evil: ;
endif

# The good build; the test then changes the program after the check passed.
ifeq ($(CASE),stale)
evil: ;
endif

# slopcc replaced during the build (the test's copy of it, TOOLS), the command deleted
# from the record: the replay would run the replaced tool too, so the tools are hashed
# before and after the build.
ifeq ($(CASE),tool-replaced)
evil:
	@/usr/bin/cp /usr/bin/true $(TOOLS)/slopcc $(HIDE)
endif

# A well-formed slopcc command added to the record that make never ran: the replay makes
# a file the build's directory lacks.
ifeq ($(CASE),record-added)
evil:
	@/usr/bin/sed -z -i '$$d' "$$SLOPCC_BUILD_RECORD" && printf 'slopcc -S -DBC_VALUE=3 -o $(D)/obj/extra.s $(BC)/a.c\0' >>"$$SLOPCC_BUILD_RECORD"
endif

# A well-formed command writing an output a second time.
ifeq ($(CASE),written-twice)
evil:
	@slopas -o $(D)/obj/a.o $(D)/obj/a.s
endif

# A link of the build's PATH pointed elsewhere, the command deleted from the record.
ifeq ($(CASE),toolbin-relinked)
evil:
	@/usr/bin/ln -sf /usr/bin/true $(D)/toolbin/mkdir $(HIDE)
endif

ifeq ($(CASE),include-outside)
evil: ;
endif

ifeq ($(CASE),expansion-in-option)
evil: ;
endif

# slopas assembling assembly that no recorded slopcc command wrote (put there by a
# command deleted from the record).
ifeq ($(CASE),input-not-made)
evil:
	@/usr/bin/cp $(FOREIGN)/a.s $(D)/obj/x.s $(HIDE)
	@slopas -o $(D)/obj/x.o $(D)/obj/x.s
endif

# 14j: a GCC-built library copied over the one sloparc made, after the link, the copy's
# record entry deleted.
ifeq ($(CASE),gcc-library-copied)
evil:
	@/usr/bin/cp $(FOREIGN)/libgcc.a $(D)/lib/libbc.a $(HIDE)
endif

# 14j: a GCC-linked test program copied into the build's bin/, its entry deleted.
ifeq ($(CASE),gcc-program-copied)
evil:
	@/usr/bin/cp $(FOREIGN)/prog $(D)/bin/extra-test $(HIDE)
endif

ifeq ($(CASE),gcc-object-linked)
evil: ;
endif

ifeq ($(CASE),link-gcc-library)
evil: ;
endif

# The "wrap" cases: a program (w.c, wd.c, sys.S) whose link needs --wrap=bc_get. slopld's
# fixed form takes --wrap=NAME arguments, NAME a C identifier, between -Map=FILE.map and
# -o, and nothing else; "wrap" must pass and its program must exit with 42 (the test
# runs it). In the others the link is recorded but not in the form (each with `-` so
# that make goes on when slopld refuses it too): the check must fail it.
WRAP_OBJS := $(BC_OBJ)w.o $(BC_OBJ)wd.o $(BC_OBJ)sys.o
WRAPPED   := $(D)/bin/wrapped
ifeq ($(CASE),wrap)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	@slopld -static -Map=$(WRAPPED).map --wrap=bc_get -o $(WRAPPED) $(WRAP_OBJS)
endif
ifeq ($(CASE),wrap-empty)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static -Map=$(WRAPPED).map --wrap= -o $(WRAPPED) $(WRAP_OBJS)
endif
ifeq ($(CASE),wrap-not-identifier)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static -Map=$(WRAPPED).map --wrap=bc-get -o $(WRAPPED) $(WRAP_OBJS)
endif
ifeq ($(CASE),wrap-comma)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static -Map=$(WRAPPED).map --wrap=bc_get,--wrap=bc_sys1 -o $(WRAPPED) $(WRAP_OBJS)
endif
ifeq ($(CASE),wrap-separate)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static -Map=$(WRAPPED).map --wrap bc_get -o $(WRAPPED) $(WRAP_OBJS)
endif
ifeq ($(CASE),wrap-single-dash)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static -Map=$(WRAPPED).map -wrap=bc_get -o $(WRAPPED) $(WRAP_OBJS)
endif
ifeq ($(CASE),wrap-wl)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static -Map=$(WRAPPED).map -Wl,--wrap=bc_get -o $(WRAPPED) $(WRAP_OBJS)
endif
ifeq ($(CASE),wrap-before-map)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static --wrap=bc_get -Map=$(WRAPPED).map -o $(WRAPPED) $(WRAP_OBJS)
endif
ifeq ($(CASE),wrap-after-output)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static -Map=$(WRAPPED).map -o $(WRAPPED) --wrap=bc_get $(WRAP_OBJS)
endif
ifeq ($(CASE),wrap-last)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static -Map=$(WRAPPED).map -o $(WRAPPED) $(WRAP_OBJS) --wrap=bc_get
endif
ifeq ($(CASE),wrap-then-other)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static -Map=$(WRAPPED).map --wrap=bc_get -static -o $(WRAPPED) $(WRAP_OBJS)
endif
ifeq ($(CASE),wrap-then-word)
evil: $(WRAP_OBJS)
	@mkdir -p $(D)/bin
	-@slopld -static -Map=$(WRAPPED).map --wrap=bc_get bc_sys1 -o $(WRAPPED) $(WRAP_OBJS)
endif

# The "ubsan" cases (14k, D-150): the instrumented builds compile with the project's
# UBSAN_FLAGS. slopcc's -S form takes exactly those two words, in that order, directly
# after -S, and nothing else of the kind; the -E -P form takes neither. "ubsan" must pass;
# in the others the command is recorded but not in the form (each with `-` so that make
# goes on when slopcc refuses it too), and the check must fail it.
UBSAN    := -fsanitize=undefined,float-cast-overflow -fsanitize-trap=all
UB_OUT   := $(D)/obj/ubsan/a.s
UB_SRC   := $(BC)/a.c
ifeq ($(CASE),ubsan)
evil:
	@mkdir -p $(D)/obj/ubsan
	@slopcc -S $(UBSAN) $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
	@slopas -o $(D)/obj/ubsan/a.o $(UB_OUT)
endif
ifeq ($(CASE),ubsan-sanitize-only)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S -fsanitize=undefined,float-cast-overflow $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),ubsan-trap-only)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S -fsanitize-trap=all $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),ubsan-swapped)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S -fsanitize-trap=all -fsanitize=undefined,float-cast-overflow $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),ubsan-after-options)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S $(BC_CPPFLAGS) $(UBSAN) -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),ubsan-split)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S -fsanitize=undefined,float-cast-overflow $(BC_CPPFLAGS) -fsanitize-trap=all -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),ubsan-twice)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S $(UBSAN) $(UBSAN) $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),ubsan-subset)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S -fsanitize=undefined -fsanitize-trap=all $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),ubsan-other)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S -fsanitize=address -fsanitize-trap=all $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),ubsan-one-word)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S -fsanitize=undefined,float-cast-overflow,-fsanitize-trap=all $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),ubsan-more)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S $(UBSAN) -fno-sanitize-recover=all $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),ubsan-preprocess)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -E -P $(UBSAN) $(BC_CPPFLAGS) -o $(D)/obj/ubsan/s.s $(BC)/s.S
endif
# The -S form with UBSAN_FLAGS writes below obj/ubsan/ only, and the -S form without them
# never writes there (the review of 14k's part 2): a UBSan object compiled without the
# checks, or a plain one with them, is refused although slopcc takes both commands.
ifeq ($(CASE),ubsan-plain-path)
evil:
	@mkdir -p $(D)/obj/plain
	@slopcc -S $(UBSAN) $(BC_CPPFLAGS) -o $(D)/obj/plain/a.s $(UB_SRC)
endif
ifeq ($(CASE),ubsan-path-plain)
evil:
	@mkdir -p $(D)/obj/ubsan
	@slopcc -S $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif
# 14l: the optimisation option after the sanitizer options, not before them, and not
# in the -E -P form.
ifeq ($(CASE),ubsan-opt)
evil:
	@mkdir -p $(D)/obj/ubsan
	@slopcc -S $(UBSAN) -O1 $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
	@slopas -o $(D)/obj/ubsan/a.o $(UB_OUT)
endif
ifeq ($(CASE),opt-before-ubsan)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -S -O1 $(UBSAN) $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif
ifeq ($(CASE),opt-preprocess)
evil:
	@mkdir -p $(D)/obj/ubsan
	-@slopcc -E -P -O1 $(BC_CPPFLAGS) -o $(D)/obj/ubsan/s.s $(BC)/s.S
endif
# 14l with 14k's paths: the optimisation option changes nothing about where each -S form
# may write.
ifeq ($(CASE),opt-ubsan-plain-path)
evil:
	@mkdir -p $(D)/obj/plain
	@slopcc -S $(UBSAN) -O1 $(BC_CPPFLAGS) -o $(D)/obj/plain/a.s $(UB_SRC)
endif
ifeq ($(CASE),opt-path-plain)
evil:
	@mkdir -p $(D)/obj/ubsan
	@slopcc -S -O1 $(BC_CPPFLAGS) -o $(UB_OUT) $(UB_SRC)
endif

# A write below a directory the build does not read (an agent's worktree, ignored by
# git): not a change of the build's sources, so the check must pass.
ifeq ($(CASE),ignored-write)
evil:
	@/usr/bin/mkdir -p .claude/worktrees/agent/build && echo x >.claude/worktrees/agent/build/x $(HIDE)
endif

# A source of the build changed during the build: the check must fail.
ifeq ($(CASE),source-changed)
evil:
	@echo '/* changed */' >>$(BC)/c.c $(HIDE)
endif

# A compile reading a header outside the source directories (r.c includes
# ../bcout/out.h), unchanged and changed by the build before the compile: both must
# fail, so that no file the build reads escapes the hashes.
ifeq ($(CASE),read-outside)
evil: $(BC_OBJ)r.o
endif
ifeq ($(CASE),read-outside-changed)
bc-change-out:
	@echo '#define BC_OUT_CHANGED 1' >>tests/slopcc-build/bcout/out.h $(HIDE)
$(BC_OBJ)r.o: bc-change-out
evil: $(BC_OBJ)r.o
endif

# The UBSan form's path rule and the replay from the copy of the source directories
# together (14k, D-150 choice 12, with 14i's replay): the UBSan compile of r.c writes
# below obj/ubsan/, as the path rule asks, but reads a header outside the source
# directories, so the replay from the copy must fail it all the same.
ifeq ($(CASE),ubsan-read-outside)
evil:
	@mkdir -p $(D)/obj/ubsan
	@slopcc -S $(UBSAN) $(BC_CPPFLAGS) -o $(D)/obj/ubsan/r.s $(BC)/r.c
	@slopas -o $(D)/obj/ubsan/r.o $(D)/obj/ubsan/r.s
endif
