# Rules of slopgfx, read by the top Makefile after every vars.mk.

.PHONY: slopgfx slopgfx-ubsan slopgfx-test slopgfx-test-run slopgfx-test-ubsan-run \
    vga-initramfs vga-login-initramfs vga-login-initramfs-test gfx-initramfs run-vga \
    run-vga-login run-gfx run-test-vga run-test-vga-shell run-test-gfx gfx-wayland-test \
    gfx-x11-test gpu-kernel-selection-force

ALL_TARGETS += $(SLOPGFX_AUDIT) $(SLOPGFX_TEST_AUDIT)
CHECK_TARGETS += slopgfx-test-run slopgfx-test-ubsan-run
QEMU_SUITES += run-test-vga run-test-vga-shell run-test-gfx

$(OBJ)/slopgfx/%.o: slopgfx/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopgfx-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopgfx -c -o $@ $<

$(OBJ)/slopgfx/greeter.o $(OBJ)/ubsan/slopgfx/greeter.o: CFLAGS += -Islopuser -Islopcrypto/include
$(OBJ)/slopgfx/pty.o $(OBJ)/ubsan/slopgfx/pty.o: CFLAGS += -Islopuser

$(SLOPGFX): $(SLOPGFX_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopgfx.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPGFX_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPGFX_AUDIT): $(SLOPGFX)
	@$(BUILD_STEP) $(LOGS)/audit-slopgfx.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPGFX).map $(SLOPGFX)
	@touch $@
	@echo "slopgfx: audited"

slopgfx: $(SLOPGFX_AUDIT)

slopgfx-ubsan: $(SLOPGFX_UBSAN_AUDIT)

$(SLOPGFX_TEST): $(SLOPGFX_TEST_OBJ) $(SLOPUSER_AUTH_OBJ) $(SLOPCRYPTO_LIB) $(OBJ)/slopgfx/draw.o \
                 $(OBJ)/slopgfx/font.o $(OBJ)/slopgfx/hold.o \
                 $(OBJ)/slopgfx/image.o $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopgfx-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPGFX_TEST_OBJ) $(SLOPUSER_AUTH_OBJ) $(SLOPCRYPTO_LIB) $(OBJ)/slopgfx/draw.o $(OBJ)/slopgfx/font.o \
	    $(OBJ)/slopgfx/hold.o $(OBJ)/slopgfx/image.o $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPGFX_TEST_AUDIT): $(SLOPGFX_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopgfx-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPGFX_TEST).map $(SLOPGFX_TEST)
	@touch $@
	@echo "slopgfx-test: audited"

slopgfx-test: $(SLOPGFX_TEST_AUDIT)

slopgfx-test-run: $(SLOPGFX_TEST_AUDIT)
	@$(SLOPGFX_TEST)
	@$(PYTHON) -B tests/slopgfx/files.py $(SLOPGFX_TEST)
	@$(PYTHON) scripts/tests/gfx-png.py $(SLOPGFX_TEST)
	@$(PYTHON) -B scripts/tests/gfx_lab/test.py $(SLOPGFX_TEST)

gfx-x11-test: $(SLOPGFX_TEST_AUDIT)
	@mkdir -p $(GFX_LAB)
	$(CC) -std=c17 -Wall -Wextra -Werror -x c scripts/tests/gfx_lab/xclient.c.in \
	    -lxcb -o $(GFX_LAB)/xclient
	$(PYTHON) -B scripts/tests/gfx_lab/test.py $(SLOPGFX_TEST) --x11 $(GFX_LAB)/xclient
GFX_LAB := $(BUILD)/gfx-lab
XDG_XML ?= /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml
gfx-wayland-test: $(SLOPGFX_TEST_AUDIT)
	@mkdir -p $(GFX_LAB)
	wayland-scanner client-header $(XDG_XML) $(GFX_LAB)/xdg.h
	wayland-scanner private-code $(XDG_XML) $(GFX_LAB)/xdg.c
	$(CC) -std=c17 -Wall -Wextra -Werror -Wno-unused-parameter -I$(GFX_LAB) \
	    -x c scripts/tests/gfx_lab/client.c.in $(GFX_LAB)/xdg.c \
	    -lwayland-client -o $(GFX_LAB)/client
	$(PYTHON) -B scripts/tests/gfx_lab/test.py $(SLOPGFX_TEST) $(GFX_LAB)/client

$(OBJ)/ubsan/tests/slopgfx/%.o: tests/slopgfx/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopgfx-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopgfx -c -o $@ $<

$(SLOPGFX_TEST_UBSAN): $(SLOPGFX_TEST_UBSAN_OBJS) $(OBJ)/ubsan/slopuser/auth.o \
                       $(SLOPCRYPTO_UBSAN_LIB) $(SLOPLIBC_UBSAN_START) \
                       $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopgfx-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

slopgfx-test-ubsan-run: $(SLOPGFX_TEST_UBSAN_AUDIT)
	@$(SLOPGFX_TEST_UBSAN)
	@$(PYTHON) -B tests/slopgfx/files.py $(SLOPGFX_TEST_UBSAN)
	@$(PYTHON) scripts/tests/gfx-png.py $(SLOPGFX_TEST_UBSAN)

$(OBJ)/ubsan/slopgfx/%.o: slopgfx/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopgfx-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopgfx -c -o $@ $<

$(SLOPGFX_UBSAN): $(SLOPGFX_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopgfx-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(OBJ)/tests/slopgfx/%.o: tests/slopgfx/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopgfx-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopgfx -c -o $@ $<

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
                  $(SLOPGFX_AUDIT) $(SLOPINIT_SELFTEST_AUDIT) \
                  $(SLOPINIT_SERVICE_AUDIT) $(GPU_KMODS)/load-order \
                  scripts/make-slopinit-initramfs.sh scripts/mkcpio.py \
                  $(wildcard $(GFX_CONFIG)/available/*.conf) \
                  $(wildcard $(GFX_CONFIG)/enabled/*.conf) \
                  $(shell find $(GFX_OVERLAY) $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-gfx.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=slopgfx SLOPINIT_OVERLAY="$(LOGIN_OVERLAY) $(GFX_OVERLAY)" \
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
	    TIMEOUT="$(call qemu_timeout,300)" $(PYTHON) scripts/tests/gfx-test.py \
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

# Header dependencies generated by -MMD.
-include $(SLOPGFX_OBJS:.o=.d) $(SLOPGFX_TEST_OBJ:.o=.d) $(SLOPGFX_UBSAN_OBJS:.o=.d) \
    $(SLOPGFX_TEST_UBSAN_OBJS:.o=.d)
