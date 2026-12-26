# What sdk/component.mk has to know about slopnet.

# The version of the next release, only here: slopnet does not print one.
RELEASE_VERSION  := 0.1.0
RELEASE_PROGRAMS := slopnet
RELEASE_SOURCES  := LICENSE $(wildcard slopnet/*.[ch])
UBSAN_PROGRAMS   := slopnet-parser-test

$(eval $(call BOOT_TEST,slopnet,tests/slopnet/boot.sl,slopnet))
