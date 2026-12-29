# The programs of the images in this repository (D-287), and which targets run in the tree with the
# sources instead. The top Makefile reads every vars.mk before any rules.mk.

# From the releases that this lock names. Each is in build/bin, and its stamp has the name
# that it has where the program is built, so that the rules of the images are the same in both trees.
PROGRAMS_LOCK := releases/programs.lock
RELEASED := getty login login-verify passwd slopbox slopctl slopdisk slopgfx slopinit slopinstall sloplog \
            sloplogd slopnet slopsetup slopsh slopuser spam test-crash-writer test-journal-record
BASE_PACKAGES_AUDITS      := $(RELEASED:%=$(BUILD)/.audit-%)
SLOPINIT_AUDIT            := $(BUILD)/.audit-slopinit
SLOPCTL_AUDIT             := $(BUILD)/.audit-slopctl
SLOPLOGD_AUDIT            := $(BUILD)/.audit-sloplogd
SLOPLOG_AUDIT             := $(BUILD)/.audit-sloplog
SLOPBOX_AUDIT             := $(BUILD)/.audit-slopbox
SLOPSH_AUDIT              := $(BUILD)/.audit-slopsh
GETTY_AUDIT               := $(BUILD)/.audit-getty
LOGIN_AUDIT               := $(BUILD)/.audit-login
LOGIN_VERIFY_AUDIT        := $(BUILD)/.audit-login-verify
PASSWD_AUDIT              := $(BUILD)/.audit-passwd
SLOPUSER_AUDIT            := $(BUILD)/.audit-slopuser
SLOPNET_AUDIT             := $(BUILD)/.audit-slopnet
SLOPGFX_AUDIT             := $(BUILD)/.audit-slopgfx
SLOPSETUP_AUDIT           := $(BUILD)/.audit-slopsetup
TEST_JOURNAL_RECORD_AUDIT := $(BUILD)/.audit-test-journal-record
TEST_CRASH_WRITER_AUDIT   := $(BUILD)/.audit-test-crash-writer

# This repository's own test programs. They need sloplibc, so they are built in the other tree.
TEST_PROGRAMS   := login-tty-survivor passwd-lock-probe slophello slopinit-selftest slopinit-test-service \
                   stage6-disk-test
SLOPHELLO_AUDIT := $(BUILD)/.audit-slophello

# The tree with the sources. It does not depend on BUILD: a make that a test starts with a BUILD of its
# own uses the same one.
SOURCE := $(CURDIR)/build/source
# What runs there. All that is asked for is one make there, because two at a time would write the same
# files.
SOURCE_TARGETS := check run-tests check-components %-slopcc slopcc-% slopsh-% recipe-compiler-test \
    run-test-slopcc-package run-test-libc-slopcc-debug \
    %-ubsan %-ubsan-initramfs ubsan-% sdk sdk-% run-test-sdk run-recipe-test release-test released-inputs-test repro-check \
    analyze analyze-test clippy clippy-% elf-audit-test toolchain-check journal-chain-test repository-test% \
    console-image-test initramfs-test initramfs run-test run-slophello slophello-% \
    rust-std-guest rust-native-% rust-linker-test run-test-rust-%
SOURCE_GOALS := $(filter-out slopsh-initramfs,$(filter $(SOURCE_TARGETS),$(MAKECMDGOALS)))

# The network drivers for the image of `make run`.
NET_MODULES := virtio_pci virtio_net
NET_KMODS   := $(BUILD)/kmods-net
