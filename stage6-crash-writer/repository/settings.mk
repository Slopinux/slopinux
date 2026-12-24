# What sdk/component.mk has to know about stage6-crash-writer.

# The version of the next release, only here: stage6-crash-writer does not print one.
RELEASE_VERSION   := 0.1.0
RELEASE_PROGRAMS  := stage6-crash-writer
RELEASE_SOURCES   := LICENSE $(wildcard stage6-crash-writer/*.[ch])
# Only for tests: never published in an official channel (D-265).
RELEASE_TEST_ONLY := yes

# Root runs it in a booted Slopinux, where the filesystem is in memory.
$(eval $(call BOOT_TEST,stage6-crash-writer,tests/stage6-crash-writer/boot.sl,stage6-crash-writer))
