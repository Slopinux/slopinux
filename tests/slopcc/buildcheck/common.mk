# The good build of the slopcc build check's test (tests/slopcc/slopcc_build_check_test.py,
# Stage 8 #14i, D-145): a.c and b.c compiled by `slopcc -S` and assembled by slopas,
# s.S preprocessed by `slopcc -E -P` and assembled by slopas, a.o and s.o archived by
# sloparc, b.o linked against the archive by slopld. cases.mk includes it and gives
# each case its target `evil` and its hooks.
#
# Variables from the test: D (the build's directory), FOREIGN (GCC's object and assembly
# of a.c, made by the test outside the build), CASE. Hooks a case may set: SUB (a
# subdirectory of the objects), EXTRA_CPPFLAGS, AFTER_CC (a recipe line between slopcc
# and slopas for a.o), AFTER_AS (a recipe line after slopas for a.o), LINK_EXTRA (more
# link inputs).
BC          := tests/slopcc/buildcheck
BC_CPPFLAGS := -I$(BC) -DBC_VALUE=3 $(EXTRA_CPPFLAGS)
BC_OBJ      := $(D)/obj/$(SUB)

buildcheck: $(D)/bin/prog evil

$(BC_OBJ)a.o: $(BC)/a.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(@:.o=.cc.log) $(SLOPCC) -S $(BC_CPPFLAGS) -o $(@:.o=.s) $<
	$(AFTER_CC)
	@$(BUILD_STEP) $(@:.o=.as.log) $(SLOPAS) -o $@ $(@:.o=.s)
	$(AFTER_AS)

$(BC_OBJ)%.o: $(BC)/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(@:.o=.cc.log) $(SLOPCC) -S $(BC_CPPFLAGS) -o $(@:.o=.s) $<
	@$(BUILD_STEP) $(@:.o=.as.log) $(SLOPAS) -o $@ $(@:.o=.s)

$(BC_OBJ)%.o: $(BC)/%.S
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(@:.o=.cc.log) $(SLOPCC) -E -P $(BC_CPPFLAGS) -o $(@:.o=.s) $<
	@$(BUILD_STEP) $(@:.o=.as.log) $(SLOPAS) -o $@ $(@:.o=.s)

$(D)/lib/libbc.a: $(BC_OBJ)a.o $(BC_OBJ)s.o
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(D)/logs/archive.log $(SLOPARC) rcs $@ $(BC_OBJ)a.o $(BC_OBJ)s.o

$(D)/bin/prog: $(BC_OBJ)b.o $(D)/lib/libbc.a
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(D)/logs/link.log $(SLOPLD) -static -Map=$@.map -o $@ \
	    $(BC_OBJ)b.o $(LINK_EXTRA) $(D)/lib/libbc.a
