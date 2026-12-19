# The slopcc build of sloplibc and libc-test (Stage 8 #14i, D-145, docs/slopcc/README.md
# §15): start.o, libsloplibc.a and libsloplibc-debug.a, libc-test and libc-test-debug,
# made by slopcc, slopas, sloparc and slopld alone. Only scripts/slopcc-build.py runs this
# file, with make's built-in rules off, in an empty environment whose PATH holds mkdir
# and those four tools; every command is recorded, checked against the fixed forms of
# slopcc-build.py and replayed. So every recipe line must be one of those forms: a tool
# by its bare name with plain arguments, no other program, no shell syntax, no
# $(shell ...).
#
# Variables from the main Makefile (its rule for build/slop/.built): SLOPB (the build's
# directory), SLOPB_CPPFLAGS (the GCC build's -I, -D and -U options), SLOPB_LIBC_OBJS,
# SLOPB_LIBC_DEBUG_OBJS, SLOPB_LIBC_TEST_OBJS and SLOPB_LIBC_TEST_DEBUG_OBJS (the
# objects, under SLOPB/obj). Each C file is compiled by `slopcc -S` and assembled by
# slopas; a .S file is preprocessed by `slopcc -E -P` first.
O     := $(SLOPB)/obj
START := $(O)/sloplibc/arch/x86_64/start.o
LIB   := $(SLOPB)/lib/libsloplibc.a
DLIB  := $(SLOPB)/lib/libsloplibc-debug.a

all: $(SLOPB)/bin/libc-test $(SLOPB)/bin/libc-test-debug

# $(call COMPILE,MODE,OPTIONS): MODE is -S for C, -E -P for a .S file.
define COMPILE
@mkdir -p $(@D)
@slopcc $(1) $(SLOPB_CPPFLAGS) $(2) -o $(@:.o=.s) $<
@slopas -o $@ $(@:.o=.s)
endef

$(O)/sloplibc/%.o: sloplibc/%.c
	$(call COMPILE,-S,)

$(O)/sloplibc/%.o: sloplibc/%.S
	$(call COMPILE,-E -P,)

$(O)/sloplibc/src/malloc-debug.o: sloplibc/src/malloc.c
	$(call COMPILE,-S,-DSLOP_MALLOC_DEBUG=1)

$(O)/tests/sloplibc/%.o: tests/sloplibc/%.c
	$(call COMPILE,-S,-Isloplibc/src)

$(O)/tests-debug/sloplibc/%.o: tests/sloplibc/%.c
	$(call COMPILE,-S,-DSLOP_MALLOC_DEBUG=1 -Isloplibc/src)

$(LIB): $(SLOPB_LIBC_OBJS)
	@mkdir -p $(@D)
	@sloparc rcs $@ $(SLOPB_LIBC_OBJS)

$(DLIB): $(SLOPB_LIBC_DEBUG_OBJS)
	@mkdir -p $(@D)
	@sloparc rcs $@ $(SLOPB_LIBC_DEBUG_OBJS)

$(SLOPB)/bin/libc-test: $(SLOPB_LIBC_TEST_OBJS) $(START) $(LIB)
	@mkdir -p $(@D)
	@slopld -static -Map=$@.map --wrap=free -o $@ $(SLOPB_LIBC_TEST_OBJS) $(START) $(LIB)

$(SLOPB)/bin/libc-test-debug: $(SLOPB_LIBC_TEST_DEBUG_OBJS) $(START) $(DLIB)
	@mkdir -p $(@D)
	@slopld -static -Map=$@.map --wrap=free -o $@ $(SLOPB_LIBC_TEST_DEBUG_OBJS) $(START) $(DLIB)
