# What sdk/component.mk has to know about slopbox.

# The version of the next release, only here: slopbox does not print one.
RELEASE_VERSION  := 0.1.0
RELEASE_PROGRAMS := slopbox
RELEASE_SOURCES  := LICENSE $(wildcard slopbox/*.[ch])
UBSAN_PROGRAMS   := slopbox-ubsan

$(eval $(call BOOT_TEST,slopbox,tests/slopbox/boot.sl,slopbox))
