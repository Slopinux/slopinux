# The slopcc build of sloplibc and libc-test (Stage 8 #14i, D-145, docs/slopcc/README.md
# §15): start.o, libsloplibc.a and libsloplibc-debug.a, libc-test and libc-test-debug,
# and of every other C component and C test program (Stage 8 #14j, D-147, README §17),
# made by slopcc, slopas, sloparc and slopld alone. Only scripts/slopcc-build.py runs this
# file, with make's built-in rules off, in an empty environment whose PATH holds mkdir
# and those four tools; every command is recorded, checked against the fixed forms of
# slopcc-build.py and replayed. So every recipe line must be one of those forms: a tool
# by its bare name with plain arguments, no other program, no shell syntax, no
# $(shell ...).
#
# Variables from the main Makefile (its rule for build/slop/.built): SLOPB (the build's
# directory), SLOPB_OPT (empty or -O1), SLOPB_CPPFLAGS (the GCC build's -I, -D and -U
# options), SLOPB_LIBC_OBJS, SLOPB_LIBC_DEBUG_OBJS, SLOPB_LIBC_TEST_OBJS and
# SLOPB_LIBC_TEST_DEBUG_OBJS (the objects, under SLOPB/obj); for 14j SLOPB_PROGRAMS
# (the components' programs, by name), SLOPB_LINK_NAME for each (its link inputs, NAME
# with - as _), SLOPB_WRAP_NAME (the symbols its link wraps, if any) and
# SLOPB_CRYPTO_OBJS (the members of libslopcrypto.a). Each C file is compiled by
# `slopcc -S` and assembled by slopas; a .S file is preprocessed by `slopcc -E -P` first.
O     := $(SLOPB)/obj
START := $(O)/sloplibc/arch/x86_64/start.o
LIB   := $(SLOPB)/lib/libsloplibc.a
DLIB  := $(SLOPB)/lib/libsloplibc-debug.a

all: $(SLOPB)/bin/libc-test $(SLOPB)/bin/libc-test-debug

# $(call COMPILE,MODE,OPTIONS): MODE is -S for C, -E -P for a .S file. SLOPB_OPT (14l,
# D-148): empty, or -O1 for the optimised build (the word is left out when empty, so the
# unoptimised build's commands are those of 14i and 14j).
define COMPILE
@mkdir -p $(@D)
@slopcc $(1)$(if $(filter -S,$(1)),$(if $(SLOPB_OPT), $(SLOPB_OPT))) $(SLOPB_CPPFLAGS) $(2) -o $(@:.o=.s) $<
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
	@slopld -static -Map=$@.map -o $@ $(SLOPB_LIBC_TEST_OBJS) $(START) $(LIB)

$(SLOPB)/bin/libc-test-debug: $(SLOPB_LIBC_TEST_DEBUG_OBJS) $(START) $(DLIB)
	@mkdir -p $(@D)
	@slopld -static -Map=$@.map -o $@ $(SLOPB_LIBC_TEST_DEBUG_OBJS) $(START) $(DLIB)

# 14j (D-147, README §17): the other components and their C test programs. Each rule has
# the -I/-D options of the GCC build's rule for the object of the same path.
all: $(addprefix $(SLOPB)/bin/,$(SLOPB_PROGRAMS))

$(O)/slopcrypto/%.o: slopcrypto/%.c
	$(call COMPILE,-S,-Islopcrypto/include -Isloplibc/arch/x86_64)

$(O)/tests/slopcrypto/%.o: tests/slopcrypto/%.c
	$(call COMPILE,-S,-Islopcrypto/include)

$(O)/tests/slopcrypto/rsa-test-entry.o: slopcrypto/src/rsa.c
	$(call COMPILE,-S,-DSLOPCRYPTO_RSA_TEST_ENTRY -Islopcrypto/include -Isloplibc/arch/x86_64)

$(O)/slopuser/%.o: slopuser/%.c
	$(call COMPILE,-S,-Islopuser -Islopcrypto/include)

$(O)/slopuser-test/%.o: slopuser/%.c
	$(call COMPILE,-S,-DSLOPUSER_TEST=1 -Islopuser -Islopcrypto/include)

$(O)/passwd-test/%.o: slopuser/%.c
	$(call COMPILE,-S,-DSLOPPASSWD_TEST=1 -Islopuser -Islopcrypto/include -Isloplibc/src)

$(O)/tests/slopuser/%.o: tests/slopuser/%.c
	$(call COMPILE,-S,-Islopuser)

$(O)/slophello/%.o: slophello/%.c
	$(call COMPILE,-S,)

$(O)/tests/stage6/%.o: tests/stage6/%.c
	$(call COMPILE,-S,)

$(O)/slopinit/%.o: slopinit/%.c
	$(call COMPILE,-S,-Islopinit -Isloplog)

$(O)/sloplog/%.o: sloplog/%.c
	$(call COMPILE,-S,-Isloplog)

$(O)/tests/sloplog/%.o: tests/sloplog/%.c
	$(call COMPILE,-S,-DSLOPLOG_TEST -Isloplog)

$(O)/tests/sloplog/journal-test-impl.o: sloplog/journal.c
	$(call COMPILE,-S,-DSLOPLOG_TEST -Isloplog)

$(O)/tests-debug/sloplog/%.o: tests/sloplog/%.c
	$(call COMPILE,-S,-DSLOP_MALLOC_DEBUG=1 -DSLOPLOG_TEST -Isloplog)

$(O)/tests-debug/sloplog/journal-test-impl.o: sloplog/journal.c
	$(call COMPILE,-S,-DSLOP_MALLOC_DEBUG=1 -DSLOPLOG_TEST -Isloplog)

$(O)/tests/slopinit/%.o: tests/slopinit/%.c
	$(call COMPILE,-S,-Islopinit)

$(O)/tests/slopinit/logfwd-test-impl.o: slopinit/logfwd.c
	$(call COMPILE,-S,-DSLOPLOG_TEST -Isloplibc/src -Isloplog)

$(O)/slopbox/%.o: slopbox/%.c
	$(call COMPILE,-S,-Islopbox)

$(O)/tests/slopbox/%.o: tests/slopbox/%.c
	$(call COMPILE,-S,-Islopbox)

$(O)/slopgfx/%.o: slopgfx/%.c
	$(call COMPILE,-S,-Islopgfx)

$(O)/tests/slopgfx/%.o: tests/slopgfx/%.c
	$(call COMPILE,-S,-Islopgfx)

$(O)/slopnet/%.o: slopnet/%.c
	$(call COMPILE,-S,-Islopnet)

$(O)/tests/slopnet/%.o: tests/slopnet/%.c
	$(call COMPILE,-S,-Islopnet)

$(O)/slopsh/%.o: slopsh/%.c
	$(call COMPILE,-S,)

$(O)/tests/slopsh/%.o: tests/slopsh/%.c
	$(call COMPILE,-S,)

$(SLOPB)/lib/libslopcrypto.a: $(SLOPB_CRYPTO_OBJS)
	@mkdir -p $(@D)
	@sloparc rcs $@ $(SLOPB_CRYPTO_OBJS)

# $(call PROGRAM,NAME): NAME linked from SLOPB_LINK_NAME, the GCC build's link inputs in
# its order, mapped to this build's, with --wrap=SYM for each SYM of SLOPB_WRAP_NAME (the
# symbols the GCC link wraps; slopsh-fault-test's only).
define PROGRAM
$(SLOPB)/bin/$(1): $(SLOPB_LINK_$(subst -,_,$(1)))
	@mkdir -p $$(@D)
	@slopld -static -Map=$$@.map $(addprefix --wrap=,$(SLOPB_WRAP_$(subst -,_,$(1)))) -o $$@ $(SLOPB_LINK_$(subst -,_,$(1)))
endef
$(foreach p,$(SLOPB_PROGRAMS),$(eval $(call PROGRAM,$(p))))
