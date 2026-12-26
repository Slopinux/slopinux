# What sdk/component.mk has to know about slopctl.

# The version of the next release, only here: slopctl does not print one. 0.1.0 is the package that
# Slopinux/slopinux makes.
RELEASE_VERSION  := 0.1.1
RELEASE_PROGRAMS := slopctl
RELEASE_SOURCES  := LICENSE $(wildcard slopctl/*.[ch]) slopinit/include/slopinit.h
UBSAN_PROGRAMS   := slopctl-ubsan slopctl-at-path-ubsan

# The SDK's test image has slopinit as PID 1.
$(eval $(call BOOT_TEST,slopctl,tests/slopctl/boot.sl,slopctl))
