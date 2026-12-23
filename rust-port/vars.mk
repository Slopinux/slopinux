# Variables of rust-port. The top Makefile reads every vars.mk before any rules.mk.

RUST_SRC_ARCHIVE ?= $(BUILD)/rust-src-1.100.1.tar.xz
R5_DIR := $(BUILD)/rust-port
R6_DIR := $(BUILD)/rust-native-toolchain
R6_SRC_ARCHIVE ?= $(BUILD)/r6/rustc-1.100.1-src.tar.xz
R6_INIT := $(R6_DIR)/native-init
R6_PACKAGE := $(R6_DIR)/rust-1.100.1-x86_64.slpkg
R6_INITRAMFS := $(R6_DIR)/rust-native-initramfs.cpio
RUST_NATIVE_TIMEOUT ?= 600
