# What sdk/component.mk has to know about test-crash-writer.

# The version of the next release, only here: test-crash-writer does not print one.
RELEASE_VERSION   := 0.1.0
RELEASE_PROGRAMS  := test-crash-writer
RELEASE_SOURCES   := LICENSE $(wildcard test-crash-writer/*.[ch])
# Only for tests: never published in an official channel (D-265).
RELEASE_TEST_ONLY := yes

# Root runs it in a booted Slopinux, where the filesystem is in memory.
$(eval $(call BOOT_TEST,test-crash-writer,tests/test-crash-writer/boot.sl,test-crash-writer))
