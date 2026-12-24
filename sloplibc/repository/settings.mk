# What sdk/component.mk has to know about sloplibc. sdk/ has a sloplibc too, an older one, but
# nothing here uses it: sdk/sdk.mk sees sloplibc/library.mk (D-260 in Slopinux/slopinux).

# The version of the next release, only here. A release is the source of the library: a program
# pins the archive by its SHA-256. libsloplibc-ubsan.a is only for test programs, and an rlib
# works only with the rustc that made it.
RELEASE_VERSION := 0.1.0
RELEASE_LIBRARY := start.o libsloplibc.a libsloplibc-ubsan.a libsloplibc.rlib
RELEASE_SOURCES := LICENSE sloplibc/vars.mk sloplibc/library.mk sloplibc/objects.mk \
                   $(shell find sloplibc/arch sloplibc/include sloplibc/src sloplibc/rust \
                       -type f -name '*.[chS]' -o -type f -name '*.rs')
# The package is for C programs built on Slopinux: the same files at the same paths as in slopcc's
# package, which has them until slopcc depends on this one (D-261).
RELEASE_PACKAGE := lib/start.o=build/lib/start.o lib/libsloplibc.a=build/lib/libsloplibc.a \
                   $(foreach header,$(shell find sloplibc/include -name '*.h' | LC_ALL=C sort),\
                       $(header:sloplibc/%=%)=$(header))
UBSAN_PROGRAMS  := libc-test-ubsan malloc-debug-ubsan malloc-test-ubsan

# `make` builds the whole library, not only what the audited programs link.
ALL_TARGETS += $(RELEASE_LIBRARY:%=$(LIBDIR)/%)
