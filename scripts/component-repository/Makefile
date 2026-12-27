# Builds, tests and prepares releases of @COMPONENT@ with the Slopinux SDK that sdk.lock pins.
#
#   make             build and audit the programs in build/bin
#   make check       and run the host tests, the static analysis and a second build
#   make run-tests   boot it in Slopinux in QEMU (KERNEL=... for another kernel)
#   make release     write the unsigned release to build/release and try it with throwaway
#                    keys, also as an update from version 0.0.0; VERSION=X.Y.Z must be the
#                    version that settings.mk names, which is the default. A library's
#                    release is its source archive, which must give the same library, and a
#                    package if settings.mk sets RELEASE_PACKAGE
#   make clean       remove build/, sdk/ and the directories in GENERATED; needed before another
#                    release or SDK
#
# The targets are in sdk/component.mk, and what only @COMPONENT@ needs is in settings.mk.

COMPONENT := @COMPONENT@
# Copies that settings.mk makes beside build/ and sdk/. Git ignores them.
GENERATED :=@GENERATED@
# What @COMPONENT@ needs from other repositories. A missing pin is refused, even if what it names
# is still here: a new clone could not build.
PINS :=@PINS@

.PHONY: all clean
all:

# NAME.lock is one line, the SHA-256 and the URL of an archive that holds the directory NAME/:
# sdk.lock for the SDK, any other for the source of a library. Spaces or tabs are between the two,
# and nothing else is in the file: scripts/released_inputs.py in Slopinux/slopinux accepts exactly
# the same. That is checked first, also if what the file names is here already. make fetches what is
# not there and then starts again. tar -m: the times in the archive are 0.
ONE_LINE = [ "$$(grep -ac '' $(1))" = 1 ] && \
    LC_ALL=C grep -aExq '[0-9a-f]{64}[[:blank:]]+https://[!-~]+' $(1)
GET = curl --fail --silent --show-error --location --proto '=https' --output "$$file.part" "$$url"; \
    echo "$$sum  $$file.part" | sha256sum --check --strict --quiet; mv "$$file.part" "$$file"
define FETCH
	@set -eu; \
	if [ -e $(@D) ]; then echo "$(@D)/ is older than $<: $(1)" >&2; exit 1; fi; \
	read -r sum url <$< || [ -n "$$url" ]; file="build/$${url##*/}"; mkdir -p build; \
	if [ ! -e "$$file" ]; then $(GET); fi; \
	echo "$$sum  $$file" | sha256sum --check --strict --quiet; \
	tar -xzmf "$$file"
endef

# NAME.header is such a line for one file: the header that the program NAME has for others, at the
# tag of a release of it (D-272). make fetches it to NAME/include/NAME.h before it builds anything.
PROTOCOLS := $(basename $(filter %.header,$(PINS)))
HEADERS   := $(foreach name,$(PROTOCOLS),$(name)/include/$(name).h)
$(HEADERS):
	@set -eu; read -r sum url <$(basename $(@F)).header || [ -n "$$url" ]; \
	file=build/$(@F); mkdir -p build; \
	$(GET); mkdir -p $(@D); mv "$$file" $@

sdk/component.mk: sdk.lock | $(HEADERS)
	$(call FETCH,run make clean)
	@cp sdk.lock sdk/.unpacked
%/vars.mk %/library.mk: %.lock
	$(call FETCH,delete it and run make again)
	@$(call CONTENTS,$*) >$*/.unpacked

# An unpacked library must stay what its lock pins, without a changed or a new file. sdk/ has its
# own list of its files, so there only the lock is compared.
CONTENTS = { cat $(1).lock; \
    find $(1) ! -type d ! -path $(1)/.unpacked -exec sha256sum {} + | LC_ALL=C sort; }
UNPACKED = $(patsubst %/,%,$(wildcard $(patsubst %.lock,%/,$(filter-out sdk.lock,$(wildcard *.lock)))))

ifneq ($(MAKECMDGOALS),clean)
$(foreach pin,$(PINS),$(if $(wildcard $(pin)),,$(error $(pin) is missing)))
$(foreach pin,$(filter-out $(PINS),$(wildcard *.header)),\
    $(error $(pin) is not in PINS in the Makefile))
$(foreach pin,$(sort $(PINS) $(wildcard *.lock)),$(if $(shell $(call ONE_LINE,$(pin)) && echo yes),,\
    $(error $(pin) is not one line with a SHA-256 and an https address)))
$(foreach name,$(UNPACKED),$(if \
    $(shell $(call CONTENTS,$(name)) | cmp -s - $(name)/.unpacked && echo same),,\
    $(error $(name)/ is not what $(name).lock pins: delete it and run make again)))
$(foreach name,$(PROTOCOLS),$(if $(wildcard $(name)/.),$(if \
    $(shell read -r sum url <$(name).header; \
        [ "$$(find $(name) ! -type d -exec sha256sum {} +)" = "$$sum  $(name)/include/$(name).h" ] \
        && echo same),,\
    $(error $(name)/ is not what $(name).header pins: delete it and run make again))))
$(if $(wildcard sdk/.),$(if $(shell cmp -s sdk.lock sdk/.unpacked && echo same),,\
    $(error sdk/ is not what sdk.lock pins: run make clean)))
include sdk/component.mk
# make compares only times, and a header that somebody put here may be older than the objects. So
# if the pins are not those of the last build in $(BUILD), the headers get a new time. A header that
# is not here yet is fetched after this, or not if that fails: then the next make has to do it again.
ifneq ($(and $(OBJ),$(PROTOCOLS)),)
$(if $(shell pins="$$(cat $(PROTOCOLS:%=%.header))"; \
    if [ "$$pins" != "$$(cat $(BUILD)/headers 2>&1)" ]; then \
        for header in $(HEADERS); do [ -e $$header ] || pins=unknown; done; \
        { [ ! -e $(OBJ) ] || touch -c $(HEADERS); } && mkdir -p $(BUILD) && \
        echo "$$pins" >$(BUILD)/headers; \
    fi && echo done),,$(error cannot write $(BUILD)/headers or give $(HEADERS) a new time))
endif
endif

# Some tests leave directories that rm may not empty. The - is for those of another user, into
# which find may not go: rm then still deletes the rest.
clean:
	-[ ! -d build ] || find build -type d ! -perm -u=rwx -exec chmod u+rwx {} \;
	rm -rf build sdk $(GENERATED)
