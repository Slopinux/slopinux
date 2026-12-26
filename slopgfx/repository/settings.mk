# What sdk/component.mk has to know about slopgfx.

# The version of the next release, only here: slopgfx does not print one.
RELEASE_VERSION  := 0.1.1
RELEASE_PROGRAMS := slopgfx
RELEASE_SOURCES  := LICENSE $(wildcard slopgfx/*.[ch])
UBSAN_PROGRAMS   := slopgfx-ubsan slopgfx-test-ubsan

$(eval $(call BOOT_TEST,slopgfx,tests/slopgfx/boot.sl,slopgfx))
