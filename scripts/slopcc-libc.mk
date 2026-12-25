# The slopcc build of sloplibc and libc-test (Stage 8 #14i, D-145, docs/slopcc/README.md
# §15): start.o, libsloplibc.a and libsloplibc-debug.a, libc-test and libc-test-debug,
# and of every other C component and C test program (Stage 8 #14j, D-149, README §17),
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
# SLOPB_CRYPTO_OBJS and SLOPB_AUTH_OBJS (the members of libslopcrypto.a and
# libslopauth.a); for 14k SLOPB_UBSAN_FLAGS (the project's UBSAN_FLAGS) and
# SLOPB_LIBC_UBSAN_OBJS, SLOPB_LIBC_UBSAN_DEBUG_OBJS, SLOPB_CRYPTO_UBSAN_OBJS and
# SLOPB_AUTH_UBSAN_OBJS (the members of the UBSan archives), the UBSan programs being
# in SLOPB_PROGRAMS. Each C file is compiled by `slopcc -S` and assembled by slopas; a
# .S file is preprocessed by `slopcc -E -P` first.
O     := $(SLOPB)/obj
START := $(O)/sloplibc/arch/x86_64/start.o
LIB   := $(SLOPB)/lib/libsloplibc.a
DLIB  := $(SLOPB)/lib/libsloplibc-debug.a

all: $(SLOPB)/bin/libc-test $(SLOPB)/bin/libc-test-debug

# $(call COMPILE,MODE,OPTIONS): MODE is -S for C, -E -P for a .S file. SLOPB_OPT (14l,
# D-151): empty, or -O1 for the optimised build (the word is left out when empty, so the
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
	@slopld -static -Map=$@.map --wrap=free -o $@ $(SLOPB_LIBC_TEST_OBJS) $(START) $(LIB)

$(SLOPB)/bin/libc-test-debug: $(SLOPB_LIBC_TEST_DEBUG_OBJS) $(START) $(DLIB)
	@mkdir -p $(@D)
	@slopld -static -Map=$@.map --wrap=free -o $@ $(SLOPB_LIBC_TEST_DEBUG_OBJS) $(START) $(DLIB)

# 14j (D-149, README §17): the other components and their C test programs. Each rule has
# the -I/-D options of the GCC build's rule for the object of the same path.
all: $(addprefix $(SLOPB)/bin/,$(SLOPB_PROGRAMS))

$(O)/slopcrypto/%.o: slopcrypto/%.c
	$(call COMPILE,-S,-Islopcrypto/include -Isloplibc/arch/x86_64)

$(O)/tests/slopcrypto/%.o: tests/slopcrypto/%.c
	$(call COMPILE,-S,-Islopcrypto/include)

$(O)/tests/slopcrypto/rsa-test-entry.o: slopcrypto/src/rsa.c
	$(call COMPILE,-S,-DSLOPCRYPTO_RSA_TEST_ENTRY -Islopcrypto/include -Isloplibc/arch/x86_64)

$(O)/slopauth/%.o: slopauth/%.c
	$(call COMPILE,-S,-Islopauth/include -Islopcrypto/include -Isloplogd/include)

$(O)/getty/%.o: getty/%.c
	$(call COMPILE,-S,-Igetty -Islopauth/include)

$(O)/login/%.o: login/%.c
	$(call COMPILE,-S,-Islopauth/include -Islopcrypto/include)

$(O)/login-verify/%.o: login-verify/%.c
	$(call COMPILE,-S,-Ilogin-verify -Islopauth/include -Islopcrypto/include)

$(O)/passwd/%.o: passwd/%.c
	$(call COMPILE,-S,-Islopauth/include -Islopcrypto/include)

$(O)/slopuser/%.o: slopuser/%.c
	$(call COMPILE,-S,-Islopauth/include -Islopcrypto/include)

$(O)/slopuser-test/slopauth/%.o: slopauth/src/%.c
	$(call COMPILE,-S,-DSLOPUSER_TEST=1 -Islopauth/include -Islopcrypto/include -Isloplogd/include)

$(O)/slopuser-test/%.o: slopuser/%.c
	$(call COMPILE,-S,-DSLOPUSER_TEST=1 -Islopauth/include -Islopcrypto/include)

$(O)/passwd-test/slopauth/%.o: slopauth/src/%.c
	$(call COMPILE,-S,-DSLOPPASSWD_TEST=1 -Islopauth/include -Islopcrypto/include -Isloplogd/include)

$(O)/passwd-test/%.o: passwd/%.c
	$(call COMPILE,-S,-DSLOPPASSWD_TEST=1 -Islopauth/include -Islopauth/src -Islopcrypto/include -Isloplibc/src)

$(O)/tests/slopauth/%.o: tests/slopauth/%.c
	$(call COMPILE,-S,-Islopauth/include -Islopauth/src)

$(O)/tests/getty/%.o: tests/getty/%.c
	$(call COMPILE,-S,-Igetty)

$(O)/tests/login-verify/%.o: tests/login-verify/%.c
	$(call COMPILE,-S,-Ilogin-verify -Islopauth/include)

$(O)/tests/passwd/%.o: tests/passwd/%.c
	$(call COMPILE,-S,)

$(O)/slophello/%.o: slophello/%.c
	$(call COMPILE,-S,)

$(O)/slopfetch/%.o: slopfetch/%.c
	$(call COMPILE,-S,)

$(O)/tests/stage6/%.o: tests/stage6/%.c
	$(call COMPILE,-S,)

$(O)/stage6-crash-writer/%.o: stage6-crash-writer/%.c
	$(call COMPILE,-S,)

$(O)/stage6-journal-record/%.o: stage6-journal-record/%.c
	$(call COMPILE,-S,-Isloplogd/include)

$(O)/slopinit/%.o: slopinit/%.c
	$(call COMPILE,-S,-Islopinit -Islopinit/include -Isloplogd/include)

$(O)/slopctl/%.o: slopctl/%.c
	$(call COMPILE,-S,-Islopinit/include)

$(O)/sloplogd/%.o: sloplogd/%.c
	$(call COMPILE,-S,-Isloplogd -Isloplogd/include)

$(O)/sloplog/%.o: sloplog/%.c
	$(call COMPILE,-S,-Isloplogd/include)

$(O)/tests/sloplogd/%.o: tests/sloplogd/%.c
	$(call COMPILE,-S,-DSLOPLOG_TEST -Isloplogd)

$(O)/tests/sloplogd/journal-test-impl.o: sloplogd/journal.c
	$(call COMPILE,-S,-DSLOPLOG_TEST -Isloplogd)

$(O)/tests-debug/sloplogd/%.o: tests/sloplogd/%.c
	$(call COMPILE,-S,-DSLOP_MALLOC_DEBUG=1 -DSLOPLOG_TEST -Isloplogd)

$(O)/tests-debug/sloplogd/journal-test-impl.o: sloplogd/journal.c
	$(call COMPILE,-S,-DSLOP_MALLOC_DEBUG=1 -DSLOPLOG_TEST -Isloplogd)

$(O)/tests/slopinit/%.o: tests/slopinit/%.c
	$(call COMPILE,-S,-Islopinit)

$(O)/tests/slopinit/logfwd-test-impl.o: slopinit/logfwd.c
	$(call COMPILE,-S,-DSLOPLOG_TEST -Isloplibc/src -Isloplogd/include)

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

$(SLOPB)/lib/libslopauth.a: $(SLOPB_AUTH_OBJS)
	@mkdir -p $(@D)
	@sloparc rcs $@ $(SLOPB_AUTH_OBJS)

# $(call PROGRAM,NAME): NAME linked from SLOPB_LINK_NAME, the GCC build's link inputs in
# its order, mapped to this build's, with --wrap=SYM for each SYM of SLOPB_WRAP_NAME (the
# symbols the GCC link wraps; slopsh-fault-test's and its UBSan build's, thread-fault's).
define PROGRAM
$(SLOPB)/bin/$(1): $(SLOPB_LINK_$(subst -,_,$(1)))
	@mkdir -p $$(@D)
	@slopld -static -Map=$$@.map $(addprefix --wrap=,$(SLOPB_WRAP_$(subst -,_,$(1)))) -o $$@ $(SLOPB_LINK_$(subst -,_,$(1)))
endef
$(foreach p,$(SLOPB_PROGRAMS),$(eval $(call PROGRAM,$(p))))

# 14k (D-150, README §16): the UBSan builds. Each rule has the -I/-D options of the GCC
# build's rule for the UBSan object of the same path, and compiles with the project's
# UBSAN_FLAGS directly after -S, the one place slopcc-build.py takes them. A .S file is
# preprocessed without them: they instrument C code only.
UB := $(O)/ubsan
UBS := -S $(SLOPB_UBSAN_FLAGS)

$(UB)/sloplibc/%.o: sloplibc/%.c
	$(call COMPILE,$(UBS),)

$(UB)/sloplibc/%.o: sloplibc/%.S
	$(call COMPILE,-E -P,)

$(UB)/sloplibc/src/malloc-debug.o: sloplibc/src/malloc.c
	$(call COMPILE,$(UBS),-DSLOP_MALLOC_DEBUG=1)

$(UB)/tests/sloplibc/%.o: tests/sloplibc/%.c
	$(call COMPILE,$(UBS),-Isloplibc/src)

$(UB)/tests-debug/sloplibc/%.o: tests/sloplibc/%.c
	$(call COMPILE,$(UBS),-DSLOP_MALLOC_DEBUG=1 -Isloplibc/src)

$(UB)/slopcrypto/%.o: slopcrypto/%.c
	$(call COMPILE,$(UBS),-Islopcrypto/include -Isloplibc/arch/x86_64)

$(UB)/tests/slopcrypto/%.o: tests/slopcrypto/%.c
	$(call COMPILE,$(UBS),-Islopcrypto/include)

$(UB)/tests/slopcrypto/rsa-test-entry.o: slopcrypto/src/rsa.c
	$(call COMPILE,$(UBS),-DSLOPCRYPTO_RSA_TEST_ENTRY -Islopcrypto/include -Isloplibc/arch/x86_64)

$(UB)/tests/sloplogd/%.o: tests/sloplogd/%.c
	$(call COMPILE,$(UBS),-DSLOPLOG_TEST -Isloplogd)

$(UB)/tests/sloplogd/journal-test-impl.o: sloplogd/journal.c
	$(call COMPILE,$(UBS),-DSLOPLOG_TEST -Isloplogd)

$(UB)/slopgfx/%.o: slopgfx/%.c
	$(call COMPILE,$(UBS),-Islopgfx)

$(UB)/tests/slopgfx/%.o: tests/slopgfx/%.c
	$(call COMPILE,$(UBS),-Islopgfx)

$(UB)/slopnet/%.o: slopnet/%.c
	$(call COMPILE,$(UBS),-Islopnet)

$(UB)/tests/slopnet/%.o: tests/slopnet/%.c
	$(call COMPILE,$(UBS),-Islopnet)

$(UB)/slopsh/%.o: slopsh/%.c
	$(call COMPILE,$(UBS),)

$(UB)/tests/slopsh/%.o: tests/slopsh/%.c
	$(call COMPILE,$(UBS),)

$(UB)/slopinit/%.o: slopinit/%.c
	$(call COMPILE,$(UBS),-Islopinit -Islopinit/include -Isloplogd/include)

$(UB)/slopctl/%.o: slopctl/%.c
	$(call COMPILE,$(UBS),-Islopinit/include)

$(UB)/sloplogd/%.o: sloplogd/%.c
	$(call COMPILE,$(UBS),-Isloplogd -Isloplogd/include)

$(UB)/slopbox/%.o: slopbox/%.c
	$(call COMPILE,$(UBS),-Islopbox)

$(UB)/slopauth/%.o: slopauth/%.c
	$(call COMPILE,$(UBS),-Islopauth/include -Islopcrypto/include -Isloplogd/include)

$(UB)/login/%.o: login/%.c
	$(call COMPILE,$(UBS),-Islopauth/include -Islopcrypto/include)

$(UB)/login-verify/%.o: login-verify/%.c
	$(call COMPILE,$(UBS),-Ilogin-verify -Islopauth/include -Islopcrypto/include)

$(UB)/passwd/%.o: passwd/%.c
	$(call COMPILE,$(UBS),-Islopauth/include -Islopcrypto/include)

$(UB)/slopuser/%.o: slopuser/%.c
	$(call COMPILE,$(UBS),-Islopauth/include -Islopcrypto/include)

$(UB)/slopuser-test/slopauth/%.o: slopauth/src/%.c
	$(call COMPILE,$(UBS),-DSLOPUSER_TEST=1 -Islopauth/include -Islopcrypto/include -Isloplogd/include)

$(UB)/slopuser-test/%.o: slopuser/%.c
	$(call COMPILE,$(UBS),-DSLOPUSER_TEST=1 -Islopauth/include -Islopcrypto/include)

$(UB)/passwd-test/slopauth/%.o: slopauth/src/%.c
	$(call COMPILE,$(UBS),-DSLOPPASSWD_TEST=1 -Islopauth/include -Islopcrypto/include -Isloplogd/include)

$(UB)/passwd-test/%.o: passwd/%.c
	$(call COMPILE,$(UBS),-DSLOPPASSWD_TEST=1 -Islopauth/include -Islopauth/src -Islopcrypto/include -Isloplibc/src)

$(SLOPB)/lib/libsloplibc-ubsan.a: $(SLOPB_LIBC_UBSAN_OBJS)
	@mkdir -p $(@D)
	@sloparc rcs $@ $(SLOPB_LIBC_UBSAN_OBJS)

$(SLOPB)/lib/libsloplibc-ubsan-debug.a: $(SLOPB_LIBC_UBSAN_DEBUG_OBJS)
	@mkdir -p $(@D)
	@sloparc rcs $@ $(SLOPB_LIBC_UBSAN_DEBUG_OBJS)

$(SLOPB)/lib/libslopcrypto-ubsan.a: $(SLOPB_CRYPTO_UBSAN_OBJS)
	@mkdir -p $(@D)
	@sloparc rcs $@ $(SLOPB_CRYPTO_UBSAN_OBJS)

$(SLOPB)/lib/libslopauth-ubsan.a: $(SLOPB_AUTH_UBSAN_OBJS)
	@mkdir -p $(@D)
	@sloparc rcs $@ $(SLOPB_AUTH_UBSAN_OBJS)
