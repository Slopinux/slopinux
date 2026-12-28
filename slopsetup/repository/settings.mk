# What sdk/component.mk has to know about slopsetup.

# The version of the next release, only here: slopsetup does not print one.
RELEASE_VERSION   := 0.1.0
RELEASE_PROGRAMS  := slopsetup
RELEASE_DIRECTORY := libexec
RELEASE_SOURCES   := LICENSE $(wildcard slopsetup/*.[ch])

# Without any account file it must give up and power off (PID 1).
$(eval $(call BOOT_INIT,slopsetup,Setup failed. Powering off; retry on next boot.))
# Started by root in a running system it must do nothing.
$(eval $(call BOOT_TEST,slopsetup-refused,tests/slopsetup/boot.sl,slopsetup))
