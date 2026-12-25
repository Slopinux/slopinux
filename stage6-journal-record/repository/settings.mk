# What sdk/component.mk has to know about stage6-journal-record.

# The version of the next release, only here: stage6-journal-record does not print one.
RELEASE_VERSION   := 0.1.0
RELEASE_PROGRAMS  := stage6-journal-record
RELEASE_SOURCES   := LICENSE $(wildcard stage6-journal-record/*.[ch]) sloplogd/include/sloplogd.h
# Only for tests: never published in an official channel (D-265).
RELEASE_TEST_ONLY := yes

# Root runs it in a booted Slopinux, with sloplogd.
$(eval $(call BOOT_TEST,stage6-journal-record,tests/stage6-journal-record/boot.sl,stage6-journal-record))
