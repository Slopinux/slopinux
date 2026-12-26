# What sdk/component.mk has to know about sloplog.

# The version of the next release, only here: sloplog does not print one. 0.1.0 is the package that
# Slopinux/slopinux makes.
RELEASE_VERSION  := 0.1.1
RELEASE_PROGRAMS := sloplog
RELEASE_SOURCES  := LICENSE $(wildcard sloplog/*.[ch]) sloplogd/include/sloplogd.h

# The SDK's test image has sloplogd as a service.
$(eval $(call BOOT_TEST,sloplog,tests/sloplog/boot.sl,sloplog))
