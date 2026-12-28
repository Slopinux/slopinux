# What sdk/component.mk has to know about slopinstall.

# The version of the next release, only here: slopinstall does not print one.
RELEASE_VERSION   := 0.1.0
RELEASE_PROGRAMS  := slopinstall
RELEASE_DIRECTORY := libexec
RELEASE_SOURCES   := LICENSE $(wildcard slopinstall/*.[ch])

# Without an image and a disk it must give up and power off (PID 1).
$(eval $(call BOOT_INIT,slopinstall,Installation aborted.))
# Started by root in a running system it must do nothing.
$(eval $(call BOOT_TEST,slopinstall-refused,tests/slopinstall/boot.sl,slopinstall))
