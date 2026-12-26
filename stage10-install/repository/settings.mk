# What sdk/component.mk has to know about stage10-install.

# The version of the next release, only here: stage10-install does not print one.
RELEASE_VERSION   := 0.1.1
RELEASE_PROGRAMS  := stage10-install
RELEASE_DIRECTORY := libexec
RELEASE_SOURCES   := LICENSE $(wildcard stage10-install/*.[ch])

# Without an image and a disk it must give up and power off (PID 1).
$(eval $(call BOOT_INIT,stage10-install,Installation aborted.))
# Started by root in a running system it must do nothing.
$(eval $(call BOOT_TEST,stage10-install-refused,tests/stage10-install/boot.sl,stage10-install))
