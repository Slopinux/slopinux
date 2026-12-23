# What sdk/component.mk has to know about slopfetch.

# The program's own version: VERSION in slopfetch/main.c, which
# scripts/tests/slopfetch-test.py expects too.
RELEASE_VERSION   = $(lastword $(shell $(SLOPFETCH) --version))
RELEASE_PROGRAMS := slopfetch
RELEASE_SOURCES  := LICENSE $(wildcard slopfetch/*.[ch])

$(eval $(call BOOT_TEST,slopfetch,tests/slopfetch/boot.sl,slopfetch))
