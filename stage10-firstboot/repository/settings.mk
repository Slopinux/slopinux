# What sdk/component.mk has to know about stage10-firstboot.

# The version of the next release, only here: stage10-firstboot does not print one.
RELEASE_VERSION   := 0.1.1
RELEASE_PROGRAMS  := stage10-firstboot
RELEASE_DIRECTORY := libexec
RELEASE_SOURCES   := LICENSE $(wildcard stage10-firstboot/*.[ch])

# Without any account file it must give up and power off (PID 1).
$(eval $(call BOOT_INIT,stage10-firstboot,Setup failed. Powering off; retry on next boot.))
# Started by root in a running system it must do nothing.
$(eval $(call BOOT_TEST,stage10-firstboot-refused,tests/stage10-firstboot/boot.sl,stage10-firstboot))
