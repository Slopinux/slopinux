# What sdk/component.mk has to know about slopuser.

# The library that the programs share is in slopauth/. component.mk knows only the directory slopuser/.
include slopauth/vars.mk slopauth/rules.mk
BUILD_FILES += slopauth/vars.mk slopauth/rules.mk

# The version of the next release, only here: no program prints one. 0.1.0 is the package that
# Slopinux/slopinux makes.
RELEASE_VERSION  := 0.1.1
RELEASE_PROGRAMS := getty login login-verify passwd slopuser
# passwd is no command of the package: an image has a copy that is set-user-ID root (D-243).
RELEASE_LIBEXEC  := passwd
RELEASE_SOURCES  := LICENSE $(wildcard slopuser/*.[ch]) slopauth/include/slopauth.h \
                    $(wildcard slopauth/src/*.[ch]) sloplogd/include/sloplogd.h
UBSAN_PROGRAMS   := slopuser-ubsan slopuser-test-ubsan login-ubsan login-verify-ubsan \
                    passwd-ubsan passwd-test-ubsan

# As root, and with passwd set-user-ID root: what the host suites may not do. The script makes and
# checks many password hashes, each of 600000 rounds, which is slow without KVM.
$(eval $(call BOOT_TEST,slopuser,tests/slopuser/boot.sl,$(RELEASE_PROGRAMS)))
boot-test-slopuser: TIMEOUT := $(call qemu_timeout,300)
