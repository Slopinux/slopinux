# Slopinux build system. See docs/ARCHITECTURE.md §8.
#
# It works in two trees (D-287), and the file SOURCES tells them apart:
#   this repository    has no SOURCES. The images take the programs of the components' releases
#                      (releases/programs.lock), and nothing is compiled.
#   build/source       is written by `make source-tree`: this repository with the sources of the same
#                      releases beside it (releases/sources.lock). There everything is built from
#                      source. The targets in SOURCE_TARGETS (releases/vars.mk) run there by themselves,
#                      `check` and `run-tests` too, and any other one with `make -C build/source TARGET`.
#
# This file holds the whole-image rules and the tests of the build itself, which work in both. The
# tools, the flags and the rule for Rust programs are in scripts/toolchain.mk, which builds with the SDK
# share (D-238). Each directory keeps its variables in vars.mk and its rules in rules.mk. Make expands a
# rule's prerequisites when it reads the rule, so every vars.mk is read before the first rules.mk; the
# order within COMPONENTS matters only to variables defined with := from those of another one.

CURDIR := $(abspath .)

# Where the shared scripts are. Rules that a component takes along to its own repository use
# this name, because there they are in sdk/ (scripts/sdk.mk, D-249).
SCRIPTS    := scripts
BUILD_STEP := $(CURDIR)/scripts/build-step.sh
ELF_AUDIT  := scripts/elf-audit.py
SLOPLIBC_INCLUDE := sloplibc/include
# Only a component's own repository can link another sloplibc than its SDK's (sdk.mk).
SLOPLIBC_CANDIDATE :=
SLOPCRYPTO_INCLUDE := slopcrypto/include
INCLUDES   := -I$(SLOPLIBC_INCLUDE) -Isloplibc/arch/x86_64 -Islopinit -Isloplogd
# The kernel of the images and of every QEMU suite is the release that scripts/kernel.lock pins
# (D-283). KERNEL=FILE takes another one. toolchain.mk, which the SDK shares, has the build host's
# kernel as its default, so this comes first.
KERNEL ?= $(BUILD_ABS)/kernel/vmlinuz
include scripts/toolchain.mk

ROOTFS  := $(BUILD)/rootfs

# The default goal is all, whichever rule is read first.
.DEFAULT_GOAL := all

ifeq ($(wildcard SOURCES),)
COMPONENTS := releases login-images slopinit-selftest stage10
else
# The directories that come from the components' repositories, then those of this one.
SOURCE_COMPONENTS := sloplibc slopcrypto slopauth slopuser slopinit slopctl sloplogd sloplog slopbox \
                     slopgfx slopnet slopsh sloptls spam test-crash-writer test-journal-record slopsetup
COMPONENTS := sources $(SOURCE_COMPONENTS) slophello login-images slopinit-selftest slopcc-build rust-port
endif

# What the main targets run, `all`, `check` and `run-tests`. The directories of this repository add to:
#   ALL_TARGETS                   for all
#   IMAGE_CHECKS, IMAGE_SUITES    what tests images and tools, for the repository
#   SOURCE_CHECKS, SOURCE_SUITES  what needs sources, for the tree that has them. The suites of the
#                                 slopcc build are in SLOPCC_QEMU_SUITES
#   KERNEL_USERS                  what needs the pinned kernel and is in none of these lists
# The components add their own suites to CHECK_TARGETS and QEMU_SUITES, as in their repositories, where
# CI runs them. Here `make check-components` does.
ALL_TARGETS        :=
IMAGE_CHECKS       :=
IMAGE_SUITES       :=
SOURCE_CHECKS      :=
SOURCE_SUITES      :=
SLOPCC_QEMU_SUITES :=
CHECK_TARGETS      :=
QEMU_SUITES        :=
KERNEL_USERS       :=

# Where the locked releases, sources and the kernel are kept. A make that a test starts with a BUILD of
# its own uses the same directory, and so does the one in the tree with the sources.
export SLOPCC_DOWNLOADS ?= $(if $(wildcard SOURCES),$(abspath ..),$(BUILD))/downloads

# Stage 6 #1: proves that an ext4 root on a virtio disk survives a restart.
STAGE6_DISK_TEST := $(BIN)/stage6-disk-test
STAGE6_DISK_TEST_AUDIT := $(BUILD)/.audit-stage6-disk-test
STAGE6_DISK_IMAGE := $(BUILD)/stage6-disk.img
STAGE6_DISK_ROOTFS := $(BUILD)/rootfs-stage6-disk

# Stage 6 #9: the real ext4 root image (login, two users, per-user service, journal).
STAGE6_CONFIG := config/slop/services-stage6
STAGE6_OVERLAY := config/slop/stage6-overlay
# What every rule that builds this image reads beside the programs.
STAGE6_ROOT_SOURCES := scripts/stage10.py scripts/mkcpio.py scripts/make-disk-image.sh \
    scripts/image_report.py scripts/file_set.py scripts/elf-audit.py scripts/base_packages.py \
    scripts/release.py packages/base.toml \
    config/slop/sloplog.conf $(wildcard $(STAGE6_CONFIG)/*/*.conf) \
    $(shell find $(STAGE6_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
STAGE6_ROOT_IMAGE := $(BUILD)/stage6-root.img
STAGE6_ROOT_TREE := $(BUILD)/rootfs-stage6

# Network-enabled development image; the plain shell archive remains kernel-independent.
RUN_INITRAMFS       := $(BUILD)/run-initramfs.cpio
# The backend for `make run-vga`; empty keeps the serial-only boot.
QEMU_DISPLAY        ?= gtk
RUN_CONFIG          := config/slop/services-run
RUN_OVERLAY         := config/slop/run

# The images of the display workstream (D-123): the VGA text console, a login on both
# consoles, and slopgfx on QEMU's framebuffer.
VGA_INITRAMFS        := $(BUILD)/vga-initramfs.cpio
ROOTFS_VGA           := $(BUILD)/rootfs-vga
VGA_CONFIG           := config/slop/services-vga
VGA_LOGIN_INITRAMFS  := $(BUILD)/vga-login-initramfs.cpio
ROOTFS_VGA_LOGIN     := $(BUILD)/rootfs-vga-login
VGA_LOGIN_CONFIG     := config/slop/services-vga-login
# Display workstream: QEMU's bochs-drm framebuffer driver from the booting kernel.
GPU_KMODS            := $(BUILD)/kmods-gpu
GPU_MODULES          := bochs i8042 atkbd evdev psmouse
GFX_INITRAMFS        := $(BUILD)/gfx-initramfs.cpio
ROOTFS_GFX           := $(BUILD)/rootfs-gfx
GFX_CONFIG           := config/slop/services-gfx
GFX_OVERLAY          := config/slop/gfx

# slopsh's two scripts in every slopinit image, for slopinit's self-test, and the plain image
# with an interactive slopsh, which `make run` extends.
SLOPSH_SMOKE := $(addprefix $(if $(wildcard SOURCES),,build/source/)tests/slopsh/,smoke.sl posix.sl)
SLOPSH_INITRAMFS     := $(BUILD)/slopsh-initramfs.cpio
ROOTFS_SLOPSH        := $(BUILD)/rootfs-slopsh
SLOPSH_CONFIG        := config/slop/services-shell

include $(COMPONENTS:%=%/vars.mk)

.PHONY: all check mkcpio-test \
    initramfs-deps-test run-test-images-test checkout-path-test hostcaps-test decisions-check \
    decisions-check-test run run-slopsh slopsh-initramfs run-test-slopsh run-tests run-qemu-test \
    stage6-disk-image run-test-stage6-disk run-test-stage6-crash stage6-root-image \
    run-test-stage6-system run-test-userdb-recovery clean check-env \
    kernel-module-test kernel-pin-test rust-version-test run-network-test attribution-test stage6-journal-test \
    check-parts-test docs-only-test image-report-test run-test-stage6-packages component-ci-test \
    vga-initramfs vga-login-initramfs vga-login-initramfs-test gfx-initramfs run-vga \
    run-vga-login run-gfx run-test-vga run-test-vga-shell run-test-gfx \
    gpu-kernel-selection-force

ALL_TARGETS += $(STAGE6_DISK_TEST_AUDIT)
IMAGE_CHECKS += stage6-journal-test check-env rust-version-test kernel-module-test \
    kernel-pin-test all mkcpio-test initramfs-deps-test checkout-path-test \
    run-test-images-test hostcaps-test run-qemu-test run-network-test \
    vga-login-initramfs-test decisions-check \
    decisions-check-test attribution-test check-parts-test docs-only-test image-report-test \
    component-ci-test
IMAGE_SUITES += run-test-stage6-disk run-test-stage6-system run-test-stage6-packages \
    run-test-stage6-crash run-test-slopsh run-test-userdb-recovery \
    run-test-vga run-test-vga-shell run-test-gfx

include $(COMPONENTS:%=%/rules.mk)

# ---------------------------------------------------------------------------
# The pinned kernel (D-283)

# What uses the kernel, so that it is fetched before. run-test-images-test finds what is missing here,
# and that nothing of `make check` is here: its images get a stand-in, tests/kernelfixture.py.
KERNEL_USERS += $(IMAGE_SUITES) $(SOURCE_SUITES) $(SLOPCC_QEMU_SUITES) $(QEMU_SUITES) \
    run run-vga run-vga-login run-gfx \
    run-login run-login-ubsan run-login-survivor run-login-slopcc run-login-ubsan-slopcc \
    run-slophello run-test-rust-std run-test-rust-native \
    $(GPU_KMODS)/selected-kernel $(GPU_KMODS)/load-order \
    $(NET_KMODS)/selected-kernel $(NET_KMODS)/load-order \
    image iso live-iso image-locks locked-images run-test-locked-media run-test-medium

PINNED_KERNEL :=
ifeq ($(origin KERNEL),file)
PINNED_KERNEL := $(KERNEL)
# Where kernel-module.py finds the lists of its drivers, also in a make that a suite starts.
export MODULES_ROOT := $(BUILD_ABS)/kernel/lib/modules
KERNEL_LOCK := scripts/kernel.lock
# Always run: it compares the content, because a changed lock can have an old time. An unchanged
# kernel keeps its time, so nothing that depends on it is built again.
.PHONY: pinned-kernel-check
$(PINNED_KERNEL): pinned-kernel-check
	@$(PYTHON) -B scripts/kernel-pin.py "$(KERNEL_LOCK)" "$(SLOPCC_DOWNLOADS)" $(BUILD_ABS)/kernel
endif
$(KERNEL_USERS): $(PINNED_KERNEL)

# ---------------------------------------------------------------------------
# The main targets

all: $(ALL_TARGETS)

# Every suite may run beside the others (make -j4 check, D-189), except the last one, which needs a quiet
# machine.
check: $(if $(wildcard SOURCES),$(SOURCE_CHECKS) .WAIT $(SOURCE_CHECKS_LAST),$(IMAGE_CHECKS) .WAIT source-goals)
	@echo "check: PASS"

# Every QEMU suite. Fails if any suite fails. The suites are prerequisites, so `make -j4 run-tests`
# boots several guests at a time (D-189). The suites that need sources wait for the others, and
# those of the slopcc build for the other builds' (D-149).
ifeq ($(wildcard SOURCES),)
run-tests: $(IMAGE_SUITES) .WAIT source-goals
else
run-tests: $(SOURCE_SUITES) .WAIT $(SLOPCC_QEMU_SUITES)

# The components' own suites, all as root in CI: the CI of their repositories is no root, and there the
# parts that need it are skipped. After the first .WAIT are the suites that depend on timing and need a
# quiet machine: each test of the slopsh suites has a time limit for what it waits for, and the HTTP
# suites bound wall-clock times tightly (for example 1.4 to 2.0 s). What boots a guest runs only in the
# components' own CI, which has KVM too. Some targets that SPAM adds to CHECK_TARGETS are for that.
CHECK_WITH_KERNEL := run-test-spam-repo run-test-spam-publish spam-http-initramfs spam-https-initramfs
check-components: $(filter-out $(CHECK_WITH_KERNEL),$(CHECK_TARGETS)) \
    .WAIT slopsh-test slopsh-test-ubsan .WAIT spam-http-run .WAIT spam-https-run
	@echo "check-components: PASS"
endif

# ---------------------------------------------------------------------------
# Stage 6 #1: ext4 persistence probe (test binary and disk image)

stage6-disk-image: $(STAGE6_DISK_TEST_AUDIT) scripts/make-disk-image.sh
	@$(BUILD_STEP) $(LOGS)/stage6-disk-image.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-disk-image.sh $(STAGE6_DISK_TEST) $(STAGE6_DISK_IMAGE) \
	    $(STAGE6_DISK_ROOTFS)

# Stage 6 #9: real ext4 root image and two-boot system integration

stage6-root-image: $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                   $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                   $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(SLOPUSER_AUDIT) \
                   $(TEST_JOURNAL_RECORD_AUDIT) $(TEST_CRASH_WRITER_AUDIT) \
                   $(STAGE6_ROOT_SOURCES)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    $(PYTHON) scripts/stage10.py stage6 $(BIN) \
	    $(STAGE6_ROOT_IMAGE) $(STAGE6_ROOT_TREE)

# The report of the Stage 6 image is what the image holds, and notices changes (D-251).
image-report-test: stage6-root-image $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    $(PYTHON) scripts/tests/image-report-test.py

run-test-stage6-disk: stage6-disk-image
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" IMAGE="$(STAGE6_DISK_IMAGE)" \
	    TIMEOUT="$(TIMEOUT)" scripts/tests/disk-persistence-test.sh

run-test-stage6-system: stage6-root-image
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-system: KERNEL is not set (make run-test-stage6-system KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    TIMEOUT="$(call qemu_timeout,180)" $(PYTHON) scripts/tests/stage6-system-test.py

# slopuser installed, updated and rolled back with SPAM in that image: `passwd` stays the
# set-user-ID /bin/passwd (D-243). One boot; its deadline is that of run-test-stage6-system,
# times the ratio of the two suites' TCG times (docs/TESTING.md).
run-test-stage6-packages: stage6-root-image $(LOGIN_VERIFY_AUDIT) $(BUILD)/.audit-spam
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-packages: KERNEL is not set (make run-test-stage6-packages KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    LABEL="slopuser from a package on the Stage 6 image" \
	    TIMEOUT="$(call qemu_timeout,210)" $(PYTHON) scripts/tests/stage6-packages-boot-test.py

# The account databases on the real root (#61, #62): unsafe files refused by login and a
# user = unit, a damaged passwd reported as FILE:LINE and repaired from a slop.rescue
# boot (D-076, D-077). Five boots of a copy of the Stage 6 image; the deadline is per
# boot (D-081).
run-test-userdb-recovery: stage6-root-image
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-userdb-recovery: KERNEL is not set (make run-test-userdb-recovery KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    TIMEOUT="$(call qemu_timeout,210)" $(PYTHON) scripts/tests/userdb-recovery-test.py

# Kill the VM mid-write on the journaled root, three times, and boot again (D-080).
run-test-stage6-crash: stage6-root-image
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-crash: KERNEL is not set (make run-test-stage6-crash KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    TIMEOUT="$(call qemu_timeout,480)" $(PYTHON) scripts/tests/stage6-crash-test.py

# ---------------------------------------------------------------------------
# Interactive boot

# slopinit with the journal and an interactive slopsh on the console (make run-slopsh).
slopsh-initramfs: $(SLOPSH_INITRAMFS)

$(SLOPSH_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                     $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                     $(SLOPINIT_SELFTEST_AUDIT) \
                     $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                     $(SLOPINIT_IDENTITY) \
                     scripts/mkcpio.py $(wildcard $(SLOPSH_CONFIG)/available/*.conf) \
                     $(wildcard $(SLOPSH_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopsh.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPSH_CONFIG) $@ $(ROOTFS_SLOPSH)

# Drive the actual default boot over its serial console.
run-test-slopsh: $(RUN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-slopsh: KERNEL is not set (make run-test-slopsh KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(RUN_INITRAMFS)" TIMEOUT="$(call qemu_timeout,120)" \
	    $(PYTHON) scripts/tests/slopsh-console-test.py "$(MAKE_COMMAND)"

# Interactive development boot, with the selected kernel's virtio driver.
$(BUILD)/run-initramfs.cpio: $(SLOPSH_INITRAMFS) $(SLOPNET_AUDIT) $(NET_KMODS)/load-order \
                  $(wildcard $(RUN_CONFIG)/available/*.conf) \
                  $(wildcard $(RUN_CONFIG)/enabled/*.conf) \
                  $(shell find $(RUN_OVERLAY) -type f 2>/dev/null)
	@$(BUILD_STEP) $(LOGS)/initramfs-run.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=slopnet SLOPINIT_OVERLAY=$(RUN_OVERLAY) \
	    SLOPINIT_KMODS=$(NET_KMODS) \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(RUN_CONFIG) $@ $(BUILD)/rootfs-run

# Boot slopinit with an interactive slopsh on the console. Quit with `slopctl poweroff`
# (or Ctrl-A X); a shell that exits is restarted by slopinit.
run: $(RUN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(RUN_INITRAMFS)" \
	    QEMU_NET="-nic user,model=virtio-net-pci" \
	    QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= scripts/run-qemu.sh run

run-slopsh: run

# ---------------------------------------------------------------------------
# The images of the display workstream and their QEMU suites. They hold programs of several
# components, so their rules are not in slopgfx's rules.mk.

# Dual-console login image: the same accounts and login, with one getty on ttyS0
# and one on the VGA virtual terminal tty1 (explicit `tty` unit key).
vga-login-initramfs: $(VGA_LOGIN_INITRAMFS)

$(VGA_LOGIN_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                        $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                        $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                        $(SLOPSH_SMOKE) $(SLOPINIT_SELFTEST_AUDIT) \
                        $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                        scripts/mkcpio.py $(wildcard $(VGA_LOGIN_CONFIG)/available/*.conf) \
                        $(wildcard $(VGA_LOGIN_CONFIG)/enabled/*.conf) \
                        $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-vga-login.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(VGA_LOGIN_CONFIG) $@ $(ROOTFS_VGA_LOGIN)

vga-login-initramfs-test: $(VGA_LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/login-initramfs-test.py \
	    $(VGA_LOGIN_INITRAMFS) $(VGA_LOGIN_CONFIG) $(LOGIN_OVERLAY)

gpu-kernel-selection-force:

$(GPU_KMODS)/selected-kernel: gpu-kernel-selection-force scripts/kernel-module.py
	@$(PYTHON) scripts/kernel-module.py --select "$(KERNEL)" $(GPU_KMODS) $(GPU_MODULES)

$(GPU_KMODS)/load-order: scripts/kernel-module.py scripts/kernel-version.py \
                         $(GPU_KMODS)/selected-kernel $(wildcard $(KERNEL))
	@$(BUILD_STEP) $(LOGS)/kmods-gpu.log \
	    $(PYTHON) scripts/kernel-module.py "$(KERNEL)" $(GPU_KMODS) $(GPU_MODULES)

# Boot the VGA shell image with a QEMU window for the VGA text console. The extra
# console=tty0 registers the VGA terminal as the primary console; the shell unit
# itself is pinned to tty1, and the serial console keeps the kernel log. Builds on
# the kernel's vgacon; no module or graphics code is needed. QEMU_DISPLAY=none is
# accepted only for the headless test (run-test-vga-shell drives tty1 over QMP).
run-vga: $(VGA_INITRAMFS)
	@case "$(QEMU_DISPLAY)" in \
	    gtk|sdl|none) ;; \
	    *) echo "run-vga: set QEMU_DISPLAY=gtk or QEMU_DISPLAY=sdl" >&2; exit 2 ;; \
	esac
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(VGA_INITRAMFS)" \
	    QEMU_DISPLAY="$(QEMU_DISPLAY)" QEMU_QMP="$(QEMU_QMP)" APPEND_EXTRA="console=tty0" \
	    scripts/run-qemu.sh run

# VGA shell image: logger plus slopsh with an explicit tty1; no network or getty.
# The explicit tty means run-vga no longer depends on /dev/tty0's foreground VT.
vga-initramfs: $(VGA_INITRAMFS)

$(VGA_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                  $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                  $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                  $(SLOPSH_SMOKE) $(SLOPINIT_SELFTEST_AUDIT) \
                  $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                  scripts/mkcpio.py $(wildcard $(VGA_CONFIG)/available/*.conf) \
                  $(wildcard $(VGA_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-vga.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(VGA_CONFIG) $@ $(ROOTFS_VGA)

# Login on both consoles: ttyS0 keeps the serial prompt, tty1 is shown in the QEMU
# window. The kernel log goes to both because both console= devices are registered.
run-vga-login: $(VGA_LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(VGA_LOGIN_INITRAMFS)" \
	    QEMU_DISPLAY="$(QEMU_DISPLAY)" \
	    APPEND_EXTRA="console=tty0" scripts/run-qemu.sh run

# Framebuffer development image: bochs-drm from the booting kernel, a serial root
# shell and the slopgfx tool. No window is required; make run-gfx uses the normal
# display choice, and the framebuffer tests use -display none.
gfx-initramfs: $(GFX_INITRAMFS)

$(GFX_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                  $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                  $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(SLOPSH_SMOKE) \
                  $(SLOPGFX_AUDIT) $(LOGIN_VERIFY_AUDIT) $(SLOPINIT_SELFTEST_AUDIT) \
                  $(SLOPINIT_SERVICE_AUDIT) $(GPU_KMODS)/load-order \
                  scripts/make-slopinit-initramfs.sh scripts/mkcpio.py \
                  $(wildcard $(GFX_CONFIG)/available/*.conf) \
                  $(wildcard $(GFX_CONFIG)/enabled/*.conf) \
                  $(shell find $(GFX_OVERLAY) $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-gfx.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS="slopgfx login-verify" SLOPINIT_OVERLAY="$(LOGIN_OVERLAY) $(GFX_OVERLAY)" \
	    SLOPINIT_KMODS=$(GPU_KMODS) \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(GFX_CONFIG) $@ $(ROOTFS_GFX)

run-gfx: $(GFX_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(GFX_INITRAMFS)" \
	    QEMU_DISPLAY="$(QEMU_DISPLAY)" QEMU_PS2_ONLY=1 scripts/run-qemu.sh run

# Dual-console acceptance: serial login, the VGA login prompt in /dev/vcs1, a real
# login and command on tty1 through QMP send-key, a screenshot, and a clean poweroff.
run-test-vga: $(VGA_LOGIN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-vga: KERNEL is not set (make run-test-vga KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(VGA_LOGIN_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,240)" $(PYTHON) scripts/tests/vga-console-test.py \
	    "$(MAKE_COMMAND)"

# Framebuffer acceptance: bochs-drm, /dev/fb0, slopgfx info/clear and a QMP screenshot.
run-test-gfx: $(GFX_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-gfx: KERNEL is not set (make run-test-gfx KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(GFX_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,360)" $(PYTHON) scripts/tests/gfx-test.py \
	    "$(MAKE_COMMAND)"

# The make run-vga image: commands typed on tty1 through QMP answer on the serial
# port, and the shell restarts on tty1 even after the foreground VT changed (D-124).
run-test-vga-shell: $(VGA_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-vga-shell: KERNEL is not set (make run-test-vga-shell KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(VGA_INITRAMFS)" RUN_TARGET=run-vga \
	    TIMEOUT="$(call qemu_timeout,180)" $(PYTHON) scripts/tests/vga-console-test.py \
	    "$(MAKE_COMMAND)"

# ---------------------------------------------------------------------------
# Tests of the build system and of shared tools

run-qemu-test:
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" KERNEL_DEFAULT="$(KERNEL)" \
	    scripts/tests/run-qemu-test.sh

# Check kernel-specific network packaging without booting synthetic fixtures.
kernel-module-test: $(SLOPSH_INITRAMFS) $(SLOPNET_AUDIT)
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" $(PYTHON) scripts/tests/kernel-module-test.py

# The pinned kernel, with a curl that has no network (D-283).
kernel-pin-test:
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" $(PYTHON) -B scripts/tests/kernel-pin-test.py

# Check the supported Rust versions using scratch compiler executables.
rust-version-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/rust-version-test.py

# Check the default runner network options without booting a guest.
run-network-test:
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" $(PYTHON) scripts/tests/run-network-test.py

mkcpio-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/mkcpio-test.py

# Every $(BIN) initramfs must depend on each binary make-slopinit-initramfs.sh packs
# (a dry run against an empty build directory; the gfx image once missed getty).
initramfs-deps-test:
	@$(PYTHON) scripts/tests/initramfs-deps-test.py "$(MAKE_COMMAND)"

# Every run-* rule's INITRAMFS/IMAGE is made by one of its prerequisites (Stage 8 #14j).
run-test-images-test:
	@$(PYTHON) scripts/tests/run-test-images-test.py "$(MAKE_COMMAND)"

# make refuses a checkout whose path the shell would split or expand, before it deletes anything.
checkout-path-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/checkout-path-test.py "$(MAKE_COMMAND)"

# The guard that keeps "refused without privilege" cases off a privileged host (#84).
hostcaps-test:
	@$(PYTHON) scripts/tests/hostcaps-test.py

# Decision records: unique numbers and an index that matches the headings (D-122).
decisions-check:
	@$(PYTHON) scripts/check-decisions.py docs

attribution-test:
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/attribution-test.py

docs-only-test:
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/docs-only-test.py

# The workflows of components in their own repositories, against this repository's CI.
component-ci-test:
	@$(PYTHON) -B scripts/tests/component-ci-test.py

check-parts-test:
	@$(PYTHON) -B scripts/tests/check-parts-test.py "$(MAKE_COMMAND)"

decisions-check-test:
	@$(PYTHON) scripts/tests/decisions-check-test.py

stage6-journal-test:
	@$(PYTHON) -B scripts/tests/stage6-journal-test.py

check-env:
	@CC="$(CC)" PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" CLIPPY="$(CLIPPY)" LD="$(LD)" \
	    RUST_VERSION="$(RUST_VERSION)" RUST_TARGET="$(RUST_TARGET)" scripts/check-env.sh

# Some tests leave directories that rm may not empty (#513). The - is for those of another user,
# into which find may not go: rm then still deletes the rest. BUILD is an absolute path here without
# a slash at its end, which would make find and rm follow a symbolic link. realpath gives that path
# only if there is no link in it, and no mode behind one changes.
clean:
	-$(if $(filter $(BUILD),$(realpath $(BUILD))),find $(BUILD) -type d \
	    ! -perm -u=rwx -exec chmod u+rwx {} \;)
	rm -rf $(BUILD)
	find scripts -type d -name __pycache__ -prune -exec rm -rf {} +
