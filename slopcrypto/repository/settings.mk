# What sdk/component.mk has to know about slopcrypto. sdk/ has a slopcrypto too, an older one, but
# nothing here uses it: sdk/sdk.mk sees slopcrypto/library.mk (D-263 in Slopinux/slopinux).

# The version of the next release, only here. A release is the source of the library: a program
# pins the archive by its SHA-256. libslopcrypto-ubsan.a is only for test programs, and an rlib
# works only with the rustc that made it.
RELEASE_VERSION := 0.1.0
RELEASE_LIBRARY := libslopcrypto.a libslopcrypto-ubsan.a libslopcrypto.rlib
RELEASE_SOURCES := LICENSE slopcrypto/vars.mk slopcrypto/library.mk \
                   $(shell find slopcrypto/include slopcrypto/src slopcrypto/rust \
                       -name '*.[ch]' -o -name '*.rs')
# The package is for C programs built on Slopinux (D-261).
RELEASE_PACKAGE := lib/libslopcrypto.a=build/lib/libslopcrypto.a \
                   include/slopcrypto.h=slopcrypto/include/slopcrypto.h
UBSAN_PROGRAMS  := slopcrypto-test-ubsan

# `make` builds the whole library, not only what the audited programs link.
ALL_TARGETS += $(RELEASE_LIBRARY:%=$(LIBDIR)/%)

# The vectors and the Rust declarations as programs of the system.
$(eval $(call BOOT_TEST,slopcrypto,tests/slopcrypto/boot.sl,slopcrypto-test slopcrypto-rust-test))
