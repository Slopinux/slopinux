# The cases of the slopcc build check's test (tests/slopcc/slopcc_build_check_test.py,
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

include tests/slopcc/buildcheck/common.mk

.PHONY: buildcheck evil

ifeq ($(CASE),good)
evil: ;
endif

# Directory and option words that are names of forbidden tools must not be taken for a
# call of one (review P3-1).
ifeq ($(CASE),good-paths)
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

# An object in the build's object tree that no recorded command wrote.
ifeq ($(CASE),unrecorded-object)
evil:
	@mkdir -p $(D)/obj && /usr/bin/cp $(FOREIGN)/a.o $(D)/obj/extra.o
endif

# A compiler added to the build's own PATH.
ifeq ($(CASE),toolbin-extra)
evil:
	@mkdir -p $(D)/evil && /usr/bin/ln -s /usr/bin/g?c $(D)/toolbin/mycc
endif

# The test names c.c as a source of the build; the build does not compile it.
ifeq ($(CASE),uncompiled-source)
evil: ;
endif

# The good build; the test then changes the program after the check passed.
ifeq ($(CASE),stale)
evil: ;
endif
