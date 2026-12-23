# The good build of the slopcc build check's test (tests/slopcc-build/slopcc_build_check_test.py,
# Stage 8 #14i, D-145): a.c and b.c compiled by `slopcc -S` and assembled by slopas,
# s.S preprocessed by `slopcc -E -P` and assembled by slopas, a.o and s.o archived by
# sloparc, b.o linked against the archive by slopld, written in the fixed forms of
# scripts/slopcc-build.py as scripts/slopcc-libc.mk is. cases.mk includes it and gives
# each case its target `evil` and its hooks.
#
# The sources are kept as NAME.c.in and s.S.in, never NAME.c (`make analyze` and
# `slopcc-diff` take every *.c in the tree as a project source, docs/slopcc/README.md
# §6). The test runs this build in a tree of its own below build/ (copies of
# scripts/slopcc-build.py, scripts/slopcc-record.sh, these makefiles, and the sources
# under their .c and .S names); paths here are relative to that tree.
#
# Variables from the test: D (the build's directory), FOREIGN (GCC's object and assembly
# of a.c, made by the test outside the build), TOOLS (the directory of the test's copies
# of slopcc's tools), CASE. Hooks a case may set: SUB (a
# subdirectory of the objects), BC_OPT (the -S form's optimisation option), EXTRA_CPPFLAGS, AFTER_CC (a recipe line between slopcc
# and slopas for a.o), AFTER_AS (a recipe line after slopas for a.o), LINK_EXTRA (more
# link inputs).
BC          := tests/slopcc-build/buildcheck
BC_CPPFLAGS := -I$(BC) -DBC_VALUE=3 $(EXTRA_CPPFLAGS)
BC_OBJ      := $(D)/obj/$(SUB)

buildcheck: $(D)/bin/prog evil

$(BC_OBJ)a.o: $(BC)/a.c
	@mkdir -p $(@D)
	@slopcc -S $(BC_OPT) $(BC_CPPFLAGS) -o $(@:.o=.s) $<
	$(AFTER_CC)
	@slopas -o $@ $(@:.o=.s)
	$(AFTER_AS)

$(BC_OBJ)%.o: $(BC)/%.c
	@mkdir -p $(@D)
	@slopcc -S $(BC_OPT) $(BC_CPPFLAGS) -o $(@:.o=.s) $<
	@slopas -o $@ $(@:.o=.s)

$(BC_OBJ)%.o: $(BC)/%.S
	@mkdir -p $(@D)
	@slopcc -E -P $(BC_CPPFLAGS) -o $(@:.o=.s) $<
	@slopas -o $@ $(@:.o=.s)

$(D)/lib/libbc.a: $(BC_OBJ)a.o $(BC_OBJ)s.o
	@mkdir -p $(@D)
	@sloparc rcs $@ $(BC_OBJ)a.o $(BC_OBJ)s.o

$(D)/bin/prog: $(BC_OBJ)b.o $(D)/lib/libbc.a
	@mkdir -p $(@D)
	@slopld -static -Map=$@.map -o $@ $(BC_OBJ)b.o $(LINK_EXTRA) $(D)/lib/libbc.a
