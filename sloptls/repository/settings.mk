# What sdk/component.mk has to know about sloptls.

# The version of the next release, only here. A release is the source of the library, because
# an rlib works only with the rustc that made it: a program pins the archive by its SHA-256.
RELEASE_VERSION := 0.1.0
RELEASE_LIBRARY := libsloptls.rlib
RELEASE_SOURCES := LICENSE sloptls/vars.mk sloptls/library.mk \
                   $(wildcard sloptls/src/*.rs sloptls/src/*/*.rs sloptls/testing/*.rs)
UBSAN_PROGRAMS  := sloptls-test-ubsan sloptls-trace-ubsan

# The checks of the library as a program of the system.
$(eval $(call BOOT_TEST,sloptls,tests/sloptls/boot.sl,sloptls-test))
