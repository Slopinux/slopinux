# What sdk/component.mk has to know about test-journal-record.

# The version of the next release, only here: test-journal-record does not print one.
RELEASE_VERSION   := 0.1.0
RELEASE_PROGRAMS  := test-journal-record
RELEASE_SOURCES   := LICENSE $(wildcard test-journal-record/*.[ch]) sloplogd/include/sloplogd.h
# Only for tests: never published in an official channel (D-265).
RELEASE_TEST_ONLY := yes

# Root runs it in a booted Slopinux, with sloplogd.
$(eval $(call BOOT_TEST,test-journal-record,tests/test-journal-record/boot.sl,test-journal-record))
