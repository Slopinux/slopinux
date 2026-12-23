# What sdk/component.mk has to know about slopbox.

# The version of the next release, only here: slopbox does not print one.
RELEASE_VERSION  := 0.1.0
RELEASE_PROGRAMS := slopbox
RELEASE_SOURCES  := LICENSE $(wildcard slopbox/*.[ch])
UBSAN_PROGRAMS   := slopbox-ubsan

$(eval $(call BOOT_TEST,slopbox,tests/slopbox/boot.sl,slopbox))

# The guard that keeps insmod's "refused without privilege" case off a privileged host.
.PHONY: hostcaps-test
CHECK_TARGETS += hostcaps-test
hostcaps-test:
	@$(PYTHON) scripts/tests/hostcaps-test.py
