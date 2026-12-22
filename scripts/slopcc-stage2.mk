# The stage-2 slopcc and slopas (Stage 8 #14l, D-151, docs/slopcc/README.md §18): the
# compiler and the assembler compiled by slopcc with SLOPB_OPT (-O0 or -O1), assembled
# by slopas and linked by slopld against a libsloplibc.a (and start.o) built the same
# way, for the measured gain of -O1 (make slopcc-opt-gain). Since 14m (D-152, README
# §19) also slopld and sloparc (and since slopcc-001 cc), so that the tree holds the whole toolchain, and the same
# file makes stage 3 from stage 2's tools (the Makefile's SLOPCC3 rule): which tools
# run is chosen only by slopcc-build.py's --tool options. Only scripts/slopcc-build.py
# runs this file, as it runs scripts/slopcc-libc.mk (D-145): an empty environment whose
# PATH holds mkdir and the four tools, every command recorded, checked against the
# fixed forms and replayed; so every recipe line is a tool by its bare name with plain
# arguments.
#
# Variables from the main Makefile: SLOPB (the build's directory), SLOPB_OPT (-O0 or
# -O1), SLOPB_CPPFLAGS (the GCC build's -I, -D and -U options), SLOPB_LIBC_OBJS (the
# objects of libsloplibc.a), SLOPB_SLOPCC_OBJS, SLOPB_SLOPAS_OBJS, SLOPB_SLOPLD_OBJS,
# SLOPB_SLOPARC_OBJS and SLOPB_CC_OBJS (the objects of each tool, in the GCC build's link order), all under
# SLOPB/obj.
O     := $(SLOPB)/obj
START := $(O)/sloplibc/arch/x86_64/start.o
LIB   := $(SLOPB)/lib/libsloplibc.a

all: $(SLOPB)/bin/slopcc $(SLOPB)/bin/slopas $(SLOPB)/bin/slopld $(SLOPB)/bin/sloparc \
     $(SLOPB)/bin/cc

# $(call COMPILE,MODE): MODE is -S with the optimisation option for C, -E -P for a .S
# file (preprocessed only).
define COMPILE
@mkdir -p $(@D)
@slopcc $(1) $(SLOPB_CPPFLAGS) -o $(@:.o=.s) $<
@slopas -o $@ $(@:.o=.s)
endef

$(O)/sloplibc/%.o: sloplibc/%.c
	$(call COMPILE,-S $(SLOPB_OPT))

$(O)/sloplibc/%.o: sloplibc/%.S
	$(call COMPILE,-E -P)

$(O)/slopcc/%.o: slopcc/%.c
	$(call COMPILE,-S $(SLOPB_OPT))

$(LIB): $(SLOPB_LIBC_OBJS)
	@mkdir -p $(@D)
	@sloparc rcs $@ $(SLOPB_LIBC_OBJS)

$(SLOPB)/bin/slopcc: $(SLOPB_SLOPCC_OBJS) $(START) $(LIB)
	@mkdir -p $(@D)
	@slopld -static -Map=$@.map -o $@ $(SLOPB_SLOPCC_OBJS) $(START) $(LIB)

$(SLOPB)/bin/slopas: $(SLOPB_SLOPAS_OBJS) $(START) $(LIB)
	@mkdir -p $(@D)
	@slopld -static -Map=$@.map -o $@ $(SLOPB_SLOPAS_OBJS) $(START) $(LIB)

$(SLOPB)/bin/slopld: $(SLOPB_SLOPLD_OBJS) $(START) $(LIB)
	@mkdir -p $(@D)
	@slopld -static -Map=$@.map -o $@ $(SLOPB_SLOPLD_OBJS) $(START) $(LIB)

$(SLOPB)/bin/sloparc: $(SLOPB_SLOPARC_OBJS) $(START) $(LIB)
	@mkdir -p $(@D)
	@slopld -static -Map=$@.map -o $@ $(SLOPB_SLOPARC_OBJS) $(START) $(LIB)

$(SLOPB)/bin/cc: $(SLOPB_CC_OBJS) $(START) $(LIB)
	@mkdir -p $(@D)
	@slopld -static -Map=$@.map -o $@ $(SLOPB_CC_OBJS) $(START) $(LIB)
