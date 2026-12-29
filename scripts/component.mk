# The Makefile of a component in its own repository, except for the rule that fetches the SDK
# (D-249). That Makefile sets COMPONENT and includes this file, which reads sdk.mk, the
# component's vars.mk and rules.mk as in the Slopinux repository, and between them settings.mk.
# The rules add to ALL_TARGETS, CHECK_TARGETS and QEMU_SUITES here too. settings.mk sets:
#
#   RELEASE_VERSION   the version, MAJOR.MINOR.PATCH
#   RELEASE_PROGRAMS  the programs of build/bin that the package has
#   RELEASE_DIRECTORY where it has them: bin, the default, or libexec for a program that is no
#                     command (D-264). Only settings.mk counts: neither the environment nor the
#                     command line can change it, because the recipe has the place too
#   RELEASE_LIBEXEC   with the directory bin, those of the RELEASE_PROGRAMS that the package has in
#                     libexec anyway, such as passwd (D-243). It is checked like RELEASE_DIRECTORY
#   RELEASE_SCRIPTS   those of the RELEASE_PROGRAMS that are slopsh scripts. They have no linker map to
#                     check, and if all are scripts, the component needs no C or Rust source
#   RELEASE_SOURCES   the files that the recipe builds them from; none for a program that
#                     cannot be built on Slopinux: the package then has no recipe
#   RELEASE_TEST_ONLY yes for a package that no official channel may have, because its program is
#                     only for tests (D-265). Nothing else but empty is accepted, and only settings.mk
#                     counts. recipe/package.toml.in must have the line that release.py wants
#   UBSAN_PROGRAMS    the UBSan builds in build/bin, if any: at least all that are named *-ubsan
#
# or, for a library, instead of RELEASE_PROGRAMS (D-254):
#
#   RELEASE_LIBRARY   its file or files in build/lib. A release is one archive of the
#                     RELEASE_SOURCES, from which a user builds the library with the
#                     component's vars.mk and library.mk
#   RELEASE_PACKAGE   what the library's SPAM package has, each as PLACE=FILE, such as
#                     lib/start.o=build/lib/start.o. The release then also has the package, as
#                     recipe/ describes it, and is tried (D-261). Leave it out for a library that
#                     is of no use as a compiled file, such as an rlib.
#   RELEASE_RECIPE    instead of RELEASE_PACKAGE, the places alone, such as lib/start.o, if the recipe
#                     makes the files (D-280). They are then built here by recipe/build.sh.in itself,
#                     with the release of slopcc that slopcc.release pins, one line as in a NAME.lock.
#                     So a user who builds the recipe gets the files of the package. Before that they
#                     are in $(RECIPE_TREE), for tests that link the library of the package.
#
# or neither, if its release is of another kind: then settings.mk has the target `release`,
# which writes build/release and tries it (D-255).
#
# It adds the boot tests and what else the component needs only there.
#
# A component that links a library with its own repository has a NAME.lock, which pins the
# source of the library NAME as sdk.lock pins the SDK (D-254). The Makefile unpacks it to NAME/,
# and the library's variables and rule are read before the component's rules. With a sloplibc.lock
# the component links that sloplibc and nothing of the SDK's (D-260); so with a slopcrypto.lock.

.PHONY: all check run-tests release analyze clippy repro-check ubsan-check \
    sdk-parts-check

ALL_TARGETS    :=
CHECK_TARGETS  :=
QEMU_SUITES    :=
UBSAN_PROGRAMS :=
LIBRARIES      := $(filter-out sdk,$(basename $(wildcard *.lock)))
include sdk/sdk.mk
# A release takes its files from build/. With another BUILD the audit would read one program and the
# package would get another, maybe an older one.
ifneq ($(filter release,$(MAKECMDGOALS)),)
ifneq ($(abspath $(BUILD)),$(CURDIR)/build)
$(error make release works only with $(CURDIR)/build, not with BUILD=$(BUILD))
endif
endif
# $(1): sloplibc or slopcrypto, $(2): its library.mk, if that is here beside the SDK.
# Without its lock an unpacked sloplibc/ would still replace the SDK's, but nothing would build it.
# An object depends only on the headers that it was compiled with. So build/ may not have been made
# with the other one of the SDK's sloplibc and sloplibc/. Nor in another directory: the lists of
# headers have the full path of each object, so after a move nothing would be compiled again for
# another sloplibc/.
define LIBRARY_ORIGIN
ifneq ($(2),)
ifeq ($(filter $(1),$(COMPONENT) $(LIBRARIES)),)
$$(error $(1)/ is here without $(1).lock: delete it and build/)
endif
endif
$(1)_ORIGIN := $(CURDIR)/$(if $(filter $(1),$(COMPONENT) $(LIBRARIES)),$(1),$(SDK))
$(1)_BUILT  := $$(shell mkdir -p $(BUILD); cd $(BUILD); [ -e $(1)-origin ] || \
                   echo $$($(1)_ORIGIN) >$(1)-origin; cat $(1)-origin)
ifneq ($$($(1)_BUILT),$$($(1)_ORIGIN))
$$(error $(BUILD) was built with the $(1) of $$($(1)_BUILT), not of $$($(1)_ORIGIN): \
    delete everything in it but an archive that a lock needs)
endif
endef
$(eval $(call LIBRARY_ORIGIN,sloplibc,$(SLOPLIBC_CANDIDATE)))
$(eval $(call LIBRARY_ORIGIN,slopcrypto,$(SLOPCRYPTO_CANDIDATE)))
include $(LIBRARIES:%=%/vars.mk) $(COMPONENT)/vars.mk
include $(LIBRARIES:%=%/library.mk)
# Every file the build rules are read from, as the top Makefile there has it.
BUILD_FILES := Makefile settings.mk $(SDK)/SHA256SUMS $(COMPONENT)/vars.mk $(COMPONENT)/rules.mk \
               $(LIBRARIES:%=%/vars.mk) $(LIBRARIES:%=%/library.mk)
RELEASE_DIRECTORY := bin
RELEASE_LIBEXEC   :=
RELEASE_SCRIPTS   :=
RELEASE_TEST_ONLY :=
RECIPE_TREE := $(BUILD)/package/tree
include settings.mk
ifneq ($(origin RELEASE_DIRECTORY) $(RELEASE_DIRECTORY),file bin)
ifneq ($(origin RELEASE_DIRECTORY) $(RELEASE_DIRECTORY),file libexec)
$(error RELEASE_DIRECTORY must be bin or libexec and set in settings.mk only, not \
    "$(RELEASE_DIRECTORY)" from $(origin RELEASE_DIRECTORY))
endif
endif
ifneq ($(origin RELEASE_LIBEXEC),file)
$(error RELEASE_LIBEXEC must be set in settings.mk only, not from $(origin RELEASE_LIBEXEC))
endif
ifneq ($(filter-out $(if $(filter bin,$(RELEASE_DIRECTORY)),$(RELEASE_PROGRAMS)),$(RELEASE_LIBEXEC)),)
$(error RELEASE_LIBEXEC must name some of the RELEASE_PROGRAMS, with RELEASE_DIRECTORY bin, not \
    "$(RELEASE_LIBEXEC)")
endif
ifneq ($(origin RELEASE_TEST_ONLY):$(RELEASE_TEST_ONLY),file:)
ifneq ($(origin RELEASE_TEST_ONLY):$(RELEASE_TEST_ONLY),file:yes)
$(error RELEASE_TEST_ONLY must be yes or empty and set in settings.mk only, not \
    "$(RELEASE_TEST_ONLY)" from $(origin RELEASE_TEST_ONLY))
endif
endif
include $(COMPONENT)/rules.mk

ifdef RELEASE_RECIPE
ifdef RELEASE_PACKAGE
$(error settings.mk sets RELEASE_PACKAGE and RELEASE_RECIPE, but the files come from one of them)
endif
RELEASE_PACKAGE := $(foreach place,$(RELEASE_RECIPE),$(place)=build/package/tree/$(place))
SLOPCC_PACKAGES := $(BUILD)/slopcc-packages

# Every make compares the unpacked packages with the lock, but writes them, and so makes what
# depends on them again, only when the lock has changed.
.PHONY: slopcc-pin
$(SLOPCC_PACKAGES)/SHA256SUMS: slopcc-pin slopcc.release
	@$(PYTHON) -B $(SDK)/slopcc-pin.py slopcc.release "$(SLOPCC_DOWNLOADS)" $(SLOPCC_PACKAGES)

# All that the package is made from, by content: when a source is removed, no file is newer than the
# package, but this list changes.
RECIPE_INPUTS = $(SLOPCC_PACKAGES)/SHA256SUMS $(SDK)/SHA256SUMS $(wildcard $(LIBRARIES:%=%.lock)) \
                settings.mk recipe/build.sh.in recipe/package.toml.in $(sort $(RELEASE_SOURCES))
.PHONY: recipe-inputs
$(BUILD)/package.inputs: recipe-inputs $(RECIPE_INPUTS)
	@{ echo "$(RELEASE_VERSION) $(RELEASE_RECIPE)" && sha256sum $(RECIPE_INPUTS); } >$@.new
	@if cmp -s $@.new $@; then rm $@.new; else mv $@.new $@; fi

$(BUILD)/package/.built: $(BUILD)/package.inputs
	@$(PYTHON) -B $(SDK)/run-recipe.py $(COMPONENT) $(RELEASE_VERSION) $(BUILD)/package \
	    --sources $(sort $(RELEASE_SOURCES)) --packages $(SLOPCC_PACKAGES) \
	    --sloplibc $(SLOPLIBC_INCLUDE) --files $(RELEASE_RECIPE)
	@touch $@
$(RELEASE_RECIPE:%=$(RECIPE_TREE)/%): $(BUILD)/package/.built ;
endif

all: $(ALL_TARGETS)

# ubsan-check comes last, when build/bin has every program.
check: all $(CHECK_TARGETS) analyze sdk-parts-check repro-check .WAIT ubsan-check

run-tests: $(QEMU_SUITES)
$(QEMU_SUITES): $(PINNED_KERNEL)
# slopnet and spam choose the drivers for their images by the kernel (kernel-module.py --select).
ifdef NET_KMODS
$(NET_KMODS)/selected-kernel: $(PINNED_KERNEL)
endif

# GCC's static analyzer for every C source and Clippy for every Rust program.
clippy: $(CLIPPY_TARGETS)

COMPILED = $(RELEASE_LIBRARY) $(filter-out $(RELEASE_SCRIPTS),$(RELEASE_PROGRAMS))
analyze: clippy
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" CLIPPY_ROOTS="$(CLIPPY_ROOTS)" \
	    ONLY_SCRIPTS="$(if $(strip $(COMPILED)),,$(RELEASE_SCRIPTS))" \
	    $(SDK)/analyze.sh

# A second build in another directory gives the same programs.
REPRO_FILES := $(RELEASE_LIBRARY:%=lib/%) $(RELEASE_PROGRAMS:%=bin/%) $(UBSAN_PROGRAMS:%=bin/%) \
               $(RELEASE_RECIPE:%=package/tree/%)
repro-check: $(REPRO_FILES:%=$(BUILD)/%)
	@rm -rf $(BUILD)/test/repro
	@$(MAKE) --no-print-directory BUILD=$(BUILD)/test/repro \
	    $(REPRO_FILES:%=$(BUILD)/test/repro/%)
	@for file in $(REPRO_FILES); do \
	    cmp $(BUILD)/$$file $(BUILD)/test/repro/$$file || exit 1; \
	done
	@echo "repro-check: PASS ($(notdir $(REPRO_FILES)))"

ubsan-check: $(UBSAN_PROGRAMS:%=$(BUILD)/.audit-%)
	@for file in $(BIN)/*-ubsan; do \
	    case " $(UBSAN_PROGRAMS) " in *" $${file##*/} "*) continue ;; esac; \
	    [ ! -e "$$file" ] || \
	        { echo "ubsan-check: $${file##*/} is not in UBSAN_PROGRAMS" >&2; exit 1; }; \
	done
	$(if $(UBSAN_PROGRAMS),@$(SDK)/ubsan-check.sh $(BUILD)/test/ubsan-check \
	    $(UBSAN_PROGRAMS:%=$(BIN)/%))
	@echo "ubsan-check: PASS ($(UBSAN_PROGRAMS))"

# No released program may use the SDK's test/ or source/ (D-248), or the same test parts of a
# library that takes the place of the SDK's own (D-260). Its linker map names all but source/, and
# that is in the dependency files, which are beside its objects or come from rustc.
sdk-parts-check: $(RELEASE_PROGRAMS:%=$(BUILD)/.audit-%)
	@for program in $(RELEASE_SCRIPTS); do \
	    case " $(RELEASE_PROGRAMS) " in *" $$program "*) ;; \
	        *) echo "sdk-parts-check: $$program is not in RELEASE_PROGRAMS" >&2; exit 1 ;; \
	    esac; \
	    if ! printf '%s\n' '#!/bin/slopsh' | cmp -s -n 14 - $(BIN)/$$program; then \
	        echo "sdk-parts-check: $$program is not a slopsh script" >&2; exit 1; \
	    fi; \
	done
	@for program in $(filter-out $(RELEASE_SCRIPTS),$(RELEASE_PROGRAMS)); do \
	    map=$(BIN)/$$program.map; \
	    if cat $$map $$(sed -n 's/^LOAD \(.*\)\.o$$/\1.d/p' $$map) \
	            $(RUST_DEPS)/$$program.d 2>/dev/null | \
	            sed 's|$(CURDIR)/||g' | \
	            grep -E 'sdk/(test|source)/|^LOAD .*(lib/[^/]*-ubsan\.a|obj/(ubsan|tests)/)' >&2; then \
	        echo "sdk-parts-check: $$program uses a part that no released program may use" >&2; \
	        exit 1; \
	    fi; \
	done

# RELEASE_VERSION may ask the program, so it is expanded only when that is built.
VERSION ?= $(RELEASE_VERSION)
define CHECK_VERSION
	@if [ "$(VERSION)" != "$(RELEASE_VERSION)" ]; then \
	    echo "release: VERSION is $(VERSION), but this is version $(RELEASE_VERSION)" >&2; exit 1; \
	fi
endef

ifdef RELEASE_LIBRARY
# The archive alone, with the SDK and the libraries of the lock files, must give the same library.
TRIAL := $(BUILD)/test/release
release: $(RELEASE_LIBRARY:%=$(LIBDIR)/%)
	@$(PYTHON) $(SDK)/release.py remove build/previous build/release
	$(CHECK_VERSION)
	@$(PYTHON) $(SDK)/release.py $(RELEASE_KIND) $(VERSION) build/release \
	    --sources $(sort $(RELEASE_SOURCES)) $(RELEASE_PLACES)
	@rm -rf $(TRIAL)
	@mkdir -p $(TRIAL)
	@cp -R $(SDK) $(LIBRARIES) $(TRIAL)/
	@tar -xzmf build/release/$(COMPONENT)-$(VERSION).tar.gz -C $(TRIAL)
	@printf 'include %s\n' sdk/sdk.mk $(foreach part,vars library,\
	    $(patsubst %,%/$(part).mk,$(LIBRARIES) $(COMPONENT))) >$(TRIAL)/Makefile
	@$(MAKE) --no-print-directory -C $(TRIAL) BUILD=$(TRIAL)/build \
	    $(RELEASE_LIBRARY:%=$(TRIAL)/build/lib/%)
	@for file in $(RELEASE_LIBRARY); do \
	    cmp $(LIBDIR)/$$file $(TRIAL)/build/lib/$$file || exit 1; \
	done
	@echo "release: the archive gives the same $(RELEASE_LIBRARY)"
	$(RELEASE_TRY)

ifdef RELEASE_PACKAGE
release: $(patsubst build/%,$(BUILD)/%,$(filter build/%,$(subst =, ,$(RELEASE_PACKAGE))))
RELEASE_KIND   := prepare recipe
RELEASE_PLACES  = --library $(COMPONENT) --files $(RELEASE_PACKAGE)
define RELEASE_TRY
	@$(PYTHON) $(SDK)/release.py $(RELEASE_KIND) 0.0.0 build/previous \
	    --sources $(sort $(RELEASE_SOURCES)) $(RELEASE_PLACES)
	@$(PYTHON) $(SDK)/release.py try build/release $(SDK)/bin/spam --previous build/previous
endef
else
RELEASE_KIND   := source $(COMPONENT)
endif
else
ifdef RELEASE_PROGRAMS
RELEASE_FILES = $(if $(RELEASE_TEST_ONLY),--test-only) \
                $(if $(RELEASE_SOURCES),--sources $(sort $(RELEASE_SOURCES))) \
                --programs $(foreach program,$(RELEASE_PROGRAMS),\
                    $(if $(filter $(program),$(RELEASE_LIBEXEC)),libexec,$(RELEASE_DIRECTORY))/$(strip \
                    $(program))=build/bin/$(program))
release: $(RELEASE_PROGRAMS:%=$(BUILD)/.audit-%) sdk-parts-check
	@$(PYTHON) $(SDK)/release.py remove build/previous build/release
	$(CHECK_VERSION)
	@$(PYTHON) $(SDK)/release.py prepare recipe 0.0.0 build/previous $(RELEASE_FILES)
	@$(PYTHON) $(SDK)/release.py prepare recipe $(VERSION) build/release $(RELEASE_FILES)
	@$(PYTHON) $(SDK)/release.py try build/release $(SDK)/bin/spam --previous build/previous
endif
endif
