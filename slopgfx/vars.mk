# Variables of slopgfx. The top Makefile reads every vars.mk before any rules.mk.

# Display workstream (D-123): framebuffer tooling.
SLOPGFX_APPS := $(OBJ)/slopgfx/app.o $(OBJ)/slopgfx/counter.o $(OBJ)/slopgfx/palette.o \
                $(OBJ)/slopgfx/surface.o $(OBJ)/slopgfx/demo.o $(OBJ)/slopgfx/terminal.o \
                $(OBJ)/slopgfx/keys.o $(OBJ)/slopgfx/pty.o $(OBJ)/slopgfx/panel.o \
                $(OBJ)/slopgfx/terminal-font.o $(OBJ)/slopgfx/viewer.o \
                $(OBJ)/slopgfx/png.o $(OBJ)/slopgfx/inflate.o $(OBJ)/slopgfx/widgets.o \
                $(OBJ)/slopgfx/fields.o $(OBJ)/slopgfx/files.o $(OBJ)/slopgfx/pad.o
SLOPGFX_OBJS := $(OBJ)/slopgfx/main.o $(OBJ)/slopgfx/draw.o $(OBJ)/slopgfx/fb.o \
                $(OBJ)/slopgfx/greeter.o $(OBJ)/slopgfx/login.o $(OBJ)/slopgfx/wipe.o \
                $(OBJ)/slopgfx/bench.o $(OBJ)/slopgfx/kms.o \
                $(OBJ)/slopgfx/automation.o $(OBJ)/slopgfx/slopui.o \
                $(OBJ)/slopgfx/channel.o $(OBJ)/slopgfx/peer.o $(OBJ)/slopgfx/client.o $(SLOPGFX_APPS) \
                $(OBJ)/slopgfx/scene.o $(OBJ)/slopgfx/desktop.o $(OBJ)/slopgfx/seat.o \
                $(OBJ)/slopgfx/font.o $(OBJ)/slopgfx/hold.o $(OBJ)/slopgfx/image.o \
                $(OBJ)/slopgfx/bmp.o
SLOPGFX       := $(BIN)/slopgfx
SLOPGFX_AUDIT := $(BUILD)/.audit-slopgfx
SLOPGFX_TEST  := $(BIN)/slopgfx-test
SLOPGFX_TEST_APPS := $(filter-out $(OBJ)/slopgfx/files.o,$(SLOPGFX_APPS)) $(OBJ)/tests/slopgfx/files-test.o
SLOPGFX_TEST_OBJ := $(OBJ)/tests/slopgfx/gfx-test.o $(OBJ)/tests/slopgfx/lifecycle.o \
                    $(OBJ)/slopgfx/automation.o $(OBJ)/slopgfx/slopui.o $(OBJ)/slopgfx/kms.o \
                    $(OBJ)/slopgfx/scene.o $(OBJ)/slopgfx/desktop.o \
                     $(OBJ)/slopgfx/channel.o $(OBJ)/slopgfx/peer.o $(OBJ)/slopgfx/bmp.o \
                    $(OBJ)/slopgfx/login.o $(OBJ)/slopgfx/wipe.o $(SLOPGFX_TEST_APPS)
SLOPGFX_TEST_AUDIT := $(BUILD)/.audit-slopgfx-test
SLOPGFX_TEST_UBSAN_OBJS := $(OBJ)/ubsan/tests/slopgfx/gfx-test.o \
                           $(OBJ)/ubsan/slopgfx/automation.o $(OBJ)/ubsan/slopgfx/slopui.o $(OBJ)/ubsan/slopgfx/kms.o \
                           $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPGFX_TEST_APPS)) \
                           $(OBJ)/ubsan/tests/slopgfx/lifecycle.o \
                           $(OBJ)/ubsan/slopgfx/scene.o \
                           $(OBJ)/ubsan/slopgfx/desktop.o \
                           $(OBJ)/ubsan/slopgfx/channel.o $(OBJ)/ubsan/slopgfx/peer.o \
                           $(OBJ)/ubsan/slopgfx/draw.o \
                           $(OBJ)/ubsan/slopgfx/font.o \
                           $(OBJ)/ubsan/slopgfx/hold.o \
                           $(OBJ)/ubsan/slopgfx/image.o $(OBJ)/ubsan/slopgfx/bmp.o \
                           $(OBJ)/ubsan/slopgfx/login.o $(OBJ)/ubsan/slopgfx/wipe.o
SLOPGFX_TEST_UBSAN := $(BIN)/slopgfx-test-ubsan
SLOPGFX_TEST_UBSAN_AUDIT := $(BUILD)/.audit-slopgfx-test-ubsan
SLOPGFX_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPGFX_OBJS))
SLOPGFX_UBSAN := $(BIN)/slopgfx-ubsan
SLOPGFX_UBSAN_AUDIT := $(BUILD)/.audit-slopgfx-ubsan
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
