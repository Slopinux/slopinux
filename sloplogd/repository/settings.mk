# What sdk/component.mk has to know about sloplogd.

# The version of the next release, only here: sloplogd does not print one. 0.1.0 is the package that
# Slopinux/slopinux makes.
RELEASE_VERSION  := 0.1.1
RELEASE_PROGRAMS := sloplogd
RELEASE_SOURCES  := LICENSE $(wildcard sloplogd/*.[ch]) sloplogd/include/sloplogd.h
UBSAN_PROGRAMS   := sloplogd-ubsan ratelimit-test-ubsan journal-fuzz-ubsan
# The tests include headers of sloplogd/, which the SDK's static analysis does not know.
analyze: CFLAGS += -Isloplogd

$(eval $(call BOOT_TEST,sloplogd,tests/sloplogd/boot.sl,sloplogd))
