# Slopinux build system. See docs/ARCHITECTURE.md §8.
#
# Stage 1 builds sloplibc, slophello, the initramfs and the QEMU runners.

CURDIR := $(abspath .)

ifeq ($(origin CC),default)
CC := gcc
endif
AR      ?= ar
PYTHON  ?= python3
RUSTC   ?= rustc
CLIPPY  ?= clippy-driver
LD      ?= ld
BUILD_STEP := $(CURDIR)/scripts/build-step.sh

# The build tree must stay inside the repository's build/ directory. This rejects an
# empty BUILD (which would turn paths like $(BUILD)/bin into /bin) and anything outside.
BUILD   ?= $(CURDIR)/build
BUILD_ABS := $(abspath $(BUILD))
ifeq ($(filter $(CURDIR)/build $(CURDIR)/build/%,$(BUILD_ABS)),)
$(error BUILD must be $(CURDIR)/build or a subdirectory, got '$(BUILD)')
endif
BUILD   := $(BUILD_ABS)
OBJ     := $(BUILD)/obj
BIN     := $(BUILD)/bin
LIBDIR  := $(BUILD)/lib
LOGS    := $(BUILD)/logs
REPORTS := $(BUILD)/reports
ROOTFS  := $(BUILD)/rootfs

# Fixed timestamp for initramfs members (ARCHITECTURE.md §8).
SOURCE_DATE_EPOCH ?= 0

# Keep Python from writing __pycache__ into the source tree.
export PYTHONDONTWRITEBYTECODE := 1

# Production flags, ARCHITECTURE.md §4. Verified against this host in DECISIONS.md D-009.
CFLAGS  := -std=c17 -O2 -ffreestanding -fno-builtin -nostdinc \
           -Isloplibc/include -Isloplibc/arch/x86_64 -Islopinit -Isloplog \
           -fno-stack-protector -fno-pie -fno-asynchronous-unwind-tables \
           -U_FORTIFY_SOURCE -Wall -Wextra -Werror -MMD -MP \
           -ffile-prefix-map=$(CURDIR)=.
LDFLAGS := -static -no-pie -nostdlib -nostartfiles -nodefaultlibs

# Undefined-behaviour checks that trap (ud2) instead of calling a sanitizer runtime
# (Stage 2 criterion 5a, D-017). Used only for test binaries, never for runtime images.
UBSAN_FLAGS := -fsanitize=undefined,float-cast-overflow -fsanitize-trap=all

# Base Rust (D-065). make calls rustc directly: no Cargo, no crates. The target is the
# toolchain's ordinary x86_64 Linux target used freestanding: every crate is
# #![no_std], only the prebuilt core, alloc and compiler_builtins are linked, and GNU ld
# is called directly so that no compiler driver adds CRT objects or libraries.
# Overflow checks stay on in every build: an overflow is a bug and ends the process.
# check-env requires this stable release or newer (RUST_VERSION, D-099).
RUST_VERSION := 1.96.0
RUST_TARGET  := x86_64-unknown-linux-gnu
RUST_SYSROOT := $(shell $(RUSTC) --print sysroot 2>/dev/null)
# Panic locations inside the toolchain's library sources name files under the sysroot
# (the rust-src component); they are remapped so that no host path is baked in.
RUSTFLAGS := --edition 2021 --target $(RUST_TARGET) \
             -C opt-level=2 -C panic=abort -C relocation-model=static \
             -C codegen-units=1 -C overflow-checks=on -C debuginfo=0 \
             -C force-unwind-tables=no --remap-path-prefix=$(CURDIR)=. \
             --remap-path-prefix=$(RUST_SYSROOT)=/rust-sysroot -D warnings
# Clippy: warnings are errors, and every unsafe block needs a SAFETY comment.
CLIPPYFLAGS := $(RUSTFLAGS) -D clippy::undocumented_unsafe_blocks
# --undefined: the prebuilt core and alloc refer to a personality routine that the
# sloplibc crate defines (sloplibc/rust/rt.rs); they come after it on the link line.
# --strip-debug drops the debug sections the prebuilt libraries carry.
RUSTLINK  := -C linker=$(LD) -C linker-flavor=ld -C link-arg=-static \
             -C link-arg=-nostdlib -C link-arg=--undefined=rust_eh_personality \
             -C link-arg=--strip-debug
# The only inputs a binary may take from outside build/ are the toolchain's core,
# alloc and compiler_builtins (D-003, D-065); the audit is told where they are.
RUST_AUDIT := $(PYTHON) scripts/elf-audit.py --rust-sysroot "$(RUST_SYSROOT)"

# D-010: the build host's kernel image, overridable with KERNEL=... The default is the
# stable name Arch's mkinitcpio keeps current across linux-zen upgrades; every QEMU
# report records the version that actually booted.
KERNEL  ?= /boot/vmlinuz-linux-zen
# D-081: QEMU deadlines are 4x the slowest measured TCG duration of what they bound
# (the slowest supported host governs: the arm64 Mac of D-070, GitHub's x86_64 CI
# runners), rounded up to 30 s, at least 60 s (docs/TESTING.md has the measurements
# and how a multi-boot total maps to one boot). 60 s is the value for
# the short single-boot suites; a longer suite passes its own value through
# qemu_timeout. TIMEOUT=N on the command line or in the environment overrides every
# suite. The accelerator (KVM when usable, else TCG; QEMU_ACCEL forces it) is chosen
# by scripts/qemu-accel.sh.
TIMEOUT ?= 60
qemu_timeout = $(if $(filter file,$(origin TIMEOUT)),$(1),$(TIMEOUT))

PROBE      := $(BIN)/toolchain-probe
PROBE_RUST := $(BIN)/toolchain-probe-rust
PROBE_OBJS := $(OBJ)/toolchain-probe/start.o $(OBJ)/toolchain-probe/probe.o

SLOPLIBC_START := $(OBJ)/sloplibc/arch/x86_64/start.o
SLOPLIBC_COMMON_OBJS := $(OBJ)/sloplibc/arch/x86_64/syscall.o \
                        $(OBJ)/sloplibc/arch/x86_64/thread-start.o \
                        $(OBJ)/sloplibc/arch/x86_64/sigreturn.o \
                        $(OBJ)/sloplibc/src/abort.o \
                        $(OBJ)/sloplibc/src/at.o \
                        $(OBJ)/sloplibc/src/calendar.o \
                        $(OBJ)/sloplibc/src/config.o \
                        $(OBJ)/sloplibc/src/ctype.o \
                        $(OBJ)/sloplibc/src/cursor.o \
                        $(OBJ)/sloplibc/src/dirent.o \
                        $(OBJ)/sloplibc/src/dns.o \
                        $(OBJ)/sloplibc/src/env.o \
                        $(OBJ)/sloplibc/src/errno.o \
                        $(OBJ)/sloplibc/src/exit.o \
                        $(OBJ)/sloplibc/src/fcntl.o \
                        $(OBJ)/sloplibc/src/fs.o \
                        $(OBJ)/sloplibc/src/identity.o \
                        $(OBJ)/sloplibc/src/inet.o \
                        $(OBJ)/sloplibc/src/intmath.o \
                        $(OBJ)/sloplibc/src/ioctl.o \
                        $(OBJ)/sloplibc/src/klog.o \
                        $(OBJ)/sloplibc/src/lines.o \
                        $(OBJ)/sloplibc/src/math.o \
                        $(OBJ)/sloplibc/src/math-atrig.o \
                        $(OBJ)/sloplibc/src/math-consts.o \
                        $(OBJ)/sloplibc/src/math-exp.o \
                        $(OBJ)/sloplibc/src/math-hyp.o \
                        $(OBJ)/sloplibc/src/math-log.o \
                        $(OBJ)/sloplibc/src/math-pow.o \
                        $(OBJ)/sloplibc/src/math-root.o \
                        $(OBJ)/sloplibc/src/math-scale.o \
                        $(OBJ)/sloplibc/src/math-trig.o \
                        $(OBJ)/sloplibc/src/memfd.o \
                        $(OBJ)/sloplibc/src/mman.o \
                        $(OBJ)/sloplibc/src/module.o \
                        $(OBJ)/sloplibc/src/mutex.o \
                        $(OBJ)/sloplibc/src/namespace.o \
                        $(OBJ)/sloplibc/src/netif.o \
                        $(OBJ)/sloplibc/src/netutil.o \
                        $(OBJ)/sloplibc/src/prctl.o \
                        $(OBJ)/sloplibc/src/printf.o \
                        $(OBJ)/sloplibc/src/printf-float.o \
                        $(OBJ)/sloplibc/src/process.o \
                        $(OBJ)/sloplibc/src/paths.o \
                        $(OBJ)/sloplibc/src/netdb.o \
                        $(OBJ)/sloplibc/src/pthread.o \
                        $(OBJ)/sloplibc/src/pthread-attr.o \
                        $(OBJ)/sloplibc/src/random.o \
                        $(OBJ)/sloplibc/src/resolv.o \
                        $(OBJ)/sloplibc/src/resource.o \
                        $(OBJ)/sloplibc/src/signal.o \
                        $(OBJ)/sloplibc/src/socket.o \
                        $(OBJ)/sloplibc/src/startup.o \
                        $(OBJ)/sloplibc/src/static-tls.o \
                        $(OBJ)/sloplibc/src/stat.o \
                        $(OBJ)/sloplibc/src/statfs.o \
                        $(OBJ)/sloplibc/src/stdio.o \
                        $(OBJ)/sloplibc/src/strftime.o \
                        $(OBJ)/sloplibc/src/sysinfo.o \
                        $(OBJ)/sloplibc/src/termios.o \
                        $(OBJ)/sloplibc/src/string.o \
                        $(OBJ)/sloplibc/src/sync.o \
                        $(OBJ)/sloplibc/src/tcpconnect.o \
                        $(OBJ)/sloplibc/src/thread.o \
                        $(OBJ)/sloplibc/src/thread-keys.o \
                        $(OBJ)/sloplibc/src/time.o \
                        $(OBJ)/sloplibc/src/tz.o \
                        $(OBJ)/sloplibc/src/unistd.o \
                        $(OBJ)/sloplibc/src/userdb.o \
                        $(OBJ)/sloplibc/src/userdb-storage.o
SLOPLIBC_MALLOC       := $(OBJ)/sloplibc/src/malloc.o
SLOPLIBC_OBJS         := $(SLOPLIBC_COMMON_OBJS) $(SLOPLIBC_MALLOC)
SLOPLIBC_DEBUG_MALLOC := $(OBJ)/sloplibc/src/malloc-debug.o
SLOPLIBC_DEBUG_OBJS   := $(SLOPLIBC_COMMON_OBJS) $(SLOPLIBC_DEBUG_MALLOC)
SLOPLIBC_LIB          := $(LIBDIR)/libsloplibc.a
SLOPLIBC_DEBUG_LIB    := $(LIBDIR)/libsloplibc-debug.a

# Stage 6 #5a: the first slopcrypto increment (SHA-256, HMAC, PBKDF2, getrandom).
SLOPCRYPTO_OBJS := $(OBJ)/slopcrypto/src/constant.o $(OBJ)/slopcrypto/src/hmac.o \
                   $(OBJ)/slopcrypto/src/pbkdf2.o $(OBJ)/slopcrypto/src/random.o \
                   $(OBJ)/slopcrypto/src/sha256.o $(OBJ)/slopcrypto/src/sha512.o \
                   $(OBJ)/slopcrypto/src/fe25519.o $(OBJ)/slopcrypto/src/ge25519.o \
                   $(OBJ)/slopcrypto/src/sc25519.o $(OBJ)/slopcrypto/src/ed25519.o \
                   $(OBJ)/slopcrypto/src/hkdf.o $(OBJ)/slopcrypto/src/chacha20.o \
                   $(OBJ)/slopcrypto/src/poly1305.o $(OBJ)/slopcrypto/src/chacha20poly1305.o \
                   $(OBJ)/slopcrypto/src/aes128.o $(OBJ)/slopcrypto/src/aes128gcm.o \
                   $(OBJ)/slopcrypto/src/x25519.o $(OBJ)/slopcrypto/src/bignum.o \
                   $(OBJ)/slopcrypto/src/ecp.o $(OBJ)/slopcrypto/src/p256.o \
                   $(OBJ)/slopcrypto/src/ecdsa.o $(OBJ)/slopcrypto/src/rsa.o
SLOPCRYPTO_LIB := $(LIBDIR)/libslopcrypto.a
SLOPCRYPTO_TEST := $(BIN)/slopcrypto-test
SLOPCRYPTO_TEST_OBJ := $(OBJ)/tests/slopcrypto/slopcrypto-test.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-ed25519.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls-hash.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls-chacha.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls-aes.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls-cross.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls-x25519.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-pubkey.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-pubkey-bignum.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-pubkey-ec.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-pubkey-ecdsa.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-pubkey-rsa.o \
                       $(OBJ)/tests/slopcrypto/rsa-test-entry.o
SLOPCRYPTO_TEST_AUDIT := $(BUILD)/.audit-slopcrypto-test
SLOPCRYPTO_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPCRYPTO_OBJS))
SLOPCRYPTO_UBSAN_LIB := $(LIBDIR)/libslopcrypto-ubsan.a
SLOPCRYPTO_TEST_UBSAN := $(BIN)/slopcrypto-test-ubsan
SLOPCRYPTO_TEST_UBSAN_OBJ := $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-ed25519.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls-hash.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls-chacha.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls-aes.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls-cross.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls-x25519.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-pubkey.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-pubkey-bignum.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-pubkey-ec.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-pubkey-ecdsa.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-pubkey-rsa.o \
                             $(OBJ)/ubsan/tests/slopcrypto/rsa-test-entry.o
SLOPCRYPTO_TEST_UBSAN_AUDIT := $(BUILD)/.audit-slopcrypto-test-ubsan

# Stage 6 #3/#5b: account administration, console login and the setuid passwd tool.
SLOPUSER_AUTH_OBJ := $(OBJ)/slopuser/auth.o
SLOPUSER_ATTEMPTS_OBJ := $(OBJ)/slopuser/attempts.o
SLOPUSER_OBJS := $(OBJ)/slopuser/main.o $(OBJ)/slopuser/db.o \
                 $(SLOPUSER_AUTH_OBJ) $(SLOPUSER_ATTEMPTS_OBJ)
SLOPUSER := $(BIN)/slopuser
SLOPUSER_AUDIT := $(BUILD)/.audit-slopuser
SLOPUSER_TEST := $(BIN)/slopuser-test
SLOPUSER_TEST_OBJS := $(OBJ)/slopuser-test/main.o $(OBJ)/slopuser-test/db.o \
                      $(OBJ)/slopuser-test/auth.o $(OBJ)/slopuser-test/attempts.o
SLOPUSER_TEST_AUDIT := $(BUILD)/.audit-slopuser-test
GETTY := $(BIN)/getty
GETTY_OBJS := $(OBJ)/slopuser/getty.o $(SLOPUSER_AUTH_OBJ)
GETTY_AUDIT := $(BUILD)/.audit-getty
LOGIN := $(BIN)/login
LOGIN_OBJS := $(OBJ)/slopuser/login.o $(OBJ)/slopuser/login-policy.o $(SLOPUSER_AUTH_OBJ)
LOGIN_AUDIT := $(BUILD)/.audit-login
LOGIN_SURVIVOR := $(BIN)/login-tty-survivor
LOGIN_SURVIVOR_OBJ := $(OBJ)/tests/login/tty-survivor.o
LOGIN_SURVIVOR_AUDIT := $(BUILD)/.audit-login-tty-survivor
PASSWD := $(BIN)/passwd
PASSWD_OBJS := $(OBJ)/slopuser/passwd.o $(OBJ)/slopuser/db.o \
               $(SLOPUSER_AUTH_OBJ) $(SLOPUSER_ATTEMPTS_OBJ)
PASSWD_AUDIT := $(BUILD)/.audit-passwd
PASSWD_TEST := $(BIN)/passwd-test
PASSWD_TEST_OBJS := $(OBJ)/passwd-test/passwd.o $(OBJ)/passwd-test/db.o \
                    $(OBJ)/passwd-test/auth.o $(OBJ)/passwd-test/attempts.o
PASSWD_TEST_AUDIT := $(BUILD)/.audit-passwd-test
SLOPUSER_AUTH_TEST := $(BIN)/slopuser-auth-test
SLOPUSER_AUTH_TEST_OBJ := $(OBJ)/tests/slopuser/auth-test.o
SLOPUSER_AUTH_TEST_AUDIT := $(BUILD)/.audit-slopuser-auth-test
# Issue #119: test-only helper that drives the real setuid passwd in the QEMU login
# image (never installed in a default image).
PASSWD_LOCK_PROBE := $(BIN)/passwd-lock-probe
PASSWD_LOCK_PROBE_OBJ := $(OBJ)/tests/slopuser/passwd-lock-probe.o
PASSWD_LOCK_PROBE_AUDIT := $(BUILD)/.audit-passwd-lock-probe

# Stage 8 #1 (D-065): the Rust interface to sloplibc and its test program.
SLOPLIBC_RLIB    := $(LIBDIR)/libsloplibc.rlib
RUST_DEPS        := $(BUILD)/deps
RUST_TEST        := $(BIN)/rust-test
RUST_TEST_AUDIT  := $(BUILD)/.audit-rust-test
RUST_TEST_INITRAMFS := $(BUILD)/rust-test-initramfs.cpio
ROOTFS_RUST_TEST := $(BUILD)/rootfs-rust-test

SLOPHELLO       := $(BIN)/slophello
SLOPHELLO_OBJ   := $(OBJ)/slophello/slophello.o
SLOPHELLO_AUDIT := $(BUILD)/.audit-slophello

SLOPFETCH       := $(BIN)/slopfetch
SLOPFETCH_OBJS  := $(OBJ)/slopfetch/main.o $(OBJ)/slopfetch/info.o
SLOPFETCH_AUDIT := $(BUILD)/.audit-slopfetch

# Stage 3 components: PID 1 and its control client, plus the journal daemon and client.
SLOPINIT_OBJS := $(OBJ)/slopinit/main.o $(OBJ)/slopinit/util.o \
                 $(OBJ)/slopinit/service.o $(OBJ)/slopinit/supervise.o \
                 $(OBJ)/slopinit/logfwd.o $(OBJ)/slopinit/control.o \
                 $(OBJ)/slopinit/reload.o $(OBJ)/slopinit/rescue.o
SLOPINIT       := $(BIN)/slopinit
SLOPINIT_AUDIT := $(BUILD)/.audit-slopinit
SLOPCTL        := $(BIN)/slopctl
SLOPCTL_OBJ    := $(OBJ)/slopinit/slopctl.o $(OBJ)/slopinit/util.o
SLOPCTL_AUDIT  := $(BUILD)/.audit-slopctl
SLOPLOGD       := $(BIN)/sloplogd
SLOPLOGD_OBJ   := $(OBJ)/sloplog/logd.o $(OBJ)/sloplog/config.o \
                  $(OBJ)/sloplog/journal.o $(OBJ)/sloplog/ratelimit.o
SLOPLOGD_AUDIT := $(BUILD)/.audit-sloplogd
SLOPLOG        := $(BIN)/sloplog
SLOPLOG_OBJ    := $(OBJ)/sloplog/sloplog.o $(OBJ)/slopinit/util.o
SLOPLOG_AUDIT  := $(BUILD)/.audit-sloplog
JOURNAL_TEST       := $(BIN)/journal-test
JOURNAL_TEST_OBJ   := $(OBJ)/tests/sloplog/journal-test.o
JOURNAL_TEST_IMPL  := $(OBJ)/tests/sloplog/journal-test-impl.o
JOURNAL_TEST_AUDIT := $(BUILD)/.audit-journal-test
# #69: unit test of the /dev/log rate limiter, regular and UBSan; never installed.
RATELIMIT_TEST       := $(BIN)/ratelimit-test
RATELIMIT_TEST_OBJS  := $(OBJ)/tests/sloplog/ratelimit-test.o $(OBJ)/sloplog/ratelimit.o
RATELIMIT_TEST_AUDIT := $(BUILD)/.audit-ratelimit-test
RATELIMIT_TEST_UBSAN := $(BIN)/ratelimit-test-ubsan
RATELIMIT_TEST_UBSAN_OBJS := $(OBJ)/ubsan/tests/sloplog/ratelimit-test.o \
                             $(OBJ)/ubsan/sloplog/ratelimit.o
RATELIMIT_TEST_UBSAN_AUDIT := $(BUILD)/.audit-ratelimit-test-ubsan
JOURNAL_FUZZ       := $(BIN)/journal-fuzz
JOURNAL_FUZZ_OBJ   := $(OBJ)/tests/sloplog/journal-fuzz.o
JOURNAL_FUZZ_AUDIT := $(BUILD)/.audit-journal-fuzz
JOURNAL_FUZZ_DEBUG       := $(BIN)/journal-fuzz-debug
JOURNAL_FUZZ_DEBUG_OBJ   := $(OBJ)/tests-debug/sloplog/journal-fuzz.o
JOURNAL_FUZZ_DEBUG_IMPL  := $(OBJ)/tests-debug/sloplog/journal-test-impl.o
JOURNAL_FUZZ_DEBUG_AUDIT := $(BUILD)/.audit-journal-fuzz-debug
JOURNAL_FUZZ_UBSAN       := $(BIN)/journal-fuzz-ubsan
JOURNAL_FUZZ_UBSAN_OBJ   := $(OBJ)/ubsan/tests/sloplog/journal-fuzz.o
JOURNAL_FUZZ_UBSAN_IMPL  := $(OBJ)/ubsan/tests/sloplog/journal-test-impl.o
JOURNAL_FUZZ_UBSAN_AUDIT := $(BUILD)/.audit-journal-fuzz-ubsan
SLOPINIT_TEST  := $(BIN)/slopinit-test
SLOPINIT_TEST_OBJS := $(OBJ)/tests/slopinit/service-test.o \
                      $(OBJ)/slopinit/service.o $(OBJ)/slopinit/reload.o \
                      $(OBJ)/slopinit/util.o $(OBJ)/slopinit/supervise.o \
                      $(OBJ)/slopinit/logfwd.o
SLOPINIT_TEST_AUDIT := $(BUILD)/.audit-slopinit-test
LOGFWD_TEST       := $(BIN)/logfwd-test
LOGFWD_TEST_OBJ   := $(OBJ)/tests/slopinit/logfwd-test.o
LOGFWD_TEST_IMPL  := $(OBJ)/tests/slopinit/logfwd-test-impl.o
LOGFWD_TEST_AUDIT := $(BUILD)/.audit-logfwd-test

# Stage 9: slopnet network configuration and diagnostics.
SLOPNET_OBJS := $(OBJ)/slopnet/main.o $(OBJ)/slopnet/util.o \
                $(OBJ)/slopnet/netlink.o $(OBJ)/slopnet/link.o $(OBJ)/slopnet/addr.o \
                $(OBJ)/slopnet/route.o $(OBJ)/slopnet/config.o $(OBJ)/slopnet/ping.o \
                $(OBJ)/slopnet/connect.o $(OBJ)/slopnet/lookup.o $(OBJ)/slopnet/check.o \
                $(OBJ)/slopnet/dhcpmsg.o $(OBJ)/slopnet/dhcp.o $(OBJ)/slopnet/dhcp_io.o \
                $(OBJ)/slopnet/resolvfile.o
SLOPNET       := $(BIN)/slopnet
SLOPNET_AUDIT := $(BUILD)/.audit-slopnet
# The netlink and DHCP parsers and the DHCP state machine, with UBSan traps, linked
# into one test program: hand-made cases (`unit`) and generated inputs (`fuzz`; D-069).
# The DNS parser is in sloplibc and tested by resolv-test.
SLOPNET_PARSER_TEST_OBJS := $(OBJ)/ubsan/slopnet/netlink.o \
                            $(OBJ)/ubsan/slopnet/dhcpmsg.o $(OBJ)/ubsan/slopnet/dhcp.o \
                            $(OBJ)/ubsan/slopnet/resolvfile.o $(OBJ)/ubsan/slopnet/util.o \
                            $(OBJ)/ubsan/slopnet/config.o $(OBJ)/ubsan/slopnet/link.o \
                            $(OBJ)/ubsan/slopnet/addr.o $(OBJ)/ubsan/slopnet/route.o \
                            $(OBJ)/ubsan/tests/slopnet/parser-test.o
SLOPNET_PARSER_TEST       := $(BIN)/slopnet-parser-test
SLOPNET_PARSER_TEST_AUDIT := $(BUILD)/.audit-slopnet-parser-test
SLOPNET_FUZZ_CASES        := 12000
# sloplibc's resolver (slopresolv.h, D-074) with UBSan traps: the DNS parser's
# hand-made cases and generated inputs, and a `lookup`/`connect` driver for the
# scripted-DNS-server host suite (tests/sloplibc/resolv_test.py).
RESOLV_TEST       := $(BIN)/resolv-test
RESOLV_TEST_OBJ   := $(OBJ)/ubsan/tests/sloplibc/resolv-test.o
RESOLV_TEST_AUDIT := $(BUILD)/.audit-resolv-test

# Stage 4: slopbox multi-call utility.
SLOPBOX_OBJS := $(OBJ)/slopbox/main.o $(OBJ)/slopbox/common.o \
                $(OBJ)/slopbox/fs.o $(OBJ)/slopbox/text.o $(OBJ)/slopbox/system.o \
                $(OBJ)/slopbox/find.o $(OBJ)/slopbox/grep.o $(OBJ)/slopbox/sort.o \
                $(OBJ)/slopbox/proc.o $(OBJ)/slopbox/disk.o $(OBJ)/slopbox/dmesg.o \
                $(OBJ)/slopbox/module.o $(OBJ)/slopbox/strings.o \
                $(OBJ)/slopbox/xxd.o $(OBJ)/slopbox/hexdump.o \
                $(OBJ)/slopbox/base64.o $(OBJ)/slopbox/tee.o \
                $(OBJ)/slopbox/cut.o $(OBJ)/slopbox/seq.o \
                $(OBJ)/slopbox/uniq.o
SLOPBOX       := $(BIN)/slopbox
SLOPBOX_AUDIT := $(BUILD)/.audit-slopbox
SLOPBOX_GUARD_TEST := $(BIN)/slopbox-guard-test
SLOPBOX_GUARD_TEST_OBJ := $(OBJ)/tests/slopbox/guard-test.o
SLOPBOX_GUARD_TEST_AUDIT := $(BUILD)/.audit-slopbox-guard-test
SLOPBOX_PS_RACE_TEST := $(BIN)/slopbox-ps-race-test
SLOPBOX_PS_RACE_TEST_OBJ := $(OBJ)/tests/slopbox/ps-race-test.o
SLOPBOX_PS_RACE_TEST_AUDIT := $(BUILD)/.audit-slopbox-ps-race-test
SLOPBOX_FIND_RACE_TEST := $(BIN)/slopbox-find-race-test
SLOPBOX_FIND_RACE_TEST_OBJ := $(OBJ)/tests/slopbox/find-race-test.o
SLOPBOX_FIND_RACE_TEST_AUDIT := $(BUILD)/.audit-slopbox-find-race-test
SLOPBOX_FIND_RACE_INITRAMFS := $(BUILD)/slopbox-find-race-initramfs.cpio

# Display workstream (D-123): framebuffer tooling.
SLOPGFX_APPS := $(OBJ)/slopgfx/app.o $(OBJ)/slopgfx/counter.o $(OBJ)/slopgfx/palette.o \
                $(OBJ)/slopgfx/surface.o $(OBJ)/slopgfx/demo.o $(OBJ)/slopgfx/terminal.o \
                $(OBJ)/slopgfx/keys.o $(OBJ)/slopgfx/pty.o $(OBJ)/slopgfx/panel.o \
                $(OBJ)/slopgfx/terminal-font.o $(OBJ)/slopgfx/viewer.o \
                $(OBJ)/slopgfx/png.o $(OBJ)/slopgfx/inflate.o $(OBJ)/slopgfx/widgets.o \
                $(OBJ)/slopgfx/fields.o $(OBJ)/slopgfx/files.o $(OBJ)/slopgfx/pad.o
SLOPGFX_OBJS := $(OBJ)/slopgfx/main.o $(OBJ)/slopgfx/draw.o $(OBJ)/slopgfx/fb.o \
                $(OBJ)/slopgfx/greeter.o $(OBJ)/slopuser/login-policy.o $(SLOPUSER_AUTH_OBJ) \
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
                     $(OBJ)/slopgfx/channel.o $(OBJ)/slopgfx/peer.o $(OBJ)/slopgfx/bmp.o $(SLOPGFX_TEST_APPS)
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
                           $(OBJ)/ubsan/slopgfx/image.o $(OBJ)/ubsan/slopgfx/bmp.o
SLOPGFX_TEST_UBSAN := $(BIN)/slopgfx-test-ubsan
SLOPGFX_TEST_UBSAN_AUDIT := $(BUILD)/.audit-slopgfx-test-ubsan
SLOPGFX_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPGFX_OBJS))
SLOPGFX_UBSAN := $(BIN)/slopgfx-ubsan
SLOPGFX_UBSAN_AUDIT := $(BUILD)/.audit-slopgfx-ubsan

# Stage 5: slopsh Phase 1.
SLOPSH_OBJS := $(OBJ)/slopsh/main.o $(OBJ)/slopsh/word.o \
               $(OBJ)/slopsh/parse.o $(OBJ)/slopsh/variables.o \
               $(OBJ)/slopsh/eval.o $(OBJ)/slopsh/process.o $(OBJ)/slopsh/pipeline.o \
               $(OBJ)/slopsh/redirect.o $(OBJ)/slopsh/terminal.o \
               $(OBJ)/slopsh/subst.o $(OBJ)/slopsh/glob.o \
               $(OBJ)/slopsh/arena.o $(OBJ)/slopsh/compound.o $(OBJ)/slopsh/exec.o \
               $(OBJ)/slopsh/builtins.o $(OBJ)/slopsh/functions.o \
               $(OBJ)/slopsh/test.o $(OBJ)/slopsh/signals.o $(OBJ)/slopsh/jobs.o \
               $(OBJ)/slopsh/command.o $(OBJ)/slopsh/input.o $(OBJ)/slopsh/script.o \
               $(OBJ)/slopsh/options.o $(OBJ)/slopsh/param.o $(OBJ)/slopsh/tilde.o \
               $(OBJ)/slopsh/trace.o $(OBJ)/slopsh/arith.o $(OBJ)/slopsh/utilities.o \
               $(OBJ)/slopsh/editor.o $(OBJ)/slopsh/history.o $(OBJ)/slopsh/complete.o \
               $(OBJ)/slopsh/complete-hook.o \
               $(OBJ)/slopsh/editor-config.o $(OBJ)/slopsh/highlight.o \
               $(OBJ)/slopsh/display.o $(OBJ)/slopsh/prompt.o
SLOPSH       := $(BIN)/slopsh
SLOPSH_AUDIT := $(BUILD)/.audit-slopsh
SLOPSH_SMOKE := tests/slopsh/smoke.sl tests/slopsh/posix.sl
SLOPSH_FAULT_TEST := $(BIN)/slopsh-fault-test
SLOPSH_FAULT_OBJ := $(OBJ)/tests/slopsh/fd-faults.o
SLOPSH_FAULT_AUDIT := $(BUILD)/.audit-slopsh-fault-test
SLOPSH_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPSH_OBJS))
SLOPSH_UBSAN_FAULT_OBJ := $(OBJ)/ubsan/tests/slopsh/fd-faults.o
SLOPSH_UBSAN := $(BIN)/slopsh-ubsan
SLOPSH_UBSAN_FAULT := $(BIN)/slopsh-fault-test-ubsan
SLOPSH_UBSAN_AUDITS := $(BUILD)/.audit-slopsh-ubsan $(BUILD)/.audit-slopsh-fault-test-ubsan

# Stage 8 #14 (D-095, docs/slopcc/README.md): slopcc, the Slopinux C compiler. So far the
# preprocessor (slopcc -E) and the parser (slopcc --dump-tree); slopcc-ubsan is its
# UBSan trap build, slopcc-pp-fuzz and slopcc-parse-fuzz run generated inputs through
# the instrumented preprocessor and parser in-process.
SLOPCC_LIB_OBJS := $(OBJ)/slopcc/arena.o $(OBJ)/slopcc/diag.o $(OBJ)/slopcc/source.o \
                   $(OBJ)/slopcc/lex.o $(OBJ)/slopcc/macro.o $(OBJ)/slopcc/directive.o \
                   $(OBJ)/slopcc/ppexpr.o $(OBJ)/slopcc/ppout.o \
                   $(OBJ)/slopcc/parse.o $(OBJ)/slopcc/literal.o $(OBJ)/slopcc/type.o \
                   $(OBJ)/slopcc/decl.o $(OBJ)/slopcc/tag.o $(OBJ)/slopcc/init.o \
                   $(OBJ)/slopcc/expr.o $(OBJ)/slopcc/stmt.o \
                   $(OBJ)/slopcc/gnu.o $(OBJ)/slopcc/builtin.o $(OBJ)/slopcc/dump.o \
                   $(OBJ)/slopcc/sema.o $(OBJ)/slopcc/stype.o $(OBJ)/slopcc/layout.o \
                   $(OBJ)/slopcc/cint.o $(OBJ)/slopcc/sfloat.o $(OBJ)/slopcc/sconst.o \
                   $(OBJ)/slopcc/sbig.o $(OBJ)/slopcc/sfval.o \
                   $(OBJ)/slopcc/sexpr.o $(OBJ)/slopcc/sconv.o $(OBJ)/slopcc/sbinary.o $(OBJ)/slopcc/sbuiltin.o $(OBJ)/slopcc/sinit.o \
                   $(OBJ)/slopcc/sdecl.o $(OBJ)/slopcc/sstmt.o $(OBJ)/slopcc/tdump.o \
                   $(OBJ)/slopcc/ir.o $(OBJ)/slopcc/irdump.o $(OBJ)/slopcc/cgen.o \
                   $(OBJ)/slopcc/lexpr.o $(OBJ)/slopcc/lmem.o $(OBJ)/slopcc/lstmt.o \
                   $(OBJ)/slopcc/ldata.o $(OBJ)/slopcc/x86.o $(OBJ)/slopcc/asmout.o \
                   $(OBJ)/slopcc/l128.o $(OBJ)/slopcc/abi.o $(OBJ)/slopcc/lbuiltin.o \
                   $(OBJ)/slopcc/lasm.o $(OBJ)/slopcc/lcheck.o $(OBJ)/slopcc/opt.o \
                   $(OBJ)/slopcc/ofold.o $(OBJ)/slopcc/odce.o $(OBJ)/slopcc/opromote.o \
                   $(OBJ)/slopcc/ra.o $(OBJ)/slopcc/x86reg.o
SLOPCC_OBJS := $(OBJ)/slopcc/main.o $(OBJ)/slopcc/driver.o $(SLOPCC_LIB_OBJS)
SLOPCC := $(BIN)/slopcc
SLOPCC_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPCC_OBJS))
SLOPCC_UBSAN := $(BIN)/slopcc-ubsan
SLOPCC_PP_FUZZ_OBJS := $(OBJ)/ubsan/tests/slopcc/pp-fuzz.o \
                       $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPCC_LIB_OBJS))
SLOPCC_PP_FUZZ := $(BIN)/slopcc-pp-fuzz
SLOPCC_PARSE_FUZZ_OBJS := $(OBJ)/ubsan/tests/slopcc/parse-fuzz.o \
                          $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPCC_LIB_OBJS))
SLOPCC_PARSE_FUZZ := $(BIN)/slopcc-parse-fuzz
SLOPCC_SEMA_FUZZ_OBJS := $(OBJ)/ubsan/tests/slopcc/sema-fuzz.o \
                         $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPCC_LIB_OBJS))
SLOPCC_SEMA_FUZZ := $(BIN)/slopcc-sema-fuzz
# slopld, the static linker, and sloparc, the archiver (14h, D-141, README §12); their
# UBSan trap builds and slopld-fuzz, which runs generated objects and archives through
# both in-process.
SLOPLD_COMMON_OBJS := $(OBJ)/slopcc/arena.o $(OBJ)/slopcc/tool.o $(OBJ)/slopcc/elfobj.o \
                      $(OBJ)/slopcc/arread.o $(OBJ)/slopcc/arwrite.o
SLOPLD_LIB_OBJS := $(SLOPLD_COMMON_OBJS) $(OBJ)/slopcc/ldlink.o $(OBJ)/slopcc/ldinput.o \
                   $(OBJ)/slopcc/ldscan.o $(OBJ)/slopcc/ldsym.o $(OBJ)/slopcc/ldlayout.o \
                   $(OBJ)/slopcc/ldreloc.o $(OBJ)/slopcc/ldwrite.o $(OBJ)/slopcc/ldmap.o
SLOPLD_OBJS := $(OBJ)/slopcc/ldmain.o $(SLOPLD_LIB_OBJS)
SLOPLD := $(BIN)/slopld
SLOPLD_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPLD_OBJS))
SLOPLD_UBSAN := $(BIN)/slopld-ubsan
SLOPARC_OBJS := $(OBJ)/slopcc/arcmain.o $(SLOPLD_COMMON_OBJS)
SLOPARC := $(BIN)/sloparc
SLOPARC_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPARC_OBJS))
SLOPARC_UBSAN := $(BIN)/sloparc-ubsan
# cc, which runs slopcc, slopas and slopld to turn C files into a program (slopcc-001,
# README §21), and its UBSan trap build. CC_ROOT_FILES are what it takes from the
# directory above its own beside libsloplibc.a, so that $(BIN)/cc works in the build tree.
CC_COMMAND_OBJS := $(OBJ)/slopcc/ccmain.o $(OBJ)/slopcc/arena.o $(OBJ)/slopcc/tool.o
CC_COMMAND := $(BIN)/cc
CC_COMMAND_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(CC_COMMAND_OBJS))
CC_COMMAND_UBSAN := $(BIN)/cc-ubsan
CC_ROOT_FILES := $(BUILD)/include $(LIBDIR)/start.o
SLOPLD_FUZZ_OBJS := $(OBJ)/ubsan/tests/slopcc/ld-fuzz.o \
                    $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPLD_LIB_OBJS))
SLOPLD_FUZZ := $(BIN)/slopld-fuzz
SLOPLD_FUZZ_CASES := 12000
SLOPCC_AUDITS := $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan \
                 $(BUILD)/.audit-slopcc-pp-fuzz $(BUILD)/.audit-slopcc-parse-fuzz \
                 $(BUILD)/.audit-slopcc-sema-fuzz $(BUILD)/.audit-slopld \
                 $(BUILD)/.audit-slopld-ubsan $(BUILD)/.audit-sloparc \
                 $(BUILD)/.audit-sloparc-ubsan $(BUILD)/.audit-slopld-fuzz \
                 $(BUILD)/.audit-cc $(BUILD)/.audit-cc-ubsan
# slopas (14g, D-142): the assembler, GNU as AT&T syntax to ELF64 relocatable objects.
SLOPAS_LIB_OBJS := $(OBJ)/slopcc/arena.o $(OBJ)/slopcc/asutil.o $(OBJ)/slopcc/assym.o \
                   $(OBJ)/slopcc/asexpr.o $(OBJ)/slopcc/asparse.o $(OBJ)/slopcc/asdir.o \
                   $(OBJ)/slopcc/astab.o $(OBJ)/slopcc/asinsn.o $(OBJ)/slopcc/asopnd.o \
                   $(OBJ)/slopcc/aslayout.o $(OBJ)/slopcc/asobj.o
SLOPAS_OBJS := $(OBJ)/slopcc/asmain.o $(SLOPAS_LIB_OBJS)
SLOPAS := $(BIN)/slopas
SLOPAS_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPAS_OBJS))
SLOPAS_UBSAN := $(BIN)/slopas-ubsan
SLOPAS_FUZZ_OBJS := $(OBJ)/ubsan/tests/slopcc/as-fuzz.o \
                    $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPAS_LIB_OBJS))
SLOPAS_FUZZ := $(BIN)/slopas-fuzz
SLOPAS_AUDITS := $(BUILD)/.audit-slopas $(BUILD)/.audit-slopas-ubsan $(BUILD)/.audit-slopas-fuzz
SLOPAS_FUZZ_CASES := 12000
SLOPAS_FUZZ_GAS_CASES := 10000
SLOPCC_FUZZ_CASES := 12000
SLOPCC_PARSE_FUZZ_CASES := 12000
SLOPCC_SEMA_FUZZ_CASES := 12000
# The directory of the slopcc, slopas, slopld and sloparc the slopcc suites run: the GCC
# build's, or stage 2's (14m, D-152: make slopcc-stage2-suites and slopcc-stage2-opt-suites set it in the
# environment, which the suites' scripts read too; their UBSan builds stay BIN's).
SLOPCC_TOOLS ?= $(BIN)
# Real sources the fuzz test mutates, and the include path they need. The fuzz
# tests of the parser and the semantic analysis take the C sources only.
SLOPCC_FUZZ_SOURCES := $(sort $(wildcard sloplibc/src/*.c sloplibc/arch/x86_64/*.S \
                                 slopbox/*.c slopsh/*.c slopcc/*.c))
# Stage 6 criterion 8: UBSan trap builds of the remaining runtime components. Each
# component object is compiled with UBSAN_FLAGS and linked against the UBSan sloplibc and
# the original _start. The production binaries are exercised by the host suites where
# their success path works unprivileged, and by the UBSan QEMU images below where it
# needs root. The test builds are instrumented too so the full passwd/slopuser code runs
# on the host.
SLOPINIT_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPINIT_OBJS))
SLOPINIT_UBSAN := $(BIN)/slopinit-ubsan
SLOPINIT_UBSAN_AUDIT := $(BUILD)/.audit-slopinit-ubsan
SLOPCTL_UBSAN_OBJ := $(OBJ)/ubsan/slopinit/slopctl.o $(OBJ)/ubsan/slopinit/util.o
SLOPCTL_UBSAN := $(BIN)/slopctl-ubsan
SLOPCTL_UBSAN_AUDIT := $(BUILD)/.audit-slopctl-ubsan
SLOPLOGD_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPLOGD_OBJ))
SLOPLOGD_UBSAN := $(BIN)/sloplogd-ubsan
SLOPLOGD_UBSAN_AUDIT := $(BUILD)/.audit-sloplogd-ubsan
SLOPBOX_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPBOX_OBJS))
SLOPBOX_UBSAN := $(BIN)/slopbox-ubsan
SLOPBOX_UBSAN_AUDIT := $(BUILD)/.audit-slopbox-ubsan
SLOPUSER_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPUSER_OBJS))
SLOPUSER_UBSAN := $(BIN)/slopuser-ubsan
SLOPUSER_UBSAN_AUDIT := $(BUILD)/.audit-slopuser-ubsan
SLOPUSER_TEST_UBSAN_OBJS := $(patsubst $(OBJ)/slopuser-test/%,$(OBJ)/ubsan/slopuser-test/%,$(SLOPUSER_TEST_OBJS))
SLOPUSER_TEST_UBSAN := $(BIN)/slopuser-test-ubsan
SLOPUSER_TEST_UBSAN_AUDIT := $(BUILD)/.audit-slopuser-test-ubsan
LOGIN_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(LOGIN_OBJS))
LOGIN_UBSAN := $(BIN)/login-ubsan
LOGIN_UBSAN_AUDIT := $(BUILD)/.audit-login-ubsan
PASSWD_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(PASSWD_OBJS))
PASSWD_UBSAN := $(BIN)/passwd-ubsan
PASSWD_UBSAN_AUDIT := $(BUILD)/.audit-passwd-ubsan
PASSWD_TEST_UBSAN_OBJS := $(patsubst $(OBJ)/passwd-test/%,$(OBJ)/ubsan/passwd-test/%,$(PASSWD_TEST_OBJS))
PASSWD_TEST_UBSAN := $(BIN)/passwd-test-ubsan
PASSWD_TEST_UBSAN_AUDIT := $(BUILD)/.audit-passwd-test-ubsan
UBSAN_COMPONENT_AUDITS := $(SLOPINIT_UBSAN_AUDIT) $(SLOPCTL_UBSAN_AUDIT) \
                          $(SLOPLOGD_UBSAN_AUDIT) $(SLOPBOX_UBSAN_AUDIT) \
                          $(SLOPUSER_UBSAN_AUDIT) $(SLOPUSER_TEST_UBSAN_AUDIT) \
                          $(LOGIN_UBSAN_AUDIT) $(PASSWD_UBSAN_AUDIT) \
                          $(PASSWD_TEST_UBSAN_AUDIT) $(SLOPGFX_UBSAN_AUDIT) \
                          $(SLOPGFX_TEST_UBSAN_AUDIT)
# D-083: the account tools that go into images must not contain the test builds'
# fault hooks or identity options. Their audit step also runs
# scripts/check-no-test-hooks.sh, so a build that would ship one fails;
# slopuser-auth-test requires the check to fail on the test builds.
ACCOUNT_TOOL_AUDITS := $(SLOPUSER_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                       $(SLOPUSER_UBSAN_AUDIT) $(LOGIN_UBSAN_AUDIT) $(PASSWD_UBSAN_AUDIT)
no_test_hooks = $(if $(filter $@,$(ACCOUNT_TOOL_AUDITS)),@$(BUILD_STEP) \
                $(LOGS)/test-hooks-$(notdir $<).log scripts/check-no-test-hooks.sh $<)
$(ACCOUNT_TOOL_AUDITS): scripts/check-no-test-hooks.sh

SLOPINIT_SELFTEST  := $(BIN)/slopinit-selftest
SLOPINIT_SELFTEST_OBJ := $(OBJ)/tests/slopinit/selftest.o
SLOPINIT_SELFTEST_AUDIT := $(BUILD)/.audit-slopinit-selftest
SLOPINIT_SERVICE   := $(BIN)/slopinit-test-service
SLOPINIT_SERVICE_OBJ := $(OBJ)/tests/slopinit/test-service.o \
                        $(OBJ)/tests/slopinit/console-probe.o
SLOPINIT_SERVICE_AUDIT := $(BUILD)/.audit-slopinit-test-service

# Stage 6 #1: proves that an ext4 root on a virtio disk survives a restart.
STAGE6_DISK_TEST := $(BIN)/stage6-disk-test
STAGE6_DISK_TEST_OBJ := $(OBJ)/tests/stage6/disk-test.o
STAGE6_DISK_TEST_AUDIT := $(BUILD)/.audit-stage6-disk-test
STAGE6_DISK_IMAGE := $(BUILD)/stage6-disk.img
STAGE6_DISK_ROOTFS := $(BUILD)/rootfs-stage6-disk

# Stage 6 #9: the real ext4 root image (login, two users, per-user service, journal).
STAGE6_CONFIG := config/slop/services-stage6
STAGE6_OVERLAY := config/slop/stage6-overlay
STAGE6_JOURNAL_RECORD := $(BIN)/stage6-journal-record
STAGE6_JOURNAL_RECORD_OBJ := $(OBJ)/tests/stage6/journal-record.o
STAGE6_JOURNAL_RECORD_AUDIT := $(BUILD)/.audit-stage6-journal-record
STAGE6_CRASH_WRITER := $(BIN)/stage6-crash-writer
STAGE6_CRASH_WRITER_OBJ := $(OBJ)/tests/stage6/crash-writer.o
STAGE6_CRASH_WRITER_AUDIT := $(BUILD)/.audit-stage6-crash-writer
STAGE6_ROOT_IMAGE := $(BUILD)/stage6-root.img
STAGE6_ROOT_TREE := $(BUILD)/rootfs-stage6
STAGE6_ROOT_IMAGE_UBSAN := $(BUILD)/stage6-root-ubsan.img
STAGE6_ROOT_TREE_UBSAN := $(BUILD)/rootfs-stage6-ubsan

# A bin/ directory of symlinks with the names the image scripts expect, pointing at the
# UBSan builds (and at the normal builds for components outside criterion 8).
UBSAN_BIN := $(BUILD)/bin-ubsan
UBSAN_BIN_STAMP := $(UBSAN_BIN)/.stamp

# libc-test is one binary built from several test sources (tests/sloplibc/libc-test*.c).
LIBC_TEST_SRCS  := tests/sloplibc/libc-test.c tests/sloplibc/libc-test-config.c \
                   tests/sloplibc/libc-test-ctype.c tests/sloplibc/libc-test-env.c \
                   tests/sloplibc/libc-test-file.c \
                   tests/sloplibc/libc-test-float.c tests/sloplibc/libc-test-fs.c \
                   tests/sloplibc/libc-test-inet.c tests/sloplibc/libc-test-math.c \
                   tests/sloplibc/libc-test-mtrans.c \
                   tests/sloplibc/libc-test-printf.c tests/sloplibc/libc-test-process.c \
                   tests/sloplibc/libc-test-thread.c \
                   tests/sloplibc/libc-test-fork.c \
                   tests/sloplibc/libc-test-keys.c \
                   tests/sloplibc/libc-test-pthread.c \
                   tests/sloplibc/libc-test-signal.c tests/sloplibc/libc-test-socket.c \
                   tests/sloplibc/libc-test-mman.c \
                   tests/sloplibc/libc-test-stdio.c tests/sloplibc/libc-test-string.c \
                   tests/sloplibc/libc-test-time.c tests/sloplibc/libc-test-userdb.c \
                   tests/sloplibc/libc-test-identity.c \
                   tests/sloplibc/libc-test-sandbox.c
LIBC_TEST       := $(BIN)/libc-test
LIBC_TEST_OBJS  := $(patsubst tests/%.c,$(OBJ)/tests/%.o,$(LIBC_TEST_SRCS))
LIBC_TEST_AUDIT := $(BUILD)/.audit-libc-test

LIBC_TEST_DEBUG       := $(BIN)/libc-test-debug
LIBC_TEST_DEBUG_OBJS  := $(patsubst tests/%.c,$(OBJ)/tests-debug/%.o,$(LIBC_TEST_SRCS))
LIBC_TEST_DEBUG_AUDIT := $(BUILD)/.audit-libc-test-debug

# The whole libc test suite and sloplibc, rebuilt with UBSAN_FLAGS, once with each
# allocator so the debug allocator's code is checked too.
SLOPLIBC_UBSAN_START := $(OBJ)/ubsan/sloplibc/arch/x86_64/start.o
SLOPLIBC_UBSAN_OBJS  := $(patsubst $(OBJ)/sloplibc/%,$(OBJ)/ubsan/sloplibc/%,$(SLOPLIBC_OBJS))
SLOPLIBC_UBSAN_LIB   := $(LIBDIR)/libsloplibc-ubsan.a
SLOPLIBC_UBSAN_DEBUG_MALLOC := $(OBJ)/ubsan/sloplibc/src/malloc-debug.o
SLOPLIBC_UBSAN_DEBUG_OBJS   := $(patsubst $(OBJ)/sloplibc/%,$(OBJ)/ubsan/sloplibc/%,\
                                 $(SLOPLIBC_COMMON_OBJS)) $(SLOPLIBC_UBSAN_DEBUG_MALLOC)
SLOPLIBC_UBSAN_DEBUG_LIB    := $(LIBDIR)/libsloplibc-ubsan-debug.a
LIBC_TEST_UBSAN       := $(BIN)/libc-test-ubsan
LIBC_TEST_UBSAN_OBJS  := $(patsubst tests/%.c,$(OBJ)/ubsan/tests/%.o,$(LIBC_TEST_SRCS))
LIBC_TEST_UBSAN_AUDIT := $(BUILD)/.audit-libc-test-ubsan
LIBC_TEST_UBSAN_DEBUG       := $(BIN)/libc-test-ubsan-debug
LIBC_TEST_UBSAN_DEBUG_OBJS  := $(patsubst tests/%.c,$(OBJ)/ubsan/tests-debug/%.o,\
                                 $(LIBC_TEST_SRCS))
LIBC_TEST_UBSAN_DEBUG_AUDIT := $(BUILD)/.audit-libc-test-ubsan-debug
MALLOC_DEBUG_UBSAN       := $(BIN)/malloc-debug-ubsan
MALLOC_DEBUG_UBSAN_OBJ   := $(OBJ)/ubsan/tests/sloplibc/malloc-debug.o
MALLOC_DEBUG_UBSAN_AUDIT := $(BUILD)/.audit-malloc-debug-ubsan
UBSAN_TRAP       := $(BIN)/ubsan-trap
UBSAN_TRAP_OBJ   := $(OBJ)/ubsan/tests/sloplibc/ubsan-trap.o
UBSAN_TRAP_AUDIT := $(BUILD)/.audit-ubsan-trap

MALLOC_DEBUG       := $(BIN)/malloc-debug
MALLOC_DEBUG_OBJ   := $(OBJ)/tests/sloplibc/malloc-debug.o
MALLOC_DEBUG_AUDIT := $(BUILD)/.audit-malloc-debug

# The slopcc build (Stage 8 #14i, D-145, docs/slopcc/README.md §15): sloplibc's
# start.o and libsloplibc.a (default and debug allocator) and libc-test built by
# slopcc, slopas, sloparc and slopld alone, in their own tree SLOPB beside the GCC
# build, which is unchanged. `make slopcc-libc` runs scripts/slopcc-libc.mk through
# scripts/slopcc-build.py (an empty environment whose PATH holds mkdir and those four
# tools, every command recorded and held to fixed forms, every file reproduced by a
# replay of the recorded commands). The same -I/-D/-U options as the GCC build.
# SLOPB_OPT=-O1 (14l, D-151) makes the same build with slopcc -O1 in its own tree
# build/slop-O1, with its own run tree, audit stamps and images (each name gets -O1);
# empty, the default, is the unoptimised build of 14i and 14j. SLOPB_TOOLS is the
# directory of the four tools that make it: BIN's (the GCC build), or stage 2's for
# slopcc-libc-stage2 (14m, D-152), which also sets SLOPB to a tree of its own.
SLOPB_TOOLS    ?= $(BIN)
SLOPB_OPT      ?=
ifneq ($(filter-out -O1,$(SLOPB_OPT)),)
$(error SLOPB_OPT is empty or -O1, not $(SLOPB_OPT))
endif
SLOPB          := $(abspath $(BUILD))/slop$(SLOPB_OPT)
SLOPB_OBJ      := $(SLOPB)/obj
SLOPB_STAMP    := $(SLOPB)/.built
SLOPB_CPPFLAGS := $(filter -I% -D% -U%,$(CFLAGS))
# The directories the slopcc build reads (its sources, headers and makefile); the check
# hashes them before and after the build and fails on a read anywhere else (D-145).
SLOPB_SOURCE_DIRS := sloplibc slopinit sloplog tests/sloplibc scripts
SLOPB_HEADERS  := $(sort $(wildcard sloplibc/include/*.h sloplibc/include/*/*.h \
                    sloplibc/arch/x86_64/*.h sloplibc/src/*.h slopinit/*.h sloplog/*.h \
                    tests/sloplibc/*.h))
SLOPB_SRCS     := $(sort $(wildcard sloplibc/src/*.c sloplibc/arch/x86_64/*.S)) \
                  $(LIBC_TEST_SRCS)
SLOPB_START    := $(SLOPB_OBJ)/sloplibc/arch/x86_64/start.o
SLOPB_LIBC_OBJS       := $(patsubst $(OBJ)/%,$(SLOPB_OBJ)/%,$(SLOPLIBC_OBJS))
SLOPB_LIBC_DEBUG_OBJS := $(patsubst $(OBJ)/%,$(SLOPB_OBJ)/%,$(SLOPLIBC_DEBUG_OBJS))
SLOPB_LIB             := $(SLOPB)/lib/libsloplibc.a
SLOPB_DEBUG_LIB       := $(SLOPB)/lib/libsloplibc-debug.a
SLOPB_LIBC_TEST       := $(SLOPB)/bin/libc-test
SLOPB_LIBC_TEST_OBJS  := $(patsubst tests/%.c,$(SLOPB_OBJ)/tests/%.o,$(LIBC_TEST_SRCS))
SLOPB_LIBC_TEST_DEBUG := $(SLOPB)/bin/libc-test-debug
SLOPB_LIBC_TEST_DEBUG_OBJS := $(patsubst tests/%.c,$(SLOPB_OBJ)/tests-debug/%.o,\
                                $(LIBC_TEST_SRCS))
SLOPB_AUDITS   := $(BUILD)/.audit-slopb$(SLOPB_OPT)-libc-test \
                  $(BUILD)/.audit-slopb$(SLOPB_OPT)-libc-test-debug
# Run first by every target that uses SLOPB's files: they must still be the checked ones.
SLOPB_VERIFY   := $(PYTHON) scripts/slopcc-build.py verify $(SLOPB) --name slopcc-libc
# 14j (D-149, README §17): every other C component and the C test programs of their
# suites in the same build, run by the same scripts/slopcc-build.py from
# scripts/slopcc-libc.mk; each object from the source and with the -I/-D options of the
# GCC build's object of the same path (the UBSan builds since 14k, below). $(call slopb,X) maps
# the GCC build's objects and archives to the slopcc build's. Leave the literal
# $(SLOPB) for the inner make: expanding every prefix in this one shell argument
# can exceed Linux's MAX_ARG_STRLEN. Single quotes below keep it out of the shell.
slopb = $(patsubst $(LIBDIR)/%,$$(SLOPB)/lib/%,$(patsubst $(OBJ)/%,$$(SLOPB)/obj/%,$(1)))
SLOPB_COMPONENT_DIRS := slopcrypto/src tests/slopcrypto slopuser tests/slopuser tests/login \
                        slophello slopfetch tests/stage6 slopinit sloplog tests/sloplog tests/slopinit slopbox \
                        tests/slopbox slopgfx tests/slopgfx slopnet tests/slopnet slopsh \
                        tests/slopsh
# 14j (D-149): the components' sources, the headers their -I options reach and their
# test programs' sources (the directories the recorded commands read: every source's
# directory and every -I directory, by top directory; slopcrypto for src/ and
# include/). The driver copies them for its replay, so one left out fails the replay.
SLOPB_SOURCE_DIRS += slophello slopfetch slopcrypto slopuser slopbox slopgfx slopnet slopsh \
                     tests/slopcrypto tests/slopuser tests/login tests/stage6 tests/slopinit \
                     tests/sloplog tests/slopbox tests/slopgfx tests/slopnet tests/slopsh
SLOPB_HEADERS  += $(sort $(foreach d,$(SLOPB_COMPONENT_DIRS) slopcrypto/include,$(wildcard $(d)/*.h)))
SLOPB_SRCS     += $(sort $(foreach d,$(SLOPB_COMPONENT_DIRS),$(wildcard $(d)/*.c))) \
                  tests/sloplibc/resolv-test.c tests/sloplibc/thread-fault.c
SLOPB_CRYPTO_LIB := $(SLOPB)/lib/libslopcrypto.a
# The C test programs the GCC build builds only with UBSan traps (slopnet-parser-test,
# resolv-test) were built here from plain objects of the same sources until 14k (D-149
# choice 3); since 14k they are the GCC build's UBSan programs, as below (D-150).
# The programs of the 14j part, by name (each has a GCC-built twin with the stamp
# $(BUILD)/.audit-NAME; thread-fault has the twin without a stamp), and for each its link
# inputs: the GCC build's in its order, mapped by slopb. Recursive
# variables: the GCC build's lists are defined further down.
SLOPB_COMPONENT_PROGRAMS := slophello slopfetch slopcrypto-test slopuser slopuser-test getty login \
    login-tty-survivor passwd passwd-test passwd-lock-probe slopuser-auth-test stage6-disk-test stage6-journal-record \
    stage6-crash-writer slopinit slopctl sloplogd sloplog journal-test ratelimit-test \
    journal-fuzz journal-fuzz-debug slopinit-test logfwd-test slopinit-selftest \
    slopinit-test-service slopbox slopbox-guard-test slopbox-ps-race-test \
    slopbox-find-race-test slopgfx slopgfx-test slopnet slopnet-parser-test resolv-test \
    slopsh slopsh-fault-test thread-fault
SLOPB_SL  = $(SLOPLIBC_START) $(SLOPLIBC_LIB)
SLOPB_CSL = $(SLOPCRYPTO_LIB) $(SLOPB_SL)
SLOPB_LINK_slophello = $(SLOPHELLO_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopfetch = $(SLOPFETCH_OBJS) $(SLOPB_SL)
SLOPB_LINK_slopcrypto_test = $(SLOPCRYPTO_TEST_OBJ) $(SLOPB_CSL)
SLOPB_LINK_slopuser = $(SLOPUSER_OBJS) $(SLOPB_CSL)
SLOPB_LINK_slopuser_test = $(SLOPUSER_TEST_OBJS) $(SLOPB_CSL)
SLOPB_LINK_getty = $(GETTY_OBJS) $(SLOPB_CSL)
SLOPB_LINK_login = $(LOGIN_OBJS) $(SLOPB_CSL)
SLOPB_LINK_login_tty_survivor = $(LOGIN_SURVIVOR_OBJ) $(SLOPB_SL)
SLOPB_LINK_passwd = $(PASSWD_OBJS) $(SLOPB_CSL)
SLOPB_LINK_passwd_test = $(PASSWD_TEST_OBJS) $(SLOPB_CSL)
SLOPB_LINK_passwd_lock_probe = $(PASSWD_LOCK_PROBE_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopuser_auth_test = $(SLOPUSER_AUTH_TEST_OBJ) $(SLOPUSER_AUTH_OBJ) \
                                $(SLOPUSER_ATTEMPTS_OBJ) $(SLOPB_CSL)
SLOPB_LINK_stage6_disk_test = $(STAGE6_DISK_TEST_OBJ) $(SLOPB_SL)
SLOPB_LINK_stage6_journal_record = $(STAGE6_JOURNAL_RECORD_OBJ) $(SLOPB_SL)
SLOPB_LINK_stage6_crash_writer = $(STAGE6_CRASH_WRITER_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopinit = $(SLOPINIT_OBJS) $(SLOPB_SL)
SLOPB_LINK_slopctl = $(SLOPCTL_OBJ) $(SLOPB_SL)
SLOPB_LINK_sloplogd = $(SLOPLOGD_OBJ) $(SLOPB_SL)
SLOPB_LINK_sloplog = $(SLOPLOG_OBJ) $(SLOPB_SL)
SLOPB_LINK_journal_test = $(JOURNAL_TEST_OBJ) $(JOURNAL_TEST_IMPL) $(SLOPB_SL)
SLOPB_LINK_ratelimit_test = $(RATELIMIT_TEST_OBJS) $(SLOPB_SL)
SLOPB_LINK_journal_fuzz = $(JOURNAL_FUZZ_OBJ) $(JOURNAL_TEST_IMPL) $(SLOPB_SL)
SLOPB_LINK_journal_fuzz_debug = $(JOURNAL_FUZZ_DEBUG_OBJ) $(JOURNAL_FUZZ_DEBUG_IMPL) \
                                $(SLOPLIBC_START) $(SLOPLIBC_DEBUG_LIB)
SLOPB_LINK_slopinit_test = $(SLOPINIT_TEST_OBJS) $(SLOPB_SL)
SLOPB_LINK_logfwd_test = $(LOGFWD_TEST_OBJ) $(LOGFWD_TEST_IMPL) $(OBJ)/slopinit/util.o \
                         $(OBJ)/slopinit/supervise.o $(OBJ)/slopinit/service.o $(SLOPB_SL)
SLOPB_LINK_slopinit_selftest = $(SLOPINIT_SELFTEST_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopinit_test_service = $(SLOPINIT_SERVICE_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopbox = $(SLOPBOX_OBJS) $(SLOPB_SL)
SLOPB_LINK_slopbox_guard_test = $(SLOPBOX_GUARD_TEST_OBJ) $(OBJ)/slopbox/common.o $(SLOPB_SL)
SLOPB_LINK_slopbox_ps_race_test = $(SLOPBOX_PS_RACE_TEST_OBJ) $(OBJ)/slopbox/proc.o \
                                  $(OBJ)/slopbox/common.o $(SLOPB_SL)
SLOPB_LINK_slopbox_find_race_test = $(SLOPBOX_FIND_RACE_TEST_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopgfx = $(SLOPGFX_OBJS) $(SLOPB_CSL)
SLOPB_LINK_slopgfx_test = $(SLOPGFX_TEST_OBJ) $(SLOPUSER_AUTH_OBJ) $(SLOPCRYPTO_LIB) \
                          $(OBJ)/slopgfx/draw.o $(OBJ)/slopgfx/font.o \
                          $(OBJ)/slopgfx/hold.o $(OBJ)/slopgfx/image.o $(SLOPB_SL)
SLOPB_LINK_slopnet = $(SLOPNET_OBJS) $(SLOPB_SL)
SLOPB_LINK_slopnet_parser_test = $(SLOPNET_PARSER_TEST_OBJS) $(SLOPB_USL)
SLOPB_LINK_resolv_test = $(RESOLV_TEST_OBJ) $(SLOPB_USL)
SLOPB_LINK_slopsh = $(SLOPSH_OBJS) $(SLOPB_SL)
SLOPB_LINK_slopsh_fault_test = $(SLOPSH_OBJS) $(SLOPSH_FAULT_OBJ) $(SLOPB_SL)
SLOPB_LINK_thread_fault = $(OBJ)/tests/sloplibc/thread-fault.o $(SLOPB_SL)
# The symbols a link wraps (slopld's --wrap=NAME, which the slopld form of slopcc-build.py
# takes since 14i's D-145 choice 4): those the GCC links of these two programs wrap.
SLOPB_WRAP_slopsh_fault_test := close sh_dup setsid fork
SLOPB_WRAP_thread_fault := slop_thread_clone free read
# 14k (D-150, README §16): the UBSan builds of sloplibc and of the components in the same
# build. Each UBSan object of the GCC build again, from the same source with the same
# -I/-D options and the project's UBSAN_FLAGS on slopcc's -S form (the only place
# slopcc-build.py takes them); each UBSan archive and program linked from them as the
# GCC build links its own, under the same names. Not built (D-150): the UBSan builds and
# fuzzers of slopcc, slopas, slopld and sloparc themselves (14j builds none of the
# toolchain), the Rust programs linked with the UBSan libraries, malloc-test-ubsan and
# malloc-test-ubsan-debug.
SLOPB_SRCS     += tests/sloplibc/ubsan-trap.c tests/sloplibc/malloc-debug.c
SLOPB_UBSAN_START     := $(SLOPB_OBJ)/ubsan/sloplibc/arch/x86_64/start.o
SLOPB_UBSAN_LIBS      := $(SLOPB)/lib/libsloplibc-ubsan.a $(SLOPB)/lib/libsloplibc-ubsan-debug.a \
                         $(SLOPB)/lib/libslopcrypto-ubsan.a
SLOPB_UBSAN_PROGRAMS  := libc-test-ubsan libc-test-ubsan-debug malloc-debug-ubsan ubsan-trap \
    slopcrypto-test-ubsan ratelimit-test-ubsan journal-fuzz-ubsan slopgfx-ubsan \
    slopgfx-test-ubsan slopsh-ubsan slopsh-fault-test-ubsan slopinit-ubsan slopctl-ubsan \
    sloplogd-ubsan slopbox-ubsan slopuser-ubsan slopuser-test-ubsan login-ubsan \
    passwd-ubsan passwd-test-ubsan
SLOPB_USL  = $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
SLOPB_UDSL = $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_DEBUG_LIB)
SLOPB_UCSL = $(SLOPCRYPTO_UBSAN_LIB) $(SLOPB_USL)
SLOPB_LINK_libc_test_ubsan = $(LIBC_TEST_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_libc_test_ubsan_debug = $(LIBC_TEST_UBSAN_DEBUG_OBJS) $(SLOPB_UDSL)
SLOPB_LINK_malloc_debug_ubsan = $(MALLOC_DEBUG_UBSAN_OBJ) $(SLOPB_UDSL)
SLOPB_LINK_ubsan_trap = $(UBSAN_TRAP_OBJ) $(SLOPB_USL)
SLOPB_LINK_slopcrypto_test_ubsan = $(SLOPCRYPTO_TEST_UBSAN_OBJ) $(SLOPB_UCSL)
SLOPB_LINK_ratelimit_test_ubsan = $(RATELIMIT_TEST_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_journal_fuzz_ubsan = $(JOURNAL_FUZZ_UBSAN_OBJ) $(JOURNAL_FUZZ_UBSAN_IMPL) $(SLOPB_USL)
SLOPB_LINK_slopgfx_ubsan = $(SLOPGFX_UBSAN_OBJS) $(SLOPB_UCSL)
SLOPB_LINK_slopgfx_test_ubsan = $(SLOPGFX_TEST_UBSAN_OBJS) $(OBJ)/ubsan/slopuser/auth.o $(SLOPB_UCSL)
SLOPB_LINK_slopsh_ubsan = $(SLOPSH_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_slopsh_fault_test_ubsan = $(SLOPSH_UBSAN_OBJS) $(SLOPSH_UBSAN_FAULT_OBJ) $(SLOPB_USL)
SLOPB_LINK_slopinit_ubsan = $(SLOPINIT_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_slopctl_ubsan = $(SLOPCTL_UBSAN_OBJ) $(SLOPB_USL)
SLOPB_LINK_sloplogd_ubsan = $(SLOPLOGD_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_slopbox_ubsan = $(SLOPBOX_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_slopuser_ubsan = $(SLOPUSER_UBSAN_OBJS) $(SLOPB_UCSL)
SLOPB_LINK_slopuser_test_ubsan = $(SLOPUSER_TEST_UBSAN_OBJS) $(SLOPB_UCSL)
SLOPB_LINK_login_ubsan = $(LOGIN_UBSAN_OBJS) $(SLOPB_UCSL)
SLOPB_LINK_passwd_ubsan = $(PASSWD_UBSAN_OBJS) $(SLOPB_UCSL)
SLOPB_LINK_passwd_test_ubsan = $(PASSWD_TEST_UBSAN_OBJS) $(SLOPB_UCSL)
SLOPB_WRAP_slopsh_fault_test_ubsan := close sh_dup setsid fork
SLOPB_WRAP_libc_test_ubsan := free
SLOPB_WRAP_libc_test_ubsan_debug := free
SLOPB_ALL_PROGRAMS = $(SLOPB_COMPONENT_PROGRAMS) $(SLOPB_UBSAN_PROGRAMS)
slopb_var = SLOPB_LINK_$(subst -,_,$(1))
# What slopcc-libc.mk gets for the components: the programs, each one's inputs, the
# objects of libslopcrypto.a; for 14k the objects of the UBSan archives and UBSAN_FLAGS.
SLOPB_COMPONENT_VARS = SLOPB_PROGRAMS="$(SLOPB_ALL_PROGRAMS)" \
    SLOPB_CRYPTO_OBJS='$(call slopb,$(SLOPCRYPTO_OBJS))' \
    $(foreach p,$(SLOPB_ALL_PROGRAMS),$(call slopb_var,$(p))='$(call slopb,$($(call slopb_var,$(p))))') \
    $(foreach p,$(subst -,_,$(SLOPB_ALL_PROGRAMS)),$(if $(SLOPB_WRAP_$(p)),SLOPB_WRAP_$(p)="$(SLOPB_WRAP_$(p))")) \
    SLOPB_UBSAN_FLAGS="$(UBSAN_FLAGS)" \
    SLOPB_LIBC_UBSAN_OBJS='$(call slopb,$(SLOPLIBC_UBSAN_OBJS))' \
    SLOPB_LIBC_UBSAN_DEBUG_OBJS='$(call slopb,$(SLOPLIBC_UBSAN_DEBUG_OBJS))' \
    SLOPB_CRYPTO_UBSAN_OBJS='$(call slopb,$(SLOPCRYPTO_UBSAN_OBJS))'
SLOPB_AUDITS   += $(addprefix $(BUILD)/.audit-slopb$(SLOPB_OPT)-,$(SLOPB_ALL_PROGRAMS))
SLOPB_ACCOUNT_AUDITS := $(addprefix $(BUILD)/.audit-slopb$(SLOPB_OPT)-,slopuser login passwd \
                          slopuser-ubsan login-ubsan passwd-ubsan)
# Where the components' suites run: BUILD for them, whose bin/, lib/ and obj/ are links
# into SLOPB. The suites write their reports, logs and work files below their BUILD;
# below SLOPB they would be files the replay does not make, and verify would fail.
SLOPB_RUN      := $(abspath $(BUILD))/slop$(SLOPB_OPT)-run
SLOPB_RUN_SETUP = $(SLOPB_VERIFY) && mkdir -p $(SLOPB_RUN) && \
                  ln -sfn $(SLOPB)/bin $(SLOPB_RUN)/bin && \
                  ln -sfn $(SLOPB)/lib $(SLOPB_RUN)/lib && \
                  ln -sfn $(SLOPB)/obj $(SLOPB_RUN)/obj
SLOPCC_LIBC_TEST_INITRAMFS       := $(BUILD)/slopcc$(SLOPB_OPT)-libc-test-initramfs.cpio
SLOPCC_LIBC_TEST_DEBUG_INITRAMFS := $(BUILD)/slopcc$(SLOPB_OPT)-libc-test-debug-initramfs.cpio
# The images of the components' QEMU suites (14j, D-149). They must be defined before
# the run-* rules: make expands a rule's prerequisites when it reads the rule
# (run-test-images-test checks it).
SLOPCC_INITRAMFS          := $(BUILD)/slopcc$(SLOPB_OPT)-initramfs.cpio
SLOPCC_SLOPINIT_INITRAMFS := $(BUILD)/slopcc$(SLOPB_OPT)-slopinit-initramfs.cpio
SLOPCC_LOGIN_INITRAMFS    := $(BUILD)/slopcc$(SLOPB_OPT)-login-initramfs.cpio
SLOPCC_SLOPNET_INITRAMFS  := $(BUILD)/slopcc$(SLOPB_OPT)-slopnet-initramfs.cpio
SLOPCC_STAGE6_ROOT_IMAGE  := $(BUILD)/slopcc$(SLOPB_OPT)-stage6-root.img
# The images of the UBSan QEMU suites of the slopcc build (14k, D-150), made as the GCC
# build's UBSan images are, from SLOPB_UBSAN_BIN (links to build/slop/bin: the UBSan
# builds under the names the image scripts expect, the plain builds for the rest).
SLOPB_UBSAN_BIN       := $(BUILD)/slop$(SLOPB_OPT)-bin-ubsan
SLOPB_UBSAN_BIN_STAMP := $(SLOPB_UBSAN_BIN)/.stamp
SLOPCC_LIBC_TEST_UBSAN_INITRAMFS := $(BUILD)/slopcc$(SLOPB_OPT)-libc-test-ubsan-initramfs.cpio
SLOPCC_SLOPINIT_UBSAN_INITRAMFS  := $(BUILD)/slopcc$(SLOPB_OPT)-slopinit-ubsan-initramfs.cpio
SLOPCC_LOGIN_UBSAN_INITRAMFS     := $(BUILD)/slopcc$(SLOPB_OPT)-login-ubsan-initramfs.cpio
SLOPCC_STAGE6_ROOT_IMAGE_UBSAN   := $(BUILD)/slopcc$(SLOPB_OPT)-stage6-root-ubsan.img

# Allocator scaling and differential tests (D-121): malloc.c rebuilt with the test-only
# instrumentation (-DSLOP_MALLOC_TEST=1) for each of the four library variants and linked
# ahead of that library, so the libraries themselves never contain it.
MALLOC_TEST_IMPLS := $(OBJ)/malloc-test/malloc.o $(OBJ)/malloc-test/malloc-debug.o \
                     $(OBJ)/malloc-test/malloc-ubsan.o $(OBJ)/malloc-test/malloc-ubsan-debug.o
MALLOC_TEST_OBJS  := $(foreach d,tests tests-debug ubsan/tests ubsan/tests-debug,\
                       $(OBJ)/$(d)/sloplibc/malloc-test.o $(OBJ)/$(d)/sloplibc/malloc-test-probe.o)
MALLOC_TEST_AUDITS := $(BUILD)/.audit-malloc-test $(BUILD)/.audit-malloc-test-debug \
                      $(BUILD)/.audit-malloc-test-ubsan $(BUILD)/.audit-malloc-test-ubsan-debug \
                      $(BUILD)/.audit-malloc-scale-rust

INITRAMFS            := $(BUILD)/slopinux-initramfs.cpio
SLOPINIT_INITRAMFS   := $(BUILD)/slopinit-initramfs.cpio
ROOTFS_SLOPINIT      := $(BUILD)/rootfs-slopinit
SLOPINIT_REBOOT_INITRAMFS := $(BUILD)/slopinit-reboot-initramfs.cpio
ROOTFS_SLOPINIT_REBOOT    := $(BUILD)/rootfs-slopinit-reboot
SLOPINIT_SIGTERM_INITRAMFS := $(BUILD)/slopinit-sigterm-initramfs.cpio
ROOTFS_SLOPINIT_SIGTERM    := $(BUILD)/rootfs-slopinit-sigterm
SLOPINIT_SIGINT_INITRAMFS := $(BUILD)/slopinit-sigint-initramfs.cpio
ROOTFS_SLOPINIT_SIGINT    := $(BUILD)/rootfs-slopinit-sigint
SLOPINIT_NOLOG_INITRAMFS := $(BUILD)/slopinit-nolog-initramfs.cpio
ROOTFS_SLOPINIT_NOLOG    := $(BUILD)/rootfs-slopinit-nolog
SLOPINIT_CONFIG      := config/slop/services
SLOPINIT_NOLOG_CONFIG := config/slop/services-nolog
# Network-enabled development image; the plain shell archive remains kernel-independent.
RUN_INITRAMFS       := $(BUILD)/run-initramfs.cpio
# The backend for `make run-vga`; empty keeps the serial-only boot.
QEMU_DISPLAY        ?= gtk
RUN_CONFIG          := config/slop/services-run
RUN_OVERLAY         := config/slop/run
SLOPSH_INITRAMFS     := $(BUILD)/slopsh-initramfs.cpio
ROOTFS_SLOPSH        := $(BUILD)/rootfs-slopsh
SLOPSH_CONFIG        := config/slop/services-shell
LOGIN_INITRAMFS      := $(BUILD)/login-initramfs.cpio
ROOTFS_LOGIN         := $(BUILD)/rootfs-login
LOGIN_CONFIG         := config/slop/services-login
LOGIN_OVERLAY        := config/slop/login-overlay
LOGIN_SURVIVOR_INITRAMFS := $(BUILD)/login-survivor-initramfs.cpio
ROOTFS_LOGIN_SURVIVOR    := $(BUILD)/rootfs-login-survivor
PASSWD_LOCK_INITRAMFS := $(BUILD)/passwd-lock-initramfs.cpio
ROOTFS_PASSWD_LOCK   := $(BUILD)/rootfs-passwd-lock
VGA_INITRAMFS        := $(BUILD)/vga-initramfs.cpio
ROOTFS_VGA           := $(BUILD)/rootfs-vga
VGA_CONFIG           := config/slop/services-vga
VGA_LOGIN_INITRAMFS  := $(BUILD)/vga-login-initramfs.cpio
ROOTFS_VGA_LOGIN     := $(BUILD)/rootfs-vga-login
VGA_LOGIN_CONFIG     := config/slop/services-vga-login
SLOPINIT_UBSAN_INITRAMFS := $(BUILD)/slopinit-ubsan-initramfs.cpio
ROOTFS_SLOPINIT_UBSAN    := $(BUILD)/rootfs-slopinit-ubsan
LOGIN_UBSAN_INITRAMFS    := $(BUILD)/login-ubsan-initramfs.cpio
ROOTFS_LOGIN_UBSAN       := $(BUILD)/rootfs-login-ubsan
# Stage 6 #4 test identity database and root-only probe file.
SLOPINIT_IDENTITY    := tests/slopinit/passwd tests/slopinit/group \
                        tests/slopinit/root-only
# Stage 9 #7: slopinit with slopnet, a virtio card driver from KERNEL's own modules
# (D-071) and the network selftest.
SLOPNET_INITRAMFS    := $(BUILD)/slopnet-initramfs.cpio
ROOTFS_SLOPNET       := $(BUILD)/rootfs-slopnet
SLOPNET_CONFIG       := config/slop/services-net
SLOPNET_GUEST        := tests/slopnet/guest
# Criterion 7: the same image, but eth0 is configured by `slopnet dhcp`.
SLOPNET_DHCP_INITRAMFS := $(BUILD)/slopnet-dhcp-initramfs.cpio
ROOTFS_SLOPNET_DHCP    := $(BUILD)/rootfs-slopnet-dhcp
SLOPNET_DHCP_CONFIG    := config/slop/services-net-dhcp
NET_MODULES          := virtio_pci virtio_net
NET_KMODS            := $(BUILD)/kmods-net
# Display workstream: QEMU's bochs-drm framebuffer driver from the booting kernel.
GPU_KMODS            := $(BUILD)/kmods-gpu
GPU_MODULES          := bochs i8042 atkbd evdev psmouse
GFX_INITRAMFS        := $(BUILD)/gfx-initramfs.cpio
ROOTFS_GFX           := $(BUILD)/rootfs-gfx
GFX_CONFIG           := config/slop/services-gfx
GFX_OVERLAY          := config/slop/gfx
LIBC_TEST_INITRAMFS  := $(BUILD)/sloplibc-test-initramfs.cpio
ROOTFS_TEST          := $(BUILD)/rootfs-libc-test
LIBC_TEST_UBSAN_INITRAMFS := $(BUILD)/sloplibc-test-ubsan-initramfs.cpio
ROOTFS_TEST_UBSAN         := $(BUILD)/rootfs-libc-test-ubsan

.PHONY: all check check-env toolchain-check audit-slophello slophello-test \
        slopfetch slopfetch-test audit-slopfetch slopnet slopnet-test \
        slopnet-parser-test slopnet-unit slopnet-fuzz resolv-test resolv-unit resolv-fuzz \
        resolv-host-test \
        libc-test-run libc-test-debug libc-test-ubsan libc-test-ubsan-debug \
        malloc-debug-ubsan ubsan-trap ubsan-trap-run \
        malloc-debug malloc-debug-run malloc-test malloc-test-run analyze analyze-test mkcpio-test initramfs-deps-test object-deps-test run-test-images-test run-tests-order-test component-limits-test component-selectors-test slopsh-spam-path-test slopsh-left-out-test hostcaps-test decisions-check decisions-check-test httpfixture-test \
        slopinit slopctl sloplogd sloplog journal-test ratelimit-test journal-fuzz \
        journal-fuzz-run \
        slopinit-test slopinit-selftest \
        slopinit-test-service slopbox slopbox-test slopbox-guard-test slopbox-ps-race-test \
        slopbox-find-race-test run-test-slopbox-find-race \
        slopgfx slopgfx-ubsan slopgfx-test slopgfx-test-run \
        slopgfx-test-ubsan-run \
        slopsh slopsh-test slopsh-ubsan slopsh-test-ubsan slopsh-fuzz slopsh-bench \
        slopcrypto-test slopcrypto-test-ubsan slopcrypto-test-run \
        slopuser slopuser-test slopuser-test-run getty login passwd \
        slopinit-ubsan slopctl-ubsan sloplogd-ubsan slopbox-ubsan slopuser-ubsan \
        slopuser-test-ubsan login-ubsan passwd-ubsan passwd-test-ubsan ubsan-components \
        slopbox-test-ubsan slopuser-test-ubsan-run passwd-test-ubsan-run sloplog-test-ubsan \
        slopuser-auth-test-run passwd-test-run \
        passwd-lock-probe passwd-lock-initramfs \
        userdb-fuzz \
        logfwd-test logfwd-test-run \
        slopinit-initramfs slopinit-initramfs-test slopinit-reboot-initramfs \
        slopinit-sigterm-initramfs slopinit-sigint-initramfs \
        slopinit-nolog-initramfs slopsh-initramfs login-initramfs login-initramfs-test \
        vga-initramfs vga-login-initramfs vga-login-initramfs-test gfx-initramfs \
        slopinit-ubsan-initramfs login-ubsan-initramfs slopnet-initramfs \
        slopnet-dhcp-initramfs \
        slopinit-test-run sloplog-test \
        initramfs initramfs-test libc-test-initramfs libc-test-ubsan-initramfs \
        repro-check run run-vga run-vga-login run-gfx run-login run-login-ubsan run-slophello run-slopsh run-test run-test-libc \
        run-test-libc-ubsan console-image-test \
        login-tty-survivor login-survivor-initramfs run-login-survivor \
        run-test-slopinit run-test-slopinit-reboot run-test-slopinit-sigterm \
        run-test-slopinit-sigint run-test-slopinit-nolog run-test-slopsh run-test-vga run-test-vga-shell run-test-gfx run-test-login run-test-login-termios run-test-passwd-lock run-tests \
        run-test-slopinit-ubsan run-test-login-ubsan run-test-stage6-system-ubsan \
        run-test-slopnet run-test-slopnet-dhcp \
        run-qemu-test stage6-disk-test stage6-disk-image run-test-stage6-disk \
        stage6-journal-record stage6-crash-writer run-test-stage6-crash \
        stage6-root-image stage6-root-image-ubsan run-test-stage6-system \
        run-test-userdb-recovery \
        math-consts-check clean \
        rust-test rust-test-run rust-test-initramfs run-test-rust elf-audit-test \
        spam-unit-run spam-fuzz-run spam-unit-initramfs run-test-spam-unit \
        slopcc slopcc-test slopcc-diff slopcc-fuzz slopcc-parse-test slopcc-parse \
        slopcc-parse-fuzz slopcc-sema-test slopcc-sema slopcc-sema-diff slopcc-sema-fuzz \
        slopcc-codegen-test slopcc-codegen-fuzz slopcc-codegen-fuzz-opt slopcc-codegen-sources \
        slopcc-opt-test slopcc-opt-suites qemu-insn-count qemu-insn-count-check \
        qemu-insn-count-test slopcc-stage2 slopcc-opt-gain slopcc-stage3 slopcc-selfhost \
        slopcc-selfhost-compare-test slopcc-libc-stage2 slopcc-stage2-suites \
        slopcc-stage2-opt-suites \
        slopcc-run-test slopcc-float-consts slopcc-abi-matrix slopcc-libc-math \
        slopas slopas-test slopas-diff slopas-fuzz \
        slopld-diff slopld-test sloparc-test slopld-fuzz slopcc-cc-test \
        slopcc-libc slopcc-libc-test slopcc-libc-compare \
        slopcc-build-check-test slopcc-packages-test slopcc-libc-compare-test slopcc-libc-repro \
        slopcc-libc-initramfs run-test-libc-slopcc run-test-libc-slopcc-debug \
        slopcc-components slopcc-components-test slopcc-components-images \
        slopcc-libc-opt slopcc-slopsh-opt-test \
        slophello-test-slopcc slopfetch-test-slopcc thread-fault-test-slopcc \
        slopbox-test-slopcc slopsh-test-slopcc sloplog-test-slopcc \
        slopinit-test-slopcc logfwd-test-slopcc journal-fuzz-slopcc slopcrypto-test-slopcc \
        slopuser-test-slopcc slopuser-auth-test-slopcc passwd-test-slopcc \
        slopnet-test-slopcc slopnet-unit-slopcc slopnet-fuzz-slopcc resolv-unit-slopcc \
        resolv-fuzz-slopcc resolv-host-test-slopcc slopgfx-test-slopcc run-test-slopcc \
        run-test-slopinit-slopcc run-login-slopcc run-test-login-slopcc \
        run-test-slopnet-slopcc run-test-stage6-system-slopcc \
        slopcc-components-ubsan-test ubsan-trap-slopcc libc-test-ubsan-slopcc \
        slopcc-components-ubsan-images run-test-libc-ubsan-slopcc \
        run-test-slopinit-ubsan-slopcc run-login-ubsan-slopcc run-test-login-ubsan-slopcc \
        run-test-stage6-system-ubsan-slopcc \
        malloc-debug-ubsan-slopcc sloplog-test-ubsan-slopcc slopbox-test-ubsan-slopcc \
        slopsh-test-ubsan-slopcc slopuser-test-ubsan-slopcc passwd-test-ubsan-slopcc \
        slopuser-auth-test-ubsan-slopcc slopcrypto-test-ubsan-slopcc \
        journal-fuzz-ubsan-slopcc slopgfx-test-ubsan-slopcc slopsh-fuzz-ubsan-slopcc \
        userdb-fuzz-ubsan-slopcc config-fuzz-ubsan-slopcc \
        slopcc-ubsan-test slopcc-ubsan-fuzz slopcc-ubsan-sources \
        slopcc-ubsan-libc

all: $(SLOPHELLO) $(SLOPHELLO_AUDIT) $(SLOPFETCH) $(SLOPFETCH_AUDIT) $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) \
     $(SLOPLOGD_AUDIT) $(SLOPLOG_AUDIT) $(JOURNAL_TEST_AUDIT) \
     $(RATELIMIT_TEST_AUDIT) $(RATELIMIT_TEST_UBSAN_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
     $(SLOPGFX_AUDIT) $(SLOPGFX_TEST_AUDIT) $(SLOPNET_AUDIT) \
     $(SLOPCRYPTO_TEST_AUDIT) $(SLOPCRYPTO_TEST_UBSAN_AUDIT) \
     $(SLOPUSER_AUDIT) $(SLOPUSER_TEST_AUDIT) $(GETTY_AUDIT) $(LOGIN_AUDIT) \
     $(LOGIN_SURVIVOR_AUDIT) \
     $(PASSWD_AUDIT) $(PASSWD_TEST_AUDIT) $(SLOPUSER_AUTH_TEST_AUDIT) \
     $(PASSWD_LOCK_PROBE_AUDIT) \
     $(STAGE6_DISK_TEST_AUDIT) $(UBSAN_COMPONENT_AUDITS) $(RUST_TEST_AUDIT) \
     $(BUILD)/.audit-spam-unit $(BUILD)/.audit-spam-fuzz $(BUILD)/.audit-spam-codec $(BUILD)/.audit-spam-package $(BUILD)/.audit-spam $(BUILD)/.audit-spam-core-fixture $(BUILD)/.audit-spam-repo-fixture $(BUILD)/.audit-spam-fault $(BUILD)/.audit-spam-core-selftest $(BUILD)/.audit-spam-repo-selftest $(BUILD)/.audit-spam-publish-selftest $(BUILD)/.audit-spam-http-test $(BUILD)/.audit-spam-http-selftest $(BUILD)/.audit-spam-https-selftest $(BUILD)/.audit-spam-https-test $(BUILD)/.audit-spam-https-test-ubsan \
     $(BUILD)/.audit-sloptls-test $(BUILD)/.audit-sloptls-test-ubsan $(BUILD)/.audit-sloptls-fuzz \
     $(BUILD)/.audit-sloptls-trace $(BUILD)/.audit-sloptls-trace-ubsan $(BUILD)/.audit-sloptls-loopback \
     $(BUILD)/.audit-spam-sandbox-test $(BUILD)/.audit-spam-sandbox-selftest $(SANDBOX_PROBE_AUDIT) $(BUILD)/.audit-spam-archive \
     $(BUILD)/.audit-spam-build-fixture $(BUILD)/.audit-spam-build-selftest \
     $(SLOPCC_AUDITS) $(SLOPAS_AUDITS)

# ---------------------------------------------------------------------------
# sloplibc

$(OBJ)/sloplibc/%.o: sloplibc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-sloplibc-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(OBJ)/sloplibc/%.o: sloplibc/%.S
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-sloplibc-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(SLOPLIBC_LIB): $(SLOPLIBC_OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(BUILD_STEP) $(LOGS)/archive-libsloplibc.log \
	    $(AR) rcs $@ $(SLOPLIBC_OBJS)

$(SLOPLIBC_DEBUG_MALLOC): sloplibc/src/malloc.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-malloc-debug.o.log \
	    $(CC) $(CFLAGS) -DSLOP_MALLOC_DEBUG=1 -c -o $@ $<

$(SLOPLIBC_DEBUG_LIB): $(SLOPLIBC_DEBUG_OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(BUILD_STEP) $(LOGS)/archive-libsloplibc-debug.log \
	    $(AR) rcs $@ $(SLOPLIBC_DEBUG_OBJS)

# ---------------------------------------------------------------------------
# Rust (Stage 8 #1, D-065). The sloplibc crate is the Rust interface to the C library;
# every Rust program links it, sloplibc's start.o and libsloplibc.a, and writes a linker
# map that the audit reads. `make clippy` checks every Rust crate.

$(SLOPLIBC_RLIB): $(wildcard sloplibc/rust/*.rs)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@$(BUILD_STEP) $(LOGS)/rustc-sloplibc.log \
	    $(RUSTC) $(RUSTFLAGS) --crate-type rlib --crate-name sloplibc \
	    --out-dir $(dir $@) --emit=link,dep-info=$(RUST_DEPS)/sloplibc.d \
	    sloplibc/rust/lib.rs

# $(1): binary name, $(2): crate root, $(3): further rlibs it links (each also given
# to rustc with --extern NAME=PATH, NAME taken from the file name libNAME.rlib).
# $(4): additional C archives, linked before sloplibc (for example slopcrypto).
# $(5), $(6): sloplibc's start object and archive (default: the normal build; a UBSan
# test variant passes the UBSan-trap ones, which ubsan-trap-test.sh requires).
# $(7): the Rust crate name (default: $(1) with '-' as '_'). A variant built from the
# same crate root keeps that crate's name: the name is part of every mangled symbol,
# and one containing "ubsan" reads as a sanitizer runtime to ubsan-trap-test.sh.
define RUST_PROGRAM
$(BIN)/$(1): $(2) $(SLOPLIBC_RLIB) $(or $(5),$(SLOPLIBC_START)) $(or $(6),$(SLOPLIBC_LIB)) $(3) $(4)
	@mkdir -p $$(dir $$@) $(RUST_DEPS) $(OBJ)/rust/$(1)
	@$$(BUILD_STEP) $$(LOGS)/rustc-$(1).log \
	    $$(RUSTC) $$(RUSTFLAGS) $$(RUSTLINK) --crate-type bin \
	    --crate-name $(or $(7),$(subst -,_,$(1))) -L dependency=$(LIBDIR) --extern sloplibc=$(SLOPLIBC_RLIB) \
	    $(foreach lib,$(3),--extern $(patsubst lib%.rlib,%,$(notdir $(lib)))=$(lib)) \
	    --out-dir $(OBJ)/rust/$(1) \
	    -C link-arg=$(or $(5),$(SLOPLIBC_START)) $(foreach lib,$(4),-C link-arg=$(lib)) -C link-arg=$(or $(6),$(SLOPLIBC_LIB)) \
	    -C link-arg=-Map=$$@.map \
	    --emit=link=$$@,dep-info=$(RUST_DEPS)/$(1).d $(2)

$(BUILD)/.audit-$(1): $(BIN)/$(1) scripts/elf-audit.py
	@$$(BUILD_STEP) $$(LOGS)/audit-$(1).log \
	    $$(RUST_AUDIT) --map $(BIN)/$(1).map $(BIN)/$(1)
	@touch $$@
	@echo "$(1): audited"

.PHONY: clippy-$(1)
clippy-$(1): $(SLOPLIBC_RLIB) $(3)
	@mkdir -p $(BUILD)/test/clippy/$(1)
	@$$(BUILD_STEP) $$(LOGS)/clippy-$(1).log \
	    $$(CLIPPY) $$(CLIPPYFLAGS) --crate-type bin \
	    --crate-name $(or $(7),$(subst -,_,$(1))) -L dependency=$(LIBDIR) --extern sloplibc=$(SLOPLIBC_RLIB) \
	    $(foreach lib,$(3),--extern $(patsubst lib%.rlib,%,$(notdir $(lib)))=$(lib)) \
	    --out-dir $(BUILD)/test/clippy/$(1) --emit=metadata $(2)
CLIPPY_TARGETS += clippy-$(1)
CLIPPY_ROOTS += $(2)
-include $(RUST_DEPS)/$(1).d
endef

RUST_ABI_OBJ := $(OBJ)/tests/sloplibc/rust-abi.o
$(RUST_ABI_OBJ): tests/sloplibc/rust-abi.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-rust-abi.o.log \
	    $(CC) $(CFLAGS) -Islopcrypto/include -Isloplibc/src -c -o $@ $<
-include $(RUST_ABI_OBJ:.o=.d)
$(eval $(call RUST_PROGRAM,rust-test,tests/rust/rust-test.rs,,$(RUST_ABI_OBJ)))
# The allocator scaling test through Rust's global allocator (D-121), linked against the
# instrumented allocator object ahead of libsloplibc.a.
$(eval $(call RUST_PROGRAM,malloc-scale-rust,tests/rust/malloc-scale.rs,,$(OBJ)/malloc-test/malloc.o))

# SPAM (Stage 8, docs/spam/README.md): the library crate `spam` and its test programs.
SPAM_RLIB := $(LIBDIR)/libspam.rlib
# sloptls's rule is below; spam's rlib depends on it, so the name is set here.
SLOPTLS_RLIB := $(LIBDIR)/libsloptls.rlib
# Stage 8 #13 part 5 (D-119): spam uses sloptls for https:// (the production rlib,
# never the test-hooks one); every spam program finds it through -L dependency and
# already links slopcrypto, which sloptls calls.
$(SPAM_RLIB): $(wildcard spam/src/*.rs) $(SLOPLIBC_RLIB) $(SLOPTLS_RLIB)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@$(BUILD_STEP) $(LOGS)/rustc-spam-library.log \
	    $(RUSTC) $(RUSTFLAGS) --crate-type rlib --crate-name spam --extern sloplibc=$(SLOPLIBC_RLIB) \
	    -L dependency=$(LIBDIR) --extern sloptls=$(SLOPTLS_RLIB) \
	    --out-dir $(dir $@) --emit=link,dep-info=$(RUST_DEPS)/spam-library.d spam/src/lib.rs
-include $(RUST_DEPS)/spam-library.d

.PHONY: clippy-spam-library
clippy-spam-library: $(SLOPLIBC_RLIB) $(SLOPTLS_RLIB)
	@mkdir -p $(BUILD)/test/clippy/spam-library
	@$(BUILD_STEP) $(LOGS)/clippy-spam-library.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type rlib --crate-name spam --extern sloplibc=$(SLOPLIBC_RLIB) \
	    -L dependency=$(LIBDIR) --extern sloptls=$(SLOPTLS_RLIB) \
	    --out-dir $(BUILD)/test/clippy/spam-library --emit=metadata spam/src/lib.rs
CLIPPY_TARGETS += clippy-spam-library
CLIPPY_ROOTS += spam/src/lib.rs

$(eval $(call RUST_PROGRAM,spam-unit,tests/spam/spam-unit.rs,$(SPAM_RLIB) $(SLOPTLS_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-fuzz,tests/spam/spam-fuzz.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-codec,tests/spam/spam-codec.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-package,tests/spam/spam-package.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam,spam/main.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-core-fixture,tests/spam/spam-core-fixture.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-repo-fixture,tests/spam/spam-repo-fixture.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-fault,tests/spam/spam-fault.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-core-selftest,tests/spam/spam-core-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-repo-selftest,tests/spam/spam-repo-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-publish-selftest,tests/spam/spam-publish-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-archive,tests/spam/spam-archive.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-build-fixture,tests/spam/spam-build-fixture.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-http-selftest,tests/spam/spam-http-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-https-selftest,tests/spam/spam-https-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-http-test,tests/spam/spam-http-test.rs,$(SPAM_RLIB) $(SLOPTLS_RLIB),$(SLOPCRYPTO_LIB)))
# Stage 8 #13 part 5 (D-119): the transport over a fake socket and the HTTP-over-TLS
# fuzz against the scripted TLS server of tests/spam/https-server.rs.
$(eval $(call RUST_PROGRAM,spam-https-test,tests/spam/spam-https-test.rs,$(SPAM_RLIB) $(SLOPTLS_RLIB),$(SLOPCRYPTO_LIB)))
# The same program over the UBSan-trap builds of slopcrypto and sloplibc (crate
# spam_https_test, like sloptls-test-ubsan); make ubsan-trap-run checks its link.
$(eval $(call RUST_PROGRAM,spam-https-test-ubsan,tests/spam/spam-https-test.rs,$(SPAM_RLIB) $(SLOPTLS_RLIB),$(SLOPCRYPTO_UBSAN_LIB),$(SLOPLIBC_UBSAN_START),$(SLOPLIBC_UBSAN_LIB),spam_https_test))

# Stage 8 #13 part 5 (D-119): HTTPS in the download library. The transport over a fake
# socket, the HTTP-over-TLS seam fuzz (in-process scripted TLS server on 127.0.0.1),
# then the download library against openssl s_server and Python's ssl on loopback.
.PHONY: spam-https-run
spam-https-run: $(BUILD)/.audit-spam-https-test $(BUILD)/.audit-spam-https-test-ubsan $(BUILD)/.audit-spam-http-test
	@$(BIN)/spam-https-test unit
	@$(BIN)/spam-https-test-ubsan unit
	@rm -rf $(BUILD)/test/spam-https-fuzz && mkdir -p -m 700 $(BUILD)/test/spam-https-fuzz
	@$(BIN)/spam-https-test fuzz $(BUILD)/test/spam-https-fuzz
	@$(BIN)/spam-https-test-ubsan fuzz $(BUILD)/test/spam-https-fuzz 100 0x5120
	@BUILD="$(BUILD)" $(PYTHON) -I scripts/tests/spam-https-test.py

# Stage 8 #10 (D-092): the HTTP client against a fixture server on loopback.
.PHONY: spam-http-run
spam-http-run: $(BUILD)/.audit-spam-http-test
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-http-test.py

# Stage 8 #11 part 2 (D-129): source archives and patches against Python's
# tarfile and difflib, confined to BUILD/test/spam-archive.
.PHONY: spam-archive-run
spam-archive-run: $(BUILD)/.audit-spam-archive
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-archive-test.py

# Stage 8 #11 parts 3 and 4 (D-133, D-139): spam build and spam package on the
# host, with a stand-in for the sandbox (spam-build-fixture never runs a build
# script), a loopback HTTP server and build dependencies from repositories made
# with the publisher commands (spam-core-fixture crafts one hostile archive);
# confined to BUILD/test/spam-build. The sandbox itself is
# exercised by run-test-spam-build in QEMU.
.PHONY: spam-build-run
spam-build-run: $(BUILD)/.audit-spam $(BUILD)/.audit-spam-build-fixture $(BUILD)/.audit-spam-core-fixture
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-build-test.py

# Stage 8 #10 part 2 (D-118): HTTP repositories through the real spam against the
# repository fixture server on loopback (scripts/tests/spam-http-repo-test.py).
.PHONY: spam-https-repo-run
# Stage 8 #13 part 6 (D-120): https:// repositories through the real spam against
# repository servers behind Python's ssl on 127.0.0.1 (openssl makes the test
# certificates; both are build-time tools, DEPENDENCIES.md).
spam-https-repo-run: $(BUILD)/.audit-spam $(BUILD)/.audit-spam-fault $(BUILD)/.audit-spam-core-fixture $(BUILD)/.audit-spam-repo-fixture $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) -I scripts/tests/spam-https-repo-test.py

.PHONY: spam-http-repo-run
spam-http-repo-run: $(BUILD)/.audit-spam $(BUILD)/.audit-spam-fault $(BUILD)/.audit-spam-core-fixture $(BUILD)/.audit-spam-repo-fixture $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-http-repo-test.py

# Stage 8 #12 part 4 (D-132): the configuration files and spam config
# (scripts/tests/spam-config-test.py; never reads or writes /etc/spam).
.PHONY: spam-config-run
spam-config-run: $(BUILD)/.audit-spam $(BUILD)/.audit-spam-fault
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-config-test.py

.PHONY: spam-core-run
spam-core-run: $(BUILD)/.audit-spam $(BUILD)/.audit-spam-fault $(BUILD)/.audit-spam-core-fixture $(BUILD)/.audit-spam-repo-fixture $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-core-test.py

.PHONY: spam-package-run
spam-package-run: $(BUILD)/.audit-spam-package
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-package-test.py

.PHONY: spam-codec-run
spam-codec-run: $(BUILD)/.audit-spam-codec
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/spam-codec-test.py

spam-unit-run: $(BUILD)/.audit-spam-unit
	@BUILD="$(BUILD)" scripts/tests/spam-unit-test.sh

spam-fuzz-run: $(BUILD)/.audit-spam-fuzz
	@BUILD="$(BUILD)" scripts/tests/spam-fuzz-test.sh

SPAM_UNIT_INITRAMFS := $(BUILD)/spam-unit-initramfs.cpio
$(SPAM_UNIT_INITRAMFS): $(BUILD)/.audit-spam-unit scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-spam-unit.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(BIN)/spam-unit $@ $(BUILD)/rootfs-spam-unit

spam-unit-initramfs: $(SPAM_UNIT_INITRAMFS)

# The exhaustive signature-tampering cases take about 82 s under TCG (D-096).
# Keep a separate bounded budget; other boot suites retain TIMEOUT.
SPAM_UNIT_TIMEOUT ?= 180
run-test-spam-unit: $(SPAM_UNIT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_UNIT_INITRAMFS)" \
	    TIMEOUT="$(SPAM_UNIT_TIMEOUT)" LABEL="QEMU boot (spam-unit)" BANNER="spam-unit: PASS" \
	    scripts/run-qemu.sh test

.PHONY: spam-core-initramfs run-test-spam-core
SPAM_CORE_INITRAMFS := $(BUILD)/spam-core-initramfs.cpio
$(SPAM_CORE_INITRAMFS): $(BUILD)/.audit-spam-core-selftest $(BUILD)/.audit-spam $(SLOPHELLO_AUDIT) $(SLOPSH_AUDIT) scripts/make-spam-core-initramfs.py scripts/mkcpio.py
	@BUILD="$(BUILD)" $(PYTHON) scripts/make-spam-core-initramfs.py
spam-core-initramfs: $(SPAM_CORE_INITRAMFS)
run-test-spam-core: $(SPAM_CORE_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_CORE_INITRAMFS)" \
	    TIMEOUT="180" LABEL="QEMU boot (spam-core)" BANNER="spam-core-selftest: PASS (" \
	    scripts/run-qemu.sh test

# Stage 8 #11 part 1: the build sandbox (D-112). sandbox-probe is a C helper that runs
# inside the sandbox; the host suite checks specifications and, where user namespaces
# are available, real runs (SKIP with the reason elsewhere); the QEMU suite is the proof.
SANDBOX_PROBE := $(BIN)/sandbox-probe
SANDBOX_PROBE_OBJ := $(OBJ)/tests/spam/sandbox-probe.o
SANDBOX_PROBE_AUDIT := $(BUILD)/.audit-sandbox-probe
$(SANDBOX_PROBE_OBJ): tests/spam/sandbox-probe.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-sandbox-probe.log \
	    $(CC) $(CFLAGS) -c -o $@ $<
$(SANDBOX_PROBE): $(SANDBOX_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sandbox-probe.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SANDBOX_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
$(SANDBOX_PROBE_AUDIT): $(SANDBOX_PROBE)
	@$(BUILD_STEP) $(LOGS)/audit-sandbox-probe.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SANDBOX_PROBE).map $(SANDBOX_PROBE)
	@touch $@
	@echo "sandbox-probe: audited"

$(eval $(call RUST_PROGRAM,spam-sandbox-test,tests/spam/spam-sandbox-test.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,spam-sandbox-selftest,tests/spam/spam-sandbox-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))

.PHONY: spam-sandbox-run spam-sandbox-initramfs run-test-spam-sandbox
spam-sandbox-run: $(BUILD)/.audit-spam-sandbox-test $(SANDBOX_PROBE_AUDIT) $(SLOPSH_AUDIT) $(SLOPBOX_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/spam-sandbox-test.sh

SPAM_SANDBOX_INITRAMFS := $(BUILD)/spam-sandbox-initramfs.cpio
$(SPAM_SANDBOX_INITRAMFS): $(BUILD)/.audit-spam-sandbox-selftest $(SANDBOX_PROBE_AUDIT) $(SLOPSH_AUDIT) $(SLOPBOX_AUDIT) \
                           scripts/make-spam-sandbox-initramfs.py scripts/mkcpio.py
	@BUILD="$(BUILD)" $(PYTHON) scripts/make-spam-sandbox-initramfs.py
spam-sandbox-initramfs: $(SPAM_SANDBOX_INITRAMFS)
# Deadline: D-081's rule over the measured TCG run (TESTING.md).
run-test-spam-sandbox: $(SPAM_SANDBOX_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_SANDBOX_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,180)" LABEL="QEMU boot (spam-sandbox)" BANNER="spam-sandbox-selftest: PASS (" \
	    scripts/run-qemu.sh test

# Stage 8 #11 part 3 (D-133): the real spam build as an ordinary user through the
# real sandbox, with the recipes of scripts/make-spam-build-initramfs.py.
$(eval $(call RUST_PROGRAM,spam-build-selftest,tests/spam/spam-build-selftest.rs,$(SPAM_RLIB),$(SLOPCRYPTO_LIB)))
.PHONY: spam-build-initramfs run-test-spam-build
SPAM_BUILD_INITRAMFS := $(BUILD)/spam-build-initramfs.cpio
$(SPAM_BUILD_INITRAMFS): $(BUILD)/.audit-spam-build-selftest $(BUILD)/.audit-spam $(SANDBOX_PROBE_AUDIT) $(SLOPSH_AUDIT) \
                         $(SLOPBOX_AUDIT) scripts/make-spam-build-initramfs.py scripts/mkcpio.py
	@BUILD="$(BUILD)" $(PYTHON) scripts/make-spam-build-initramfs.py
spam-build-initramfs: $(SPAM_BUILD_INITRAMFS)
# Deadline: D-081's rule over the measured TCG run (TESTING.md): 4 x 14 s -> 60 s.
run-test-spam-build: $(SPAM_BUILD_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_BUILD_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,60)" LABEL="QEMU boot (spam-build)" BANNER="spam-build-selftest: PASS (" \
	    scripts/run-qemu.sh test

# Stage 8 #9 part 2 (D-114): signed local repositories as uid 1000 and in the
# system scope. The deadline follows D-081's rule from the measured TCG time
# (docs/TESTING.md).
.PHONY: spam-repo-initramfs run-test-spam-repo
SPAM_REPO_INITRAMFS := $(BUILD)/spam-repo-initramfs.cpio
$(SPAM_REPO_INITRAMFS): $(BUILD)/.audit-spam-repo-selftest $(BUILD)/.audit-spam $(SLOPHELLO_AUDIT) scripts/make-spam-repo-initramfs.py scripts/mkcpio.py
	@BUILD="$(BUILD)" $(PYTHON) scripts/make-spam-repo-initramfs.py
spam-repo-initramfs: $(SPAM_REPO_INITRAMFS)
run-test-spam-repo: $(SPAM_REPO_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_REPO_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,60)" LABEL="QEMU boot (spam-repo)" BANNER="spam-repo-selftest: PASS (" \
	    scripts/run-qemu.sh test

# Stage 8 #9 part 3 (D-116): an ordinary user publishes a repository with the
# real commands, another installs from it (criteria 7 and 9). The deadline
# follows D-081's rule from the measured TCG time (docs/TESTING.md).
.PHONY: spam-publish-initramfs run-test-spam-publish
SPAM_PUBLISH_INITRAMFS := $(BUILD)/spam-publish-initramfs.cpio
$(SPAM_PUBLISH_INITRAMFS): $(BUILD)/.audit-spam-publish-selftest $(BUILD)/.audit-spam $(SLOPHELLO_AUDIT) scripts/make-spam-repo-initramfs.py scripts/mkcpio.py
	@BUILD="$(BUILD)" $(PYTHON) scripts/make-spam-repo-initramfs.py publish
spam-publish-initramfs: $(SPAM_PUBLISH_INITRAMFS)
run-test-spam-publish: $(SPAM_PUBLISH_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_PUBLISH_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (spam-publish)" BANNER="spam-publish-selftest: PASS (" \
	    scripts/run-qemu.sh test

# Stage 8 #10 part 2 (D-118): criterion 7's HTTP half. The runner makes a signed
# repository with the publisher commands and serves it on 127.0.0.1; the guest
# reaches it at 10.0.2.2 over QEMU user networking (as run-test-slopnet does).
# The deadline follows D-081's rule from the measured TCG time (docs/TESTING.md).
.PHONY: spam-http-initramfs run-test-spam-http
SPAM_HTTP_INITRAMFS := $(BUILD)/spam-http-initramfs.cpio
$(SPAM_HTTP_INITRAMFS): $(BUILD)/.audit-spam-http-selftest $(BUILD)/.audit-spam $(SLOPNET_AUDIT) \
                        $(NET_KMODS)/load-order scripts/make-spam-repo-initramfs.py scripts/mkcpio.py
	@BUILD="$(BUILD)" KMODS="$(NET_KMODS)" $(PYTHON) scripts/make-spam-repo-initramfs.py http
spam-http-initramfs: $(SPAM_HTTP_INITRAMFS)
run-test-spam-http: $(SPAM_HTTP_INITRAMFS) $(BUILD)/.audit-spam $(BUILD)/.audit-spam-core-fixture $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_HTTP_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,60)" $(PYTHON) scripts/tests/spam-http-qemu-test.py

# Stage 8 #13 part 6 (D-120): criterion 11's system test. The runner makes a private
# CA and server certificates, a signed repository with the publisher commands, and
# serves it over TLS 1.3 on 127.0.0.1; the guest reaches it at 10.0.2.2 and gets the
# CA certificate over a control port, so nothing generated is in the image. The
# deadline follows D-081's rule from the measured TCG time (docs/TESTING.md).
.PHONY: spam-https-initramfs run-test-spam-https
SPAM_HTTPS_INITRAMFS := $(BUILD)/spam-https-initramfs.cpio
$(SPAM_HTTPS_INITRAMFS): $(BUILD)/.audit-spam-https-selftest $(BUILD)/.audit-spam $(SLOPNET_AUDIT) \
                         $(NET_KMODS)/load-order scripts/make-spam-repo-initramfs.py scripts/mkcpio.py
	@BUILD="$(BUILD)" KMODS="$(NET_KMODS)" $(PYTHON) scripts/make-spam-repo-initramfs.py https
spam-https-initramfs: $(SPAM_HTTPS_INITRAMFS)
run-test-spam-https: $(SPAM_HTTPS_INITRAMFS) $(BUILD)/.audit-spam $(BUILD)/.audit-spam-core-fixture $(SLOPHELLO_AUDIT)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SPAM_HTTPS_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,60)" $(PYTHON) -I scripts/tests/spam-https-qemu-test.py

# sloptls (Stage 8 #13 part 3, D-115): X.509 parsing, chain validation and host names.
# The test programs link slopcrypto; sloptls-test-ubsan is the same suite (crate
# sloptls_test) over the UBSan-trap builds of slopcrypto and sloplibc, with sloplibc's
# UBSan start object (Rust's own overflow checks cover the Rust side).
$(SLOPTLS_RLIB): $(wildcard sloptls/src/*.rs sloptls/src/client/*.rs) $(SLOPLIBC_RLIB)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@$(BUILD_STEP) $(LOGS)/rustc-sloptls-library.log \
	    $(RUSTC) $(RUSTFLAGS) --crate-type rlib --crate-name sloptls --extern sloplibc=$(SLOPLIBC_RLIB) \
	    --out-dir $(dir $@) --emit=link,dep-info=$(RUST_DEPS)/sloptls-library.d sloptls/src/lib.rs
-include $(RUST_DEPS)/sloptls-library.d

.PHONY: clippy-sloptls-library
clippy-sloptls-library: $(SLOPLIBC_RLIB)
	@mkdir -p $(BUILD)/test/clippy/sloptls-library
	@$(BUILD_STEP) $(LOGS)/clippy-sloptls-library.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type rlib --crate-name sloptls --extern sloplibc=$(SLOPLIBC_RLIB) \
	    --out-dir $(BUILD)/test/clippy/sloptls-library --emit=metadata sloptls/src/lib.rs
CLIPPY_TARGETS += clippy-sloptls-library
CLIPPY_ROOTS += sloptls/src/lib.rs

# Part 4 (D-117): the same crate compiled with --cfg sloptls_test_hooks, which adds the
# test-only entry points of sloptls/src/hooks.rs (injected random bytes, replaying RFC
# 8448's recorded ClientHellos, replacing the certificate check, setting sequence
# numbers). Only sloptls-trace (and its UBSan build) and sloptls-fuzz link it; the
# production rlib above has none of it: scripts/tests/sloptls-hooks-probe.py compiles a
# use of every item gated by the cfg against both rlibs and requires it to fail against
# the production one (sloptls-hooks-probe below).
SLOPTLS_HOOKS_RLIB := $(LIBDIR)/hooks/libsloptls.rlib
$(SLOPTLS_HOOKS_RLIB): $(wildcard sloptls/src/*.rs sloptls/src/client/*.rs) $(SLOPLIBC_RLIB)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@$(BUILD_STEP) $(LOGS)/rustc-sloptls-hooks-library.log \
	    $(RUSTC) $(RUSTFLAGS) --cfg sloptls_test_hooks --crate-type rlib --crate-name sloptls \
	    --extern sloplibc=$(SLOPLIBC_RLIB) \
	    --out-dir $(dir $@) --emit=link,dep-info=$(RUST_DEPS)/sloptls-hooks-library.d sloptls/src/lib.rs
-include $(RUST_DEPS)/sloptls-hooks-library.d

.PHONY: clippy-sloptls-hooks-library
clippy-sloptls-hooks-library: $(SLOPLIBC_RLIB)
	@mkdir -p $(BUILD)/test/clippy/sloptls-hooks-library
	@$(BUILD_STEP) $(LOGS)/clippy-sloptls-hooks-library.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --cfg sloptls_test_hooks --crate-type rlib --crate-name sloptls \
	    --extern sloplibc=$(SLOPLIBC_RLIB) \
	    --out-dir $(BUILD)/test/clippy/sloptls-hooks-library --emit=metadata sloptls/src/lib.rs
CLIPPY_TARGETS += clippy-sloptls-hooks-library

$(eval $(call RUST_PROGRAM,sloptls-test,tests/sloptls/sloptls-test.rs,$(SLOPTLS_RLIB),$(SLOPCRYPTO_LIB)))
$(eval $(call RUST_PROGRAM,sloptls-test-ubsan,tests/sloptls/sloptls-test.rs,$(SLOPTLS_RLIB),$(SLOPCRYPTO_UBSAN_LIB),$(SLOPLIBC_UBSAN_START),$(SLOPLIBC_UBSAN_LIB),sloptls_test))
# Part 4 (D-117): the TLS families of the fuzz test drive the client against the
# scripted server, which creates clients with fixed random bytes: test-hooks build.
$(eval $(call RUST_PROGRAM,sloptls-fuzz,tests/sloptls/sloptls-fuzz.rs,$(SLOPTLS_HOOKS_RLIB),$(SLOPCRYPTO_LIB)))
# Part 4 (D-117): the client side of the OpenSSL loopback test (production sloptls).
$(eval $(call RUST_PROGRAM,sloptls-loopback,tests/sloptls/sloptls-loopback.rs,$(SLOPTLS_RLIB),$(SLOPCRYPTO_LIB)))
# Part 4 (D-117): the test-hooks suite: the RFC 8448 trace replay (with slopcrypto's
# test-only RSA entry, rsa-test-entry.o, D-110, for the trace's 1,024-bit key) and every
# test of the client against the scripted server; also over the UBSan-trap builds of
# slopcrypto and sloplibc (crate sloptls_trace, like sloptls-test-ubsan).
$(eval $(call RUST_PROGRAM,sloptls-trace,tests/sloptls/sloptls-trace.rs,$(SLOPTLS_HOOKS_RLIB),$(SLOPCRYPTO_LIB) $(OBJ)/tests/slopcrypto/rsa-test-entry.o))
$(eval $(call RUST_PROGRAM,sloptls-trace-ubsan,tests/sloptls/sloptls-trace.rs,$(SLOPTLS_HOOKS_RLIB),$(SLOPCRYPTO_UBSAN_LIB) $(OBJ)/tests/slopcrypto/rsa-test-entry.o,$(SLOPLIBC_UBSAN_START),$(SLOPLIBC_UBSAN_LIB),sloptls_trace))

# D-117: every item compiled only with --cfg sloptls_test_hooks must be absent from the
# production rlib: a use of each (listed from the source) must fail to compile against
# it and compile against the hooks rlib.
.PHONY: sloptls-hooks-probe
sloptls-hooks-probe: $(SLOPTLS_RLIB) $(SLOPTLS_HOOKS_RLIB)
	@RUSTC="$(RUSTC)" RUSTFLAGS="$(RUSTFLAGS)" $(PYTHON) -I scripts/tests/sloptls-hooks-probe.py \
	    "$(BUILD)" "$(SLOPTLS_RLIB)" "$(SLOPTLS_HOOKS_RLIB)" "$(SLOPLIBC_RLIB)" "$(LIBDIR)"

.PHONY: sloptls-test-run sloptls-fuzz-run sloptls-loopback-run
sloptls-test-run: $(BUILD)/.audit-sloptls-test $(BUILD)/.audit-sloptls-test-ubsan $(BUILD)/.audit-sloptls-trace \
                  $(BUILD)/.audit-sloptls-trace-ubsan $(BUILD)/.audit-sloptls-fuzz $(BUILD)/.audit-sloptls-loopback \
                  sloptls-hooks-probe
	@BUILD="$(BUILD)" scripts/tests/sloptls-test.sh

sloptls-fuzz-run: $(BUILD)/.audit-sloptls-fuzz
	@BUILD="$(BUILD)" scripts/tests/sloptls-fuzz-test.sh

# Part 4 (D-117): the client against `openssl s_server` over 127.0.0.1 (the openssl
# command is required by check-env; a missing one fails the suite).
sloptls-loopback-run: $(BUILD)/.audit-sloptls-loopback
	@$(PYTHON) -I scripts/tests/sloptls-loopback-test.py "$(BUILD)"

.PHONY: clippy-sloplibc clippy-toolchain-probe-rust clippy
clippy-sloplibc:
	@mkdir -p $(BUILD)/test/clippy/sloplibc
	@$(BUILD_STEP) $(LOGS)/clippy-sloplibc.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type rlib --crate-name sloplibc \
	    --out-dir $(BUILD)/test/clippy/sloplibc --emit=metadata sloplibc/rust/lib.rs
CLIPPY_TARGETS += clippy-sloplibc
CLIPPY_ROOTS += sloplibc/rust/lib.rs

clippy-toolchain-probe-rust:
	@mkdir -p $(BUILD)/test/clippy/toolchain-probe-rust
	@$(BUILD_STEP) $(LOGS)/clippy-toolchain-probe-rust.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type bin \
	    --out-dir $(BUILD)/test/clippy/toolchain-probe-rust --emit=metadata \
	    tests/toolchain/probe-rust.rs
CLIPPY_TARGETS += clippy-toolchain-probe-rust
CLIPPY_ROOTS += tests/toolchain/probe-rust.rs

clippy: $(CLIPPY_TARGETS)
	@echo "clippy: PASS ($(words $(CLIPPY_TARGETS)) crates)"

-include $(RUST_DEPS)/sloplibc.d

rust-test: $(RUST_TEST_AUDIT)

rust-test-run: $(RUST_TEST_AUDIT)
	@BUILD="$(BUILD)" RUST_SYSROOT="$(RUST_SYSROOT)" scripts/tests/rust-test.sh

$(RUST_TEST_INITRAMFS): $(RUST_TEST_AUDIT) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-rust-test.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(RUST_TEST) $@ $(ROOTFS_RUST_TEST)

rust-test-initramfs: $(RUST_TEST_INITRAMFS)

# D-167: upstream Rust is opt-in. Never add this to all, check or a base image.
.PHONY: rust-std-guest run-test-rust-std
RUST_SRC_ARCHIVE ?= $(BUILD)/rust-src-1.100.1.tar.xz
R5_DIR := $(BUILD)/rust-port
rust-std-guest: $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p "$(R5_DIR)"
	@$(CC) $(CFLAGS) -c tests/rust/optional-init.c -o "$(R5_DIR)/init.o"
	@$(CC) $(CFLAGS) -c rust-port/platform.c -o "$(R5_DIR)/platform.o"
	@RUSTC="$(RUSTC)" $(PYTHON) rust-port/build.py "$(BUILD)" "$(RUST_SRC_ARCHIVE)"

run-test-rust-std: rust-std-guest
	@SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh "$(R5_DIR)/guest" "$(R5_DIR)/guest.cpio" "$(R5_DIR)/rootfs"
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(R5_DIR)/guest.cpio" \
	    TIMEOUT="$(TIMEOUT)" QEMU_SMP=2 LABEL="QEMU boot (optional Rust std)" BANNER="rust-std: PASS" \
	    BANNER_WHOLE=1 scripts/run-qemu.sh test

# D-167 R6: opt-in native compiler package, built and tested only when requested.
.PHONY: rust-native-package rust-native-guest run-test-rust-native
R6_DIR := $(BUILD)/rust-native-toolchain
R6_SRC_ARCHIVE ?= $(BUILD)/r6/rustc-1.100.1-src.tar.xz
R6_INIT := $(R6_DIR)/native-init
R6_PACKAGE := $(R6_DIR)/rust-1.100.1-x86_64.slpkg
R6_INITRAMFS := $(R6_DIR)/rust-native-initramfs.cpio
RUST_NATIVE_TIMEOUT ?= 600

rust-native-package: $(BUILD)/.audit-spam
	@RUSTC="$(RUSTC)" $(PYTHON) rust-port/compiler.py "$(BUILD)" "$(R6_SRC_ARCHIVE)"

$(OBJ)/tests/rust/native-init.o: tests/rust/native-init.c
	@mkdir -p "$(dir $@)"
	@$(CC) $(CFLAGS) -c $< -o $@

$(R6_INIT): $(OBJ)/tests/rust/native-init.o $(SLOPLIBC_START) $(SLOPLIBC_LIB) scripts/elf-audit.py
	@mkdir -p "$(R6_DIR)"
	@$(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $< $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@$(PYTHON) scripts/elf-audit.py --map $@.map $@

rust-native-guest: $(R6_INITRAMFS)

$(R6_INITRAMFS): rust-native-package $(R6_INIT) $(BUILD)/.audit-spam $(SLOPHELLO_AUDIT) scripts/make-rust-native-initramfs.py scripts/mkcpio.py
	@SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) BUILD="$(BUILD)" PYTHON="$(PYTHON)" \
	    $(PYTHON) scripts/make-rust-native-initramfs.py

run-test-rust-native: rust-native-guest
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(R6_INITRAMFS)" \
	    TIMEOUT="$(RUST_NATIVE_TIMEOUT)" QEMU_MEM=2048 QEMU_SMP=2 LABEL="QEMU boot (native Rust compiler)" \
	    BANNER="rustc-native: PASS" BANNER_WHOLE=1 scripts/run-qemu.sh test

run-test-rust: $(RUST_TEST_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(RUST_TEST_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" QEMU_SMP=2 LABEL="QEMU boot (rust-test)" BANNER="rust-test: PASS" \
	    scripts/run-qemu.sh test

# ---------------------------------------------------------------------------
# slopcrypto (Stage 6 #5a)

$(OBJ)/slopcrypto/%.o: slopcrypto/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopcrypto-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopcrypto/include -Isloplibc/arch/x86_64 -c -o $@ $<

$(SLOPCRYPTO_LIB): $(SLOPCRYPTO_OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(BUILD_STEP) $(LOGS)/archive-libslopcrypto.log \
	    $(AR) rcs $@ $(SLOPCRYPTO_OBJS)

$(OBJ)/tests/slopcrypto/%.o: tests/slopcrypto/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopcrypto-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopcrypto/include -c -o $@ $<

$(SLOPCRYPTO_TEST): $(SLOPCRYPTO_TEST_OBJ) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcrypto-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPCRYPTO_TEST_OBJ) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPCRYPTO_TEST_AUDIT): $(SLOPCRYPTO_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopcrypto-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPCRYPTO_TEST).map $(SLOPCRYPTO_TEST)
	@touch $@
	@echo "slopcrypto-test: audited"

$(OBJ)/ubsan/slopcrypto/%.o: slopcrypto/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopcrypto-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopcrypto/include -Isloplibc/arch/x86_64 \
	    -c -o $@ $<

$(SLOPCRYPTO_UBSAN_LIB): $(SLOPCRYPTO_UBSAN_OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(BUILD_STEP) $(LOGS)/archive-libslopcrypto-ubsan.log \
	    $(AR) rcs $@ $(SLOPCRYPTO_UBSAN_OBJS)

$(OBJ)/ubsan/tests/slopcrypto/%.o: tests/slopcrypto/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopcrypto-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopcrypto/include -c -o $@ $<

# D-110: the test-only RSA entry (1024-bit minimum, for RFC 8448's key) is rsa.c compiled
# again with -DSLOPCRYPTO_RSA_TEST_ENTRY and linked only into the test binaries; the
# archive never contains it (slopcrypto-test.sh checks).
$(OBJ)/tests/slopcrypto/rsa-test-entry.o: slopcrypto/src/rsa.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopcrypto-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPCRYPTO_RSA_TEST_ENTRY -Islopcrypto/include \
	    -Isloplibc/arch/x86_64 -c -o $@ $<

$(OBJ)/ubsan/tests/slopcrypto/rsa-test-entry.o: slopcrypto/src/rsa.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopcrypto-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPCRYPTO_RSA_TEST_ENTRY -Islopcrypto/include \
	    -Isloplibc/arch/x86_64 -c -o $@ $<

$(SLOPCRYPTO_TEST_UBSAN): $(SLOPCRYPTO_TEST_UBSAN_OBJ) $(SLOPCRYPTO_UBSAN_LIB) \
                          $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcrypto-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPCRYPTO_TEST_UBSAN_OBJ) $(SLOPCRYPTO_UBSAN_LIB) \
	    $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)

$(SLOPCRYPTO_TEST_UBSAN_AUDIT): $(SLOPCRYPTO_TEST_UBSAN)
	@$(BUILD_STEP) $(LOGS)/audit-slopcrypto-test-ubsan.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPCRYPTO_TEST_UBSAN).map \
	    $(SLOPCRYPTO_TEST_UBSAN)
	@touch $@
	@echo "slopcrypto-test-ubsan: audited"

slopcrypto-test: $(SLOPCRYPTO_TEST_AUDIT) $(SLOPCRYPTO_TEST_UBSAN_AUDIT)

slopcrypto-test-ubsan: $(SLOPCRYPTO_TEST_UBSAN_AUDIT)

slopcrypto-test-run: slopcrypto-test
	@BUILD="$(BUILD)" scripts/tests/slopcrypto-test.sh

# ---------------------------------------------------------------------------
# slopuser (Stage 6 #3)

$(OBJ)/slopuser/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopuser -Islopcrypto/include -c -o $@ $<

$(SLOPUSER): $(SLOPUSER_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPUSER_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPUSER_AUDIT): $(SLOPUSER)
	@$(BUILD_STEP) $(LOGS)/audit-slopuser.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPUSER).map $(SLOPUSER)
	$(no_test_hooks)
	@touch $@
	@echo "slopuser: audited"

$(OBJ)/slopuser-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPUSER_TEST=1 -Islopuser -Islopcrypto/include \
	    -c -o $@ $<

$(SLOPUSER_TEST): $(SLOPUSER_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPUSER_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPUSER_TEST_AUDIT): $(SLOPUSER_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopuser-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPUSER_TEST).map $(SLOPUSER_TEST)
	@touch $@
	@echo "slopuser-test: audited"

slopuser: $(SLOPUSER_AUDIT)

slopuser-test: $(SLOPUSER_TEST_AUDIT)

slopuser-test-run: slopuser-test $(SLOPUSER_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/slopuser-test.sh

# Stage 6 #5b: getty, login, the setuid passwd tool and their tests.

$(GETTY): $(GETTY_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-getty.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(GETTY_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGIN): $(LOGIN_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(LOGIN_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(PASSWD): $(PASSWD_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(OBJ)/passwd-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-passwd-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPPASSWD_TEST=1 -Islopuser -Islopcrypto/include \
	    -Isloplibc/src -c -o $@ $<

$(PASSWD_TEST): $(PASSWD_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(OBJ)/tests/slopuser/%.o: tests/slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopuser -c -o $@ $<

$(OBJ)/tests/login/%.o: tests/login/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-login-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(SLOPUSER_AUTH_TEST): $(SLOPUSER_AUTH_TEST_OBJ) $(SLOPUSER_AUTH_OBJ) \
                        $(SLOPUSER_ATTEMPTS_OBJ) \
                        $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-auth-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPUSER_AUTH_TEST_OBJ) $(SLOPUSER_AUTH_OBJ) $(SLOPUSER_ATTEMPTS_OBJ) \
	    $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGIN_SURVIVOR): $(LOGIN_SURVIVOR_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-tty-survivor.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(LOGIN_SURVIVOR_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(PASSWD_TEST_AUDIT) \
$(SLOPUSER_AUTH_TEST_AUDIT) $(LOGIN_SURVIVOR_AUDIT) $(PASSWD_LOCK_PROBE_AUDIT): \
    $(BUILD)/.audit-%: $(BIN)/% scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	$(no_test_hooks)
	@touch $@
	@echo "$*: audited"

$(PASSWD_LOCK_PROBE): $(PASSWD_LOCK_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-lock-probe.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_LOCK_PROBE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

getty: $(GETTY_AUDIT)
login: $(LOGIN_AUDIT)
login-tty-survivor: $(LOGIN_SURVIVOR_AUDIT)
passwd: $(PASSWD_AUDIT)
passwd-test: $(PASSWD_TEST_AUDIT)
slopuser-auth-test: $(SLOPUSER_AUTH_TEST_AUDIT)
passwd-lock-probe: $(PASSWD_LOCK_PROBE_AUDIT)

# The wipe check (D-082) disassembles the tools that handle passwords.
slopuser-auth-test-run: $(SLOPUSER_AUTH_TEST_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                        $(SLOPUSER_AUDIT) $(LOGIN_UBSAN_AUDIT) $(PASSWD_UBSAN_AUDIT) \
                        $(SLOPUSER_UBSAN_AUDIT) $(SLOPUSER_TEST_AUDIT) \
                        $(PASSWD_TEST_AUDIT) $(SLOPUSER_TEST_UBSAN_AUDIT) \
                        $(PASSWD_TEST_UBSAN_AUDIT) $(SLOPGFX_AUDIT) $(SLOPGFX_UBSAN_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/slopuser-auth-test.sh

passwd-test-run: $(PASSWD_TEST_AUDIT) $(PASSWD_AUDIT) $(SLOPUSER_AUTH_TEST_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/passwd-test.sh

# ---------------------------------------------------------------------------
# slophello

$(SLOPHELLO_OBJ): slophello/slophello.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slophello.o.log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(SLOPHELLO): $(SLOPHELLO_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slophello.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPHELLO_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPHELLO_AUDIT): $(SLOPHELLO)
	@$(BUILD_STEP) $(LOGS)/audit-slophello.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPHELLO).map $(SLOPHELLO)
	@touch $@
	@echo "slophello: audited"

audit-slophello: $(SLOPHELLO_AUDIT)

# ---------------------------------------------------------------------------
# slopfetch: the second test program, a small original system-information tool.

$(OBJ)/slopfetch/%.o: slopfetch/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopfetch-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(SLOPFETCH): $(SLOPFETCH_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopfetch.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPFETCH_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPFETCH_AUDIT): $(SLOPFETCH)
	@$(BUILD_STEP) $(LOGS)/audit-slopfetch.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPFETCH).map $(SLOPFETCH)
	@touch $@
	@echo "slopfetch: audited"

slopfetch: $(SLOPFETCH_AUDIT)
audit-slopfetch: $(SLOPFETCH_AUDIT)

# ---------------------------------------------------------------------------
# Stage 6 #1: ext4 persistence probe (test binary and disk image)

$(OBJ)/tests/stage6/%.o: tests/stage6/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-stage6-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(STAGE6_DISK_TEST): $(STAGE6_DISK_TEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-stage6-disk-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(STAGE6_DISK_TEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(STAGE6_DISK_TEST_AUDIT): $(STAGE6_DISK_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-stage6-disk-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(STAGE6_DISK_TEST).map $(STAGE6_DISK_TEST)
	@touch $@
	@echo "stage6-disk-test: audited"

stage6-disk-test: $(STAGE6_DISK_TEST_AUDIT)

stage6-disk-image: $(STAGE6_DISK_TEST_AUDIT) scripts/make-disk-image.sh
	@$(BUILD_STEP) $(LOGS)/stage6-disk-image.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-disk-image.sh $(STAGE6_DISK_TEST) $(STAGE6_DISK_IMAGE) \
	    $(STAGE6_DISK_ROOTFS)

# ---------------------------------------------------------------------------
# Stage 6 #9: real ext4 root image and two-boot system integration

$(STAGE6_JOURNAL_RECORD): $(STAGE6_JOURNAL_RECORD_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-stage6-journal-record.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(STAGE6_JOURNAL_RECORD_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(STAGE6_JOURNAL_RECORD_AUDIT): $(STAGE6_JOURNAL_RECORD)
	@$(BUILD_STEP) $(LOGS)/audit-stage6-journal-record.log \
	    $(PYTHON) scripts/elf-audit.py --map $(STAGE6_JOURNAL_RECORD).map \
	    $(STAGE6_JOURNAL_RECORD)
	@touch $@
	@echo "stage6-journal-record: audited"

stage6-journal-record: $(STAGE6_JOURNAL_RECORD_AUDIT)

# Test-only writer for the unclean power-off suite (D-080).
$(STAGE6_CRASH_WRITER): $(STAGE6_CRASH_WRITER_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-stage6-crash-writer.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(STAGE6_CRASH_WRITER_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(STAGE6_CRASH_WRITER_AUDIT): $(STAGE6_CRASH_WRITER)
	@$(BUILD_STEP) $(LOGS)/audit-stage6-crash-writer.log \
	    $(PYTHON) scripts/elf-audit.py --map $(STAGE6_CRASH_WRITER).map \
	    $(STAGE6_CRASH_WRITER)
	@touch $@
	@echo "stage6-crash-writer: audited"

stage6-crash-writer: $(STAGE6_CRASH_WRITER_AUDIT)

# Stage 10: firmware boots both media. Keep the optional host tools out of all.
STAGE10_TOOLS := firstboot install
$(OBJ)/stage10/%.o: stage10/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

-include $(STAGE10_TOOLS:%=$(OBJ)/stage10/%.d)
$(STAGE10_TOOLS:%=$(BIN)/stage10-%): $(BIN)/stage10-%: $(OBJ)/stage10/%.o $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

.PHONY: image iso stage10-tools stage10-test
stage10-tools: $(STAGE10_TOOLS:%=$(BIN)/stage10-%)
	@$(PYTHON) scripts/elf-audit.py --map $(BIN)/stage10-firstboot.map $(BIN)/stage10-firstboot
	@$(PYTHON) scripts/elf-audit.py --map $(BIN)/stage10-install.map $(BIN)/stage10-install

stage10-test: stage10-tools slopboot-pin-test
	$(PYTHON) scripts/tests/stage10-layout.py
	$(PYTHON) scripts/tests/live-mounts-test.py

.PHONY: slopboot slopboot-pin-test
slopboot-pin-test:
	$(PYTHON) scripts/tests/slopboot-pin.py "$(BUILD)"

slopboot:
	@test -f slopboot/Makefile || { echo 'Run git submodule update --init -- slopboot' >&2; exit 1; }
ifeq ($(origin ALLOW_UNPINNED_SLOPBOOT):$(ALLOW_UNPINNED_SLOPBOOT),command line:1)
	@echo 'Warning: building SlopBoot without revision verification' >&2
else
	@test -e .git && test -e slopboot/.git && \
	    pin=$$(git ls-tree --format='%(objectmode) %(objectname)' HEAD -- slopboot) && \
	    actual=$$(git -C slopboot rev-parse --verify HEAD) && \
	    test "$$pin" = "160000 $$actual" || { \
	        echo 'SlopBoot revision mismatched or unverifiable. Run git submodule update --init -- slopboot' >&2; \
	        exit 1; \
	    }
endif
	$(MAKE) -C slopboot BUILD="$(abspath $(BUILD))/slopboot" check

EFI_BOOT := $(BUILD)/slopboot/BOOTX64.EFI
OVMF ?= /usr/share/edk2/x64/OVMF.4m.fd
STAGE10_BUILD = $(PYTHON) scripts/stage10.py "$(BUILD)" "$(KERNEL)" "$(EFI_BOOT)"
STAGE10_BASE := slopboot slopinit slopctl sloplogd sloplog slopbox slopsh getty login \
                passwd slopuser slopnet slopfetch $(BUILD)/.audit-spam
image: stage10-tools $(STAGE10_BASE)
	$(STAGE10_BUILD) image

iso: image
	$(STAGE10_BUILD) iso

.PHONY: live-iso run-test-live
live-iso: $(STAGE10_BASE) slopgfx $(GPU_KMODS)/load-order
	$(STAGE10_BUILD) live

run-test-live: live-iso
	$(PYTHON) scripts/tests/live-iso-test.py "$(BUILD)" "$(OVMF)"

.PHONY: run-test-stage10
run-test-stage10: iso
	$(PYTHON) scripts/tests/stage10-test.py "$(BUILD)" "$(OVMF)"

stage6-root-image: $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                   $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                   $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(SLOPUSER_AUDIT) \
                   $(STAGE6_JOURNAL_RECORD_AUDIT) $(STAGE6_CRASH_WRITER_AUDIT) \
                   scripts/make-stage6-root-image.sh \
                   scripts/make-disk-image.sh \
                   $(wildcard $(STAGE6_CONFIG)/available/*.conf) \
                   $(wildcard $(STAGE6_CONFIG)/enabled/*.conf) \
                   $(shell find $(STAGE6_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-stage6-root-image.sh $(BIN) $(STAGE6_CONFIG) \
	    $(STAGE6_OVERLAY) $(STAGE6_ROOT_IMAGE) $(STAGE6_ROOT_TREE)

$(UBSAN_BIN_STAMP): $(UBSAN_COMPONENT_AUDITS) $(SLOPSH_UBSAN_AUDITS) \
                    $(SLOPLOG_AUDIT) $(GETTY_AUDIT) $(SLOPINIT_SELFTEST_AUDIT) \
                    $(SLOPINIT_SERVICE_AUDIT) $(STAGE6_JOURNAL_RECORD_AUDIT) \
                    $(STAGE6_CRASH_WRITER_AUDIT)
	@rm -rf $(UBSAN_BIN)
	@mkdir -p $(UBSAN_BIN)
	@ln -s $(SLOPINIT_UBSAN) $(UBSAN_BIN)/slopinit
	@ln -s $(SLOPCTL_UBSAN) $(UBSAN_BIN)/slopctl
	@ln -s $(SLOPLOGD_UBSAN) $(UBSAN_BIN)/sloplogd
	@ln -s $(SLOPLOG) $(UBSAN_BIN)/sloplog
	@ln -s $(SLOPBOX_UBSAN) $(UBSAN_BIN)/slopbox
	@ln -s $(SLOPSH_UBSAN) $(UBSAN_BIN)/slopsh
	@ln -s $(GETTY) $(UBSAN_BIN)/getty
	@ln -s $(LOGIN_UBSAN) $(UBSAN_BIN)/login
	@ln -s $(PASSWD_UBSAN) $(UBSAN_BIN)/passwd
	@ln -s $(SLOPUSER_UBSAN) $(UBSAN_BIN)/slopuser
	@ln -s $(SLOPINIT_SELFTEST) $(UBSAN_BIN)/slopinit-selftest
	@ln -s $(SLOPINIT_SERVICE) $(UBSAN_BIN)/slopinit-test-service
	@ln -s $(STAGE6_JOURNAL_RECORD) $(UBSAN_BIN)/stage6-journal-record
	@ln -s $(STAGE6_CRASH_WRITER) $(UBSAN_BIN)/stage6-crash-writer
	@touch $@

stage6-root-image-ubsan: $(UBSAN_BIN_STAMP) scripts/make-stage6-root-image.sh \
                         scripts/make-disk-image.sh \
                         $(wildcard $(STAGE6_CONFIG)/available/*.conf) \
                         $(wildcard $(STAGE6_CONFIG)/enabled/*.conf) \
                         $(shell find $(STAGE6_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-stage6-root-image.sh $(UBSAN_BIN) $(STAGE6_CONFIG) \
	    $(STAGE6_OVERLAY) $(STAGE6_ROOT_IMAGE_UBSAN) $(STAGE6_ROOT_TREE_UBSAN)

# ---------------------------------------------------------------------------
# sloplibc startup/syscall test (host and QEMU fixture)

$(OBJ)/tests/sloplibc/%.o: tests/sloplibc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Isloplibc/src -c -o $@ $<

$(LIBC_TEST): $(LIBC_TEST_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-libc-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -Wl,--wrap=free -o $@ \
	    $(LIBC_TEST_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LIBC_TEST_AUDIT): $(LIBC_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-libc-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(LIBC_TEST).map $(LIBC_TEST)
	@touch $@
	@echo "libc-test: audited"

THREAD_FAULT := $(BIN)/thread-fault
$(THREAD_FAULT): $(OBJ)/tests/sloplibc/thread-fault.o $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(CC) $(LDFLAGS) -Wl,-Map=$@.map,--wrap=slop_thread_clone,--wrap=free,--wrap=read -o $@ $^

.PHONY: thread-fault-test
thread-fault-test: $(THREAD_FAULT)
	@$(PYTHON) scripts/elf-audit.py --map $<.map $<
	@dir=$$(mktemp -d "$(BUILD)/thread-fault.XXXXXX") || exit 1; \
	    trap 'rm -rf "$$dir"' EXIT; cd "$$dir" && timeout 10 "$<"

# D-191: each libc-test build has its own measured per-run limit (debug and
# UBSan-debug are much slower on the D-070 host); RUN_TIMEOUT=N overrides every run.
libc-test-run: thread-fault-test $(LIBC_TEST_AUDIT) $(LIBC_TEST_DEBUG_AUDIT) $(LIBC_TEST_UBSAN_AUDIT) \
               $(LIBC_TEST_UBSAN_DEBUG_AUDIT)
	@BUILD="$(BUILD)" RUN_TIMEOUT="$(RUN_TIMEOUT)" scripts/tests/libc-test.sh

.PHONY: libc-test-parallel libc-test-limits
libc-test-parallel: $(LIBC_TEST_AUDIT)
	@BUILD="$(BUILD)" timeout 180 sh scripts/tests/libc-test-parallel.sh "$(LIBC_TEST)"

libc-test-limits:
	@BUILD="$(BUILD)" scripts/tests/libc-test-limits.sh

$(OBJ)/tests-debug/sloplibc/%.o: tests/sloplibc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-debug-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOP_MALLOC_DEBUG=1 -Isloplibc/src -c -o $@ $<

$(LIBC_TEST_DEBUG): $(LIBC_TEST_DEBUG_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_DEBUG_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-libc-test-debug.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -Wl,--wrap=free -o $@ \
	    $(LIBC_TEST_DEBUG_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_DEBUG_LIB)

$(LIBC_TEST_DEBUG_AUDIT): $(LIBC_TEST_DEBUG)
	@$(BUILD_STEP) $(LOGS)/audit-libc-test-debug.log \
	    $(PYTHON) scripts/elf-audit.py --map $(LIBC_TEST_DEBUG).map \
	    $(LIBC_TEST_DEBUG)
	@touch $@
	@echo "libc-test-debug: audited"

# UBSan trap build (criterion 5a): sloplibc, the libc test suite and the trap probes.

$(OBJ)/ubsan/sloplibc/%.o: sloplibc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-sloplibc-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -c -o $@ $<

$(OBJ)/ubsan/sloplibc/%.o: sloplibc/%.S
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-sloplibc-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -c -o $@ $<

$(SLOPLIBC_UBSAN_LIB): $(SLOPLIBC_UBSAN_OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(BUILD_STEP) $(LOGS)/archive-libsloplibc-ubsan.log \
	    $(AR) rcs $@ $(SLOPLIBC_UBSAN_OBJS)

$(SLOPLIBC_UBSAN_DEBUG_MALLOC): sloplibc/src/malloc.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-malloc-debug.o.log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOP_MALLOC_DEBUG=1 -c -o $@ $<

$(SLOPLIBC_UBSAN_DEBUG_LIB): $(SLOPLIBC_UBSAN_DEBUG_OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(BUILD_STEP) $(LOGS)/archive-libsloplibc-ubsan-debug.log \
	    $(AR) rcs $@ $(SLOPLIBC_UBSAN_DEBUG_OBJS)

$(OBJ)/ubsan/tests-debug/sloplibc/%.o: tests/sloplibc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-debug-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOP_MALLOC_DEBUG=1 -Isloplibc/src -c -o $@ $<

$(LIBC_TEST_UBSAN_DEBUG): $(LIBC_TEST_UBSAN_DEBUG_OBJS) $(SLOPLIBC_UBSAN_START) \
                          $(SLOPLIBC_UBSAN_DEBUG_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-libc-test-ubsan-debug.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -Wl,--wrap=free -o $@ \
	    $(LIBC_TEST_UBSAN_DEBUG_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_DEBUG_LIB)

$(LIBC_TEST_UBSAN_DEBUG_AUDIT): $(LIBC_TEST_UBSAN_DEBUG)
	@$(BUILD_STEP) $(LOGS)/audit-libc-test-ubsan-debug.log \
	    $(PYTHON) scripts/elf-audit.py --map $(LIBC_TEST_UBSAN_DEBUG).map \
	    $(LIBC_TEST_UBSAN_DEBUG)
	@touch $@
	@echo "libc-test-ubsan-debug: audited"

$(MALLOC_DEBUG_UBSAN): $(MALLOC_DEBUG_UBSAN_OBJ) $(SLOPLIBC_UBSAN_START) \
                       $(SLOPLIBC_UBSAN_DEBUG_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-malloc-debug-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(MALLOC_DEBUG_UBSAN_OBJ) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_DEBUG_LIB)

$(MALLOC_DEBUG_UBSAN_AUDIT): $(MALLOC_DEBUG_UBSAN)
	@$(BUILD_STEP) $(LOGS)/audit-malloc-debug-ubsan.log \
	    $(PYTHON) scripts/elf-audit.py --map $(MALLOC_DEBUG_UBSAN).map \
	    $(MALLOC_DEBUG_UBSAN)
	@touch $@
	@echo "malloc-debug-ubsan: audited"

$(OBJ)/ubsan/tests/sloplibc/%.o: tests/sloplibc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Isloplibc/src -c -o $@ $<

$(LIBC_TEST_UBSAN): $(LIBC_TEST_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-libc-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -Wl,--wrap=free -o $@ \
	    $(LIBC_TEST_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)

$(LIBC_TEST_UBSAN_AUDIT): $(LIBC_TEST_UBSAN)
	@$(BUILD_STEP) $(LOGS)/audit-libc-test-ubsan.log \
	    $(PYTHON) scripts/elf-audit.py --map $(LIBC_TEST_UBSAN).map \
	    $(LIBC_TEST_UBSAN)
	@touch $@
	@echo "libc-test-ubsan: audited"

$(UBSAN_TRAP): $(UBSAN_TRAP_OBJ) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-ubsan-trap.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(UBSAN_TRAP_OBJ) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)

$(UBSAN_TRAP_AUDIT): $(UBSAN_TRAP)
	@$(BUILD_STEP) $(LOGS)/audit-ubsan-trap.log \
	    $(PYTHON) scripts/elf-audit.py --map $(UBSAN_TRAP).map $(UBSAN_TRAP)
	@touch $@
	@echo "ubsan-trap: audited"

libc-test-ubsan: $(LIBC_TEST_UBSAN_AUDIT)

libc-test-ubsan-debug: $(LIBC_TEST_UBSAN_DEBUG_AUDIT)

malloc-debug-ubsan: $(MALLOC_DEBUG_UBSAN_AUDIT)

ubsan-trap: $(UBSAN_TRAP_AUDIT)

ubsan-trap-run: $(UBSAN_TRAP_AUDIT) $(LIBC_TEST_UBSAN_AUDIT) $(LIBC_TEST_UBSAN_DEBUG_AUDIT) \
                $(MALLOC_DEBUG_UBSAN_AUDIT) $(SLOPCRYPTO_TEST_UBSAN_AUDIT) \
                $(SLOPSH_UBSAN_AUDITS) $(UBSAN_COMPONENT_AUDITS) $(BUILD)/.audit-sloptls-test-ubsan \
                $(BUILD)/.audit-sloptls-trace-ubsan $(BUILD)/.audit-spam-https-test-ubsan \
                $(SLOPNET_PARSER_TEST_AUDIT) $(RESOLV_TEST_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/ubsan-trap-test.sh

# Allocator debug mode (criterion 5b).

$(MALLOC_DEBUG_OBJ): tests/sloplibc/malloc-debug.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-malloc-debug.o.log \
	    $(CC) $(CFLAGS) -Isloplibc/src -c -o $@ $<

$(MALLOC_DEBUG): $(MALLOC_DEBUG_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_DEBUG_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-malloc-debug.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(MALLOC_DEBUG_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_DEBUG_LIB)

$(MALLOC_DEBUG_AUDIT): $(MALLOC_DEBUG)
	@$(BUILD_STEP) $(LOGS)/audit-malloc-debug.log \
	    $(PYTHON) scripts/elf-audit.py --map $(MALLOC_DEBUG).map $(MALLOC_DEBUG)
	@touch $@
	@echo "malloc-debug: audited"

malloc-debug-run: $(MALLOC_DEBUG_AUDIT) $(MALLOC_DEBUG_UBSAN_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/malloc-debug-test.sh

libc-test-debug: $(LIBC_TEST_DEBUG_AUDIT)

malloc-debug: $(MALLOC_DEBUG_AUDIT)

# Allocator scaling and differential tests (D-121).

$(OBJ)/malloc-test/malloc.o: sloplibc/src/malloc.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-malloc-test-malloc.log \
	    $(CC) $(CFLAGS) -DSLOP_MALLOC_TEST=1 -c -o $@ $<

$(OBJ)/malloc-test/malloc-debug.o: sloplibc/src/malloc.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-malloc-test-malloc-debug.log \
	    $(CC) $(CFLAGS) -DSLOP_MALLOC_DEBUG=1 -DSLOP_MALLOC_TEST=1 -c -o $@ $<

$(OBJ)/malloc-test/malloc-ubsan.o: sloplibc/src/malloc.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-malloc-test-malloc-ubsan.log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOP_MALLOC_TEST=1 -c -o $@ $<

$(OBJ)/malloc-test/malloc-ubsan-debug.o: sloplibc/src/malloc.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-malloc-test-malloc-ubsan-debug.log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOP_MALLOC_DEBUG=1 -DSLOP_MALLOC_TEST=1 -c -o $@ $<

# $(1): program name, $(2): test object, $(3): instrumented allocator object,
# $(4): start.o, $(5): the library variant whose malloc.o the allocator object replaces.
define MALLOC_TEST_PROGRAM
$(BIN)/$(1): $(2) $(3) $(4) $(5)
	@mkdir -p $$(dir $$@)
	@$$(BUILD_STEP) $$(LOGS)/link-$(1).log \
	    $$(CC) $$(LDFLAGS) -Wl,-Map=$$@.map -o $$@ $(2) $(4) $(3) $(5)

$(BUILD)/.audit-$(1): $(BIN)/$(1) scripts/elf-audit.py
	@$$(BUILD_STEP) $$(LOGS)/audit-$(1).log \
	    $$(PYTHON) scripts/elf-audit.py --map $(BIN)/$(1).map $(BIN)/$(1)
	@touch $$@
	@echo "$(1): audited"
endef

$(eval $(call MALLOC_TEST_PROGRAM,malloc-test,$(OBJ)/tests/sloplibc/malloc-test.o $(OBJ)/tests/sloplibc/malloc-test-probe.o,$(OBJ)/malloc-test/malloc.o,$(SLOPLIBC_START),$(SLOPLIBC_LIB)))
$(eval $(call MALLOC_TEST_PROGRAM,malloc-test-debug,$(OBJ)/tests-debug/sloplibc/malloc-test.o $(OBJ)/tests-debug/sloplibc/malloc-test-probe.o,$(OBJ)/malloc-test/malloc-debug.o,$(SLOPLIBC_START),$(SLOPLIBC_DEBUG_LIB)))
$(eval $(call MALLOC_TEST_PROGRAM,malloc-test-ubsan,$(OBJ)/ubsan/tests/sloplibc/malloc-test.o $(OBJ)/ubsan/tests/sloplibc/malloc-test-probe.o,$(OBJ)/malloc-test/malloc-ubsan.o,$(SLOPLIBC_UBSAN_START),$(SLOPLIBC_UBSAN_LIB)))
$(eval $(call MALLOC_TEST_PROGRAM,malloc-test-ubsan-debug,$(OBJ)/ubsan/tests-debug/sloplibc/malloc-test.o $(OBJ)/ubsan/tests-debug/sloplibc/malloc-test-probe.o,$(OBJ)/malloc-test/malloc-ubsan-debug.o,$(SLOPLIBC_UBSAN_START),$(SLOPLIBC_UBSAN_DEBUG_LIB)))

malloc-test: $(MALLOC_TEST_AUDITS)

malloc-test-run: $(MALLOC_TEST_AUDITS) $(SLOPLIBC_LIB) $(SLOPLIBC_DEBUG_LIB) \
                 $(SLOPLIBC_UBSAN_LIB) $(SLOPLIBC_UBSAN_DEBUG_LIB)
	@BUILD="$(BUILD)" scripts/tests/malloc-test.sh

# ---------------------------------------------------------------------------
# Stage 3: slopinit, slopctl and sloplog

$(OBJ)/slopinit/%.o: slopinit/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopinit-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopinit -Isloplog -c -o $@ $<

$(OBJ)/sloplog/%.o: sloplog/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-sloplog-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Isloplog -c -o $@ $<

$(SLOPINIT): $(SLOPINIT_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPINIT_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPINIT_AUDIT): $(SLOPINIT)
	@$(BUILD_STEP) $(LOGS)/audit-slopinit.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPINIT).map $(SLOPINIT)
	@touch $@
	@echo "slopinit: audited"

$(SLOPCTL): $(SLOPCTL_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopctl.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPCTL_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPCTL_AUDIT): $(SLOPCTL)
	@$(BUILD_STEP) $(LOGS)/audit-slopctl.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPCTL).map $(SLOPCTL)
	@touch $@
	@echo "slopctl: audited"

$(SLOPLOGD): $(SLOPLOGD_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloplogd.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPLOGD_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPLOGD_AUDIT): $(SLOPLOGD)
	@$(BUILD_STEP) $(LOGS)/audit-sloplogd.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPLOGD).map $(SLOPLOGD)
	@touch $@
	@echo "sloplogd: audited"

$(SLOPLOG): $(SLOPLOG_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloplog.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPLOG_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPLOG_AUDIT): $(SLOPLOG)
	@$(BUILD_STEP) $(LOGS)/audit-sloplog.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPLOG).map $(SLOPLOG)
	@touch $@
	@echo "sloplog: audited"

$(OBJ)/tests/sloplog/%.o: tests/sloplog/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-journal-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(JOURNAL_TEST_IMPL): sloplog/journal.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-journal-test-impl.log \
	    $(CC) $(CFLAGS) -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(JOURNAL_TEST): $(JOURNAL_TEST_OBJ) $(JOURNAL_TEST_IMPL) $(SLOPLIBC_START) \
                 $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-journal-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(JOURNAL_TEST_OBJ) $(JOURNAL_TEST_IMPL) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(JOURNAL_TEST_AUDIT): $(JOURNAL_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-journal-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(JOURNAL_TEST).map $(JOURNAL_TEST)
	@touch $@
	@echo "journal-test: audited"

journal-test: $(JOURNAL_TEST_AUDIT)

$(RATELIMIT_TEST): $(RATELIMIT_TEST_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-ratelimit-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(RATELIMIT_TEST_UBSAN): $(RATELIMIT_TEST_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) \
                         $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-ratelimit-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(RATELIMIT_TEST_AUDIT) $(RATELIMIT_TEST_UBSAN_AUDIT): $(BUILD)/.audit-%: $(BIN)/% \
                                                       scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "$*: audited"

ratelimit-test: $(RATELIMIT_TEST_AUDIT) $(RATELIMIT_TEST_UBSAN_AUDIT)

# Stage 6 #7/#8: journal record parser fuzz harness in the default, debug and UBSan
# builds. The corpus is generated deterministically by tests/sloplog/gen.
$(OBJ)/tests-debug/sloplog/%.o: tests/sloplog/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-debug-journal-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOP_MALLOC_DEBUG=1 -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(OBJ)/tests-debug/sloplog/journal-test-impl.o: sloplog/journal.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-debug-journal-impl.log \
	    $(CC) $(CFLAGS) -DSLOP_MALLOC_DEBUG=1 -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(JOURNAL_FUZZ): $(JOURNAL_FUZZ_OBJ) $(JOURNAL_TEST_IMPL) $(SLOPLIBC_START) \
                 $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-journal-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(JOURNAL_FUZZ_DEBUG): $(JOURNAL_FUZZ_DEBUG_OBJ) $(JOURNAL_FUZZ_DEBUG_IMPL) \
                       $(SLOPLIBC_START) $(SLOPLIBC_DEBUG_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-journal-fuzz-debug.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(OBJ)/ubsan/tests/sloplog/%.o: tests/sloplog/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-journal-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(OBJ)/ubsan/tests/sloplog/journal-test-impl.o: sloplog/journal.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-journal-impl.log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPLOG_TEST -Isloplog -c -o $@ $<

$(JOURNAL_FUZZ_UBSAN): $(JOURNAL_FUZZ_UBSAN_OBJ) $(JOURNAL_FUZZ_UBSAN_IMPL) \
                       $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-journal-fuzz-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(JOURNAL_FUZZ_AUDIT): $(JOURNAL_FUZZ)
	@$(BUILD_STEP) $(LOGS)/audit-journal-fuzz.log \
	    $(PYTHON) scripts/elf-audit.py --map $(JOURNAL_FUZZ).map $(JOURNAL_FUZZ)
	@touch $@
	@echo "journal-fuzz: audited"

$(JOURNAL_FUZZ_DEBUG_AUDIT): $(JOURNAL_FUZZ_DEBUG)
	@$(BUILD_STEP) $(LOGS)/audit-journal-fuzz-debug.log \
	    $(PYTHON) scripts/elf-audit.py --map $(JOURNAL_FUZZ_DEBUG).map \
	    $(JOURNAL_FUZZ_DEBUG)
	@touch $@
	@echo "journal-fuzz-debug: audited"

$(JOURNAL_FUZZ_UBSAN_AUDIT): $(JOURNAL_FUZZ_UBSAN)
	@$(BUILD_STEP) $(LOGS)/audit-journal-fuzz-ubsan.log \
	    $(PYTHON) scripts/elf-audit.py --map $(JOURNAL_FUZZ_UBSAN).map \
	    $(JOURNAL_FUZZ_UBSAN)
	@touch $@
	@echo "journal-fuzz-ubsan: audited"

journal-fuzz: $(JOURNAL_FUZZ_AUDIT) $(JOURNAL_FUZZ_DEBUG_AUDIT) \
              $(JOURNAL_FUZZ_UBSAN_AUDIT)

journal-fuzz-run: journal-fuzz
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" scripts/tests/journal-fuzz-test.sh

$(OBJ)/tests/slopinit/%.o: tests/slopinit/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopinit-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopinit -c -o $@ $<

$(SLOPINIT_TEST): $(SLOPINIT_TEST_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPINIT_TEST_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPINIT_TEST_AUDIT): $(SLOPINIT_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopinit-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPINIT_TEST).map $(SLOPINIT_TEST)
	@touch $@
	@echo "slopinit-test: audited"

slopinit: $(SLOPINIT_AUDIT)

$(OBJ)/slopbox/%.o: slopbox/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopbox-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopbox -c -o $@ $<

$(SLOPBOX): $(SLOPBOX_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopbox.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPBOX_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPBOX_AUDIT): $(SLOPBOX)
	@$(BUILD_STEP) $(LOGS)/audit-slopbox.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPBOX).map $(SLOPBOX)
	@touch $@
	@echo "slopbox: audited"

slopbox: $(SLOPBOX_AUDIT)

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

.PHONY: gfx-wayland-test gfx-x11-test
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

$(OBJ)/slopnet/%.o: slopnet/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopnet-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopnet -c -o $@ $<

$(SLOPNET): $(SLOPNET_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopnet.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPNET_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPNET_AUDIT): $(SLOPNET) scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-slopnet.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPNET).map $(SLOPNET)
	@touch $@
	@echo "slopnet: audited"

slopnet: $(SLOPNET_AUDIT)

$(OBJ)/ubsan/slopnet/%.o: slopnet/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopnet-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopnet -c -o $@ $<

$(OBJ)/ubsan/tests/slopnet/%.o: tests/slopnet/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopnet-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopnet -c -o $@ $<

$(SLOPNET_PARSER_TEST): $(SLOPNET_PARSER_TEST_OBJS) $(SLOPLIBC_UBSAN_START) \
                        $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopnet-parser-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPNET_PARSER_TEST_AUDIT): $(SLOPNET_PARSER_TEST) scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-slopnet-parser-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "slopnet-parser-test: audited"

slopnet-parser-test: $(SLOPNET_PARSER_TEST_AUDIT)

$(RESOLV_TEST): $(RESOLV_TEST_OBJ) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-resolv-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(RESOLV_TEST_AUDIT): $(RESOLV_TEST) scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-resolv-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "resolv-test: audited"

resolv-test: $(RESOLV_TEST_AUDIT)

$(OBJ)/slopsh/%.o: slopsh/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopsh-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(SLOPSH): $(SLOPSH_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopsh.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPSH_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPSH_AUDIT): $(SLOPSH) scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-slopsh.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPSH).map $(SLOPSH)
	@touch $@
	@echo "slopsh: audited"

slopsh: $(SLOPSH_AUDIT)

$(SLOPSH_FAULT_OBJ): tests/slopsh/fd-faults.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopsh-fd-faults.log $(CC) $(CFLAGS) -c -o $@ $<

$(SLOPSH_FAULT_TEST): $(SLOPSH_OBJS) $(SLOPSH_FAULT_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopsh-fault-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map,--wrap=close,--wrap=sh_dup,--wrap=setsid,--wrap=fork -o $@ $^

$(SLOPSH_FAULT_AUDIT): $(SLOPSH_FAULT_TEST) scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-slopsh-fault-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPSH_FAULT_TEST).map $(SLOPSH_FAULT_TEST)
	@touch $@

$(OBJ)/ubsan/slopsh/%.o: slopsh/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopsh-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -c -o $@ $<

$(SLOPSH_UBSAN_FAULT_OBJ): tests/slopsh/fd-faults.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopsh-fd-faults.log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -c -o $@ $<

$(SLOPSH_UBSAN_FAULT): wrap_flags := -Wl,--wrap=close,--wrap=sh_dup,--wrap=setsid,--wrap=fork
$(SLOPSH_UBSAN_FAULT): $(SLOPSH_UBSAN_FAULT_OBJ)

$(SLOPSH_UBSAN) $(SLOPSH_UBSAN_FAULT): $(SLOPSH_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) \
                                      $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-$(notdir $@).log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map $(wrap_flags) -o $@ $^

$(SLOPSH_UBSAN_AUDITS): $(BUILD)/.audit-%: $(BIN)/% scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "$*: audited"

slopsh-ubsan: $(SLOPSH_UBSAN_AUDITS)

# ---------------------------------------------------------------------------
# slopcc (Stage 8 #14, D-095)

$(OBJ)/slopcc/%.o: slopcc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopcc-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(OBJ)/ubsan/slopcc/%.o: slopcc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopcc-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -c -o $@ $<

$(OBJ)/ubsan/tests/slopcc/%.o: tests/slopcc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopcc-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopcc -c -o $@ $<

$(SLOPCC): $(SLOPCC_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcc.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPCC_UBSAN): $(SLOPCC_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcc-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPCC_PP_FUZZ): $(SLOPCC_PP_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcc-pp-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPCC_PARSE_FUZZ): $(SLOPCC_PARSE_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcc-parse-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPCC_SEMA_FUZZ): $(SLOPCC_SEMA_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopcc-sema-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPLD): $(SLOPLD_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopld.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPLD_UBSAN): $(SLOPLD_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopld-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPARC): $(SLOPARC_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloparc.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPARC_UBSAN): $(SLOPARC_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloparc-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(CC_COMMAND): $(CC_COMMAND_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB) | $(CC_ROOT_FILES)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-cc.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(CC_COMMAND_UBSAN): $(CC_COMMAND_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-cc-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(BUILD)/include:
	@mkdir -p $(dir $@)
	@ln -sfn $(abspath sloplibc/include) $@

$(LIBDIR)/start.o: $(SLOPLIBC_START)
	@mkdir -p $(dir $@)
	@cp $< $@

$(SLOPLD_FUZZ): $(SLOPLD_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopld-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPAS): $(SLOPAS_OBJS) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopas.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPAS_UBSAN): $(SLOPAS_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopas-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPAS_AUDITS): $(BUILD)/.audit-%: $(BIN)/% scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "$*: audited"

$(SLOPAS_FUZZ): $(SLOPAS_FUZZ_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopas-fuzz.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

slopas: $(SLOPAS_AUDITS)

$(SLOPCC_AUDITS): $(BUILD)/.audit-%: $(BIN)/% scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*.log $(PYTHON) scripts/elf-audit.py --map $<.map $<
	@touch $@
	@echo "$*: audited"

slopcc: $(SLOPCC_AUDITS)

# Stage 6 criterion 8: UBSan trap builds of slopinit, slopctl, sloplogd, slopbox,
# slopuser, login and passwd (plus the passwd/slopuser test builds so the full code runs
# on the host). The probes in ubsan-trap-test.sh check every *-ubsan binary for traps and
# for a UBSan library in its linker map.

$(OBJ)/ubsan/slopgfx/%.o: slopgfx/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopgfx-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopgfx -c -o $@ $<

$(SLOPGFX_UBSAN): $(SLOPGFX_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopgfx-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(OBJ)/ubsan/slopinit/%.o: slopinit/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopinit-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopinit -Isloplog -c -o $@ $<

$(OBJ)/ubsan/sloplog/%.o: sloplog/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-sloplog-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Isloplog -c -o $@ $<

$(OBJ)/ubsan/slopbox/%.o: slopbox/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopbox-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopbox -c -o $@ $<

$(OBJ)/ubsan/slopuser/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopuser-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopuser -Islopcrypto/include -c -o $@ $<

$(OBJ)/ubsan/slopuser-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopuser-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPUSER_TEST=1 -Islopuser \
	    -Islopcrypto/include -c -o $@ $<

$(OBJ)/ubsan/passwd-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-passwd-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPPASSWD_TEST=1 -Islopuser \
	    -Islopcrypto/include -Isloplibc/src -c -o $@ $<

$(SLOPINIT_UBSAN): $(SLOPINIT_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPCTL_UBSAN): $(SLOPCTL_UBSAN_OBJ) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopctl-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPLOGD_UBSAN): $(SLOPLOGD_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-sloplogd-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPBOX_UBSAN): $(SLOPBOX_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopbox-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPUSER_UBSAN): $(SLOPUSER_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) \
                   $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPUSER_TEST_UBSAN): $(SLOPUSER_TEST_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) \
                        $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(LOGIN_UBSAN): $(LOGIN_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) \
                $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(PASSWD_UBSAN): $(PASSWD_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) \
                 $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(PASSWD_TEST_UBSAN): $(PASSWD_TEST_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) \
                      $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(UBSAN_COMPONENT_AUDITS): $(BUILD)/.audit-%-ubsan: $(BIN)/%-ubsan scripts/elf-audit.py
	@$(BUILD_STEP) $(LOGS)/audit-$*-ubsan.log \
	    $(PYTHON) scripts/elf-audit.py --map $<.map $<
	$(no_test_hooks)
	@touch $@
	@echo "$*-ubsan: audited"

slopinit-ubsan: $(SLOPINIT_UBSAN_AUDIT)
slopctl-ubsan: $(SLOPCTL_UBSAN_AUDIT)
sloplogd-ubsan: $(SLOPLOGD_UBSAN_AUDIT)
slopbox-ubsan: $(SLOPBOX_UBSAN_AUDIT)
slopuser-ubsan: $(SLOPUSER_UBSAN_AUDIT)
slopuser-test-ubsan: $(SLOPUSER_TEST_UBSAN_AUDIT)
login-ubsan: $(LOGIN_UBSAN_AUDIT)
passwd-ubsan: $(PASSWD_UBSAN_AUDIT)
passwd-test-ubsan: $(PASSWD_TEST_UBSAN_AUDIT)
ubsan-components: $(UBSAN_COMPONENT_AUDITS)

# Host suites run against the instrumented binaries where their path needs no root.
slopbox-test-ubsan: $(SLOPBOX_UBSAN_AUDIT) $(SLOPBOX_GUARD_TEST_AUDIT) \
                    $(SLOPBOX_PS_RACE_TEST_AUDIT) $(SLOPBOX_FIND_RACE_TEST_AUDIT)
	@mkdir -p $(BUILD)/test/ubsan-bin
	@ln -sf $(SLOPBOX_UBSAN) $(BUILD)/test/ubsan-bin/slopbox
	@BUILD="$(BUILD)" BOX="$(BUILD)/test/ubsan-bin/slopbox" PYTHON="$(PYTHON)" \
	    SLOPBOX_TEST_WORK="$(BUILD)/test/slopbox-ubsan" scripts/tests/slopbox-test.sh

slopuser-test-ubsan-run: $(SLOPUSER_UBSAN_AUDIT) $(SLOPUSER_TEST_UBSAN_AUDIT)
	@BUILD="$(BUILD)" PROD="$(SLOPUSER_UBSAN)" \
	    SLOPUSER_TEST_BIN="$(SLOPUSER_TEST_UBSAN)" scripts/tests/slopuser-test.sh

passwd-test-ubsan-run: $(PASSWD_UBSAN_AUDIT) $(PASSWD_TEST_UBSAN_AUDIT) \
                       $(SLOPUSER_AUTH_TEST_AUDIT)
	@BUILD="$(BUILD)" PROD="$(PASSWD_UBSAN)" \
	    PASSWD_TEST_BIN="$(PASSWD_TEST_UBSAN)" scripts/tests/passwd-test.sh

sloplog-test-ubsan: $(SLOPLOGD_UBSAN_AUDIT) $(SLOPLOG_AUDIT) $(JOURNAL_TEST_AUDIT) \
                    $(RATELIMIT_TEST_UBSAN_AUDIT) $(LOGFWD_TEST_AUDIT)
	@BUILD="$(BUILD)" SLOPLOG_LOGD="$(SLOPLOGD_UBSAN)" \
	    SLOPLOG_RATELIMIT_TEST="$(RATELIMIT_TEST_UBSAN)" \
	    $(PYTHON) scripts/tests/sloplog-test.py

$(OBJ)/tests/slopbox/%.o: tests/slopbox/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopbox-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopbox -c -o $@ $<

$(OBJ)/tests/slopgfx/%.o: tests/slopgfx/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopgfx-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopgfx -c -o $@ $<

$(SLOPBOX_GUARD_TEST): $(SLOPBOX_GUARD_TEST_OBJ) $(OBJ)/slopbox/common.o \
                        $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopbox-guard-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPBOX_GUARD_TEST_OBJ) $(OBJ)/slopbox/common.o \
	    $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPBOX_GUARD_TEST_AUDIT): $(SLOPBOX_GUARD_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopbox-guard-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPBOX_GUARD_TEST).map \
	    $(SLOPBOX_GUARD_TEST)
	@touch $@
	@echo "slopbox-guard-test: audited"

slopbox-guard-test: $(SLOPBOX_GUARD_TEST_AUDIT)

$(SLOPBOX_PS_RACE_TEST): $(SLOPBOX_PS_RACE_TEST_OBJ) $(OBJ)/slopbox/proc.o \
                          $(OBJ)/slopbox/common.o $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopbox-ps-race-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPBOX_PS_RACE_TEST_OBJ) $(OBJ)/slopbox/proc.o $(OBJ)/slopbox/common.o \
	    $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPBOX_PS_RACE_TEST_AUDIT): $(SLOPBOX_PS_RACE_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopbox-ps-race-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPBOX_PS_RACE_TEST).map \
	    $(SLOPBOX_PS_RACE_TEST)
	@touch $@
	@echo "slopbox-ps-race-test: audited"

slopbox-ps-race-test: $(SLOPBOX_PS_RACE_TEST_AUDIT)

$(SLOPBOX_FIND_RACE_TEST): $(SLOPBOX_FIND_RACE_TEST_OBJ) $(SLOPLIBC_START) \
                            $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopbox-find-race-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPBOX_FIND_RACE_TEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPBOX_FIND_RACE_TEST_AUDIT): $(SLOPBOX_FIND_RACE_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopbox-find-race-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPBOX_FIND_RACE_TEST).map \
	    $(SLOPBOX_FIND_RACE_TEST)
	@touch $@
	@echo "slopbox-find-race-test: audited"

slopbox-find-race-test: $(SLOPBOX_FIND_RACE_TEST_AUDIT)
slopctl: $(SLOPCTL_AUDIT)
sloplogd: $(SLOPLOGD_AUDIT)
sloplog: $(SLOPLOG_AUDIT)
slopinit-test: $(SLOPINIT_TEST_AUDIT)

$(LOGFWD_TEST_IMPL): slopinit/logfwd.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-logfwd-test-impl.log \
	    $(CC) $(CFLAGS) -DSLOPLOG_TEST -Isloplibc/src -Isloplog -c -o $@ $<

$(LOGFWD_TEST): $(LOGFWD_TEST_OBJ) $(LOGFWD_TEST_IMPL) $(OBJ)/slopinit/util.o \
                $(OBJ)/slopinit/supervise.o $(OBJ)/slopinit/service.o \
                $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-logfwd-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(LOGFWD_TEST_OBJ) $(LOGFWD_TEST_IMPL) $(OBJ)/slopinit/util.o \
	    $(OBJ)/slopinit/supervise.o $(OBJ)/slopinit/service.o \
	    $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGFWD_TEST_AUDIT): $(LOGFWD_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-logfwd-test.log \
	    $(PYTHON) scripts/elf-audit.py --map $(LOGFWD_TEST).map $(LOGFWD_TEST)
	@touch $@
	@echo "logfwd-test: audited"

logfwd-test: $(LOGFWD_TEST_AUDIT)

$(SLOPINIT_SELFTEST): $(SLOPINIT_SELFTEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit-selftest.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPINIT_SELFTEST_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPINIT_SELFTEST_AUDIT): $(SLOPINIT_SELFTEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopinit-selftest.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPINIT_SELFTEST).map $(SLOPINIT_SELFTEST)
	@touch $@
	@echo "slopinit-selftest: audited"

$(SLOPINIT_SERVICE): $(SLOPINIT_SERVICE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopinit-test-service.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPINIT_SERVICE_OBJ) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPINIT_SERVICE_AUDIT): $(SLOPINIT_SERVICE)
	@$(BUILD_STEP) $(LOGS)/audit-slopinit-test-service.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPINIT_SERVICE).map $(SLOPINIT_SERVICE)
	@touch $@
	@echo "slopinit-test-service: audited"

slopinit-selftest: $(SLOPINIT_SELFTEST_AUDIT)
slopinit-test-service: $(SLOPINIT_SERVICE_AUDIT)

# ---------------------------------------------------------------------------
# Stage 0 toolchain probe (kept as a regression check for the flags)

$(OBJ)/toolchain-probe/%.o: tests/toolchain/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-probe-$(notdir $@).log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(OBJ)/toolchain-probe/start.o: tests/toolchain/start.S
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-probe-start.o.log \
	    $(CC) $(CFLAGS) -c -o $@ $<

$(PROBE): $(PROBE_OBJS)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-$(notdir $@).log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $(PROBE_OBJS)

# The Rust probe uses nothing but core (no sloplibc): it checks the production
# rustc and linker flags on their own, and the audit's self-test builds variants of it.
$(PROBE_RUST): tests/toolchain/probe-rust.rs
	@mkdir -p $(dir $@) $(OBJ)/toolchain-probe-rust
	@$(BUILD_STEP) $(LOGS)/rustc-toolchain-probe-rust.log \
	    $(RUSTC) $(RUSTFLAGS) $(RUSTLINK) --out-dir $(OBJ)/toolchain-probe-rust \
	    -C link-arg=-Map=$@.map --emit=link=$@ $<

toolchain-check: $(PROBE) $(PROBE_RUST)
	@$(BUILD_STEP) $(LOGS)/audit-$(notdir $(PROBE)).log \
	    $(PYTHON) scripts/elf-audit.py --map $(PROBE).map $(PROBE)
	@$(BUILD_STEP) $(LOGS)/run-$(notdir $(PROBE)).log $(PROBE)
	@$(BUILD_STEP) $(LOGS)/audit-$(notdir $(PROBE_RUST)).log \
	    $(RUST_AUDIT) --map $(PROBE_RUST).map $(PROBE_RUST)
	@$(BUILD_STEP) $(LOGS)/run-$(notdir $(PROBE_RUST)).log $(PROBE_RUST)
	@echo "toolchain-check: PASS (clean, audited, runs on host)"

# ---------------------------------------------------------------------------
# initramfs and QEMU

initramfs: $(INITRAMFS)

$(INITRAMFS): $(SLOPHELLO_AUDIT) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-slophello.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(SLOPHELLO) $@ $(ROOTFS)

libc-test-initramfs: $(LIBC_TEST_INITRAMFS)

$(LIBC_TEST_INITRAMFS): $(LIBC_TEST_AUDIT) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-libc-test.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(LIBC_TEST) $@ $(ROOTFS_TEST)

libc-test-ubsan-initramfs: $(LIBC_TEST_UBSAN_INITRAMFS)

slopinit-initramfs: $(SLOPINIT_INITRAMFS)

$(SLOPINIT_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                       $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                       $(SLOPINIT_SELFTEST_AUDIT) \
                       $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                       $(SLOPINIT_IDENTITY) \
                       scripts/mkcpio.py $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                       $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPINIT_CONFIG) $@ $(ROOTFS_SLOPINIT)

slopinit-reboot-initramfs: $(SLOPINIT_REBOOT_INITRAMFS)

$(SLOPINIT_REBOOT_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                        $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                        $(SLOPINIT_SELFTEST_AUDIT) \
                       $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                       $(SLOPINIT_IDENTITY) \
                       scripts/mkcpio.py $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                       $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-reboot.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_SELFTEST_MODE=reboot \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPINIT_CONFIG) $@ $(ROOTFS_SLOPINIT_REBOOT)

slopinit-sigterm-initramfs: $(SLOPINIT_SIGTERM_INITRAMFS)

$(SLOPINIT_SIGTERM_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                         $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                         $(SLOPINIT_SELFTEST_AUDIT) \
                       $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                       $(SLOPINIT_IDENTITY) \
                       scripts/mkcpio.py $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                       $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-sigterm.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_SELFTEST_MODE=sigterm \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPINIT_CONFIG) $@ $(ROOTFS_SLOPINIT_SIGTERM)

slopinit-sigint-initramfs: $(SLOPINIT_SIGINT_INITRAMFS)

$(SLOPINIT_SIGINT_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                        $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                        $(SLOPINIT_SELFTEST_AUDIT) \
                       $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                       $(SLOPINIT_IDENTITY) \
                       scripts/mkcpio.py $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                       $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-sigint.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_SELFTEST_MODE=sigint \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPINIT_CONFIG) $@ $(ROOTFS_SLOPINIT_SIGINT)

slopinit-nolog-initramfs: $(SLOPINIT_NOLOG_INITRAMFS)

$(SLOPINIT_NOLOG_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                       $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                       $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                       $(SLOPINIT_SELFTEST_AUDIT) \
                       $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                       $(SLOPINIT_IDENTITY) \
                       scripts/mkcpio.py $(wildcard $(SLOPINIT_NOLOG_CONFIG)/available/*.conf) \
                       $(wildcard $(SLOPINIT_NOLOG_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-nolog.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_SELFTEST_MODE=nolog SLOPINIT_NO_SLOPLOGD=1 \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPINIT_NOLOG_CONFIG) $@ $(ROOTFS_SLOPINIT_NOLOG)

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

# Console login image (Stage 6 #5b): logger plus the getty unit, with the test
# passwd/group/shadow databases and home directories from the overlay.
login-initramfs: $(LOGIN_INITRAMFS)

$(LOGIN_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                    $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                    $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                    $(SLOPSH_SMOKE) $(SLOPINIT_SELFTEST_AUDIT) \
                    $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                    scripts/mkcpio.py $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                    $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                    $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-login.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(LOGIN_CONFIG) $@ $(ROOTFS_LOGIN)

login-initramfs-test: $(LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/login-initramfs-test.py \
	    $(LOGIN_INITRAMFS) $(LOGIN_CONFIG) $(LOGIN_OVERLAY)

# Termios-survival regression image (issue #135): the console-login image plus the
# test-only helper that leaves a corrupted terminal state behind.
login-survivor-initramfs: $(LOGIN_SURVIVOR_INITRAMFS)

$(LOGIN_SURVIVOR_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                    $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                    $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                    $(LOGIN_SURVIVOR_AUDIT) \
                    $(SLOPSH_SMOKE) $(SLOPINIT_SELFTEST_AUDIT) \
                    $(SLOPINIT_SERVICE_AUDIT) scripts/make-slopinit-initramfs.sh \
                    scripts/mkcpio.py $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                    $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                    $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-login-survivor.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=login-tty-survivor \
	    SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(LOGIN_CONFIG) $@ $(ROOTFS_LOGIN_SURVIVOR)

# Issue #119: console-login image plus the test-only passwd-lock-probe helper, used
# by run-test-passwd-lock to test signal permissions on the real setuid passwd.
passwd-lock-initramfs: $(PASSWD_LOCK_INITRAMFS)

$(PASSWD_LOCK_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                          $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) \
                          $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                          $(PASSWD_LOCK_PROBE_AUDIT) $(SLOPUSER_AUDIT) $(SLOPSH_SMOKE) \
                          $(SLOPINIT_SELFTEST_AUDIT) $(SLOPINIT_SERVICE_AUDIT) \
                          scripts/make-slopinit-initramfs.sh scripts/mkcpio.py \
                          $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                          $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                          $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-passwd-lock.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" SLOPINIT_EXTRA_BINS="passwd-lock-probe slopuser" \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(LOGIN_CONFIG) $@ $(ROOTFS_PASSWD_LOCK)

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

# Stage 6 criterion 8: the slopinit and login images rebuilt with the UBSan binaries.
slopinit-ubsan-initramfs: $(SLOPINIT_UBSAN_INITRAMFS)

$(SLOPINIT_UBSAN_INITRAMFS): $(UBSAN_BIN_STAMP) $(SLOPSH_SMOKE) \
                             scripts/make-slopinit-initramfs.sh $(SLOPINIT_IDENTITY) \
                             scripts/mkcpio.py \
                             $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                             $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopinit-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(UBSAN_BIN) $(SLOPINIT_CONFIG) \
	    $@ $(ROOTFS_SLOPINIT_UBSAN)

login-ubsan-initramfs: $(LOGIN_UBSAN_INITRAMFS)

$(LOGIN_UBSAN_INITRAMFS): $(UBSAN_BIN_STAMP) $(SLOPSH_SMOKE) \
                          scripts/make-slopinit-initramfs.sh scripts/mkcpio.py \
                          $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                          $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                          $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(BUILD_STEP) $(LOGS)/initramfs-login-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(UBSAN_BIN) $(LOGIN_CONFIG) \
	    $@ $(ROOTFS_LOGIN_UBSAN)

slopnet-initramfs: $(SLOPNET_INITRAMFS)

# Track the selection by content, not the selected kernel's mtime alone. An
# older-dated kernel must invalidate modules and all images that contain them.
.PHONY: net-kernel-selection-force
net-kernel-selection-force:

$(NET_KMODS)/selected-kernel: net-kernel-selection-force scripts/kernel-module.py
	@$(PYTHON) scripts/kernel-module.py --select "$(KERNEL)" $(NET_KMODS) $(NET_MODULES)

$(NET_KMODS)/load-order: scripts/kernel-module.py scripts/kernel-version.py \
                         $(NET_KMODS)/selected-kernel $(wildcard $(KERNEL))
	@$(BUILD_STEP) $(LOGS)/kmods-net.log \
	    $(PYTHON) scripts/kernel-module.py "$(KERNEL)" $(NET_KMODS) $(NET_MODULES)

.PHONY: gpu-kernel-selection-force
gpu-kernel-selection-force:

$(GPU_KMODS)/selected-kernel: gpu-kernel-selection-force scripts/kernel-module.py
	@$(PYTHON) scripts/kernel-module.py --select "$(KERNEL)" $(GPU_KMODS) $(GPU_MODULES)

$(GPU_KMODS)/load-order: scripts/kernel-module.py scripts/kernel-version.py \
                         $(GPU_KMODS)/selected-kernel $(wildcard $(KERNEL))
	@$(BUILD_STEP) $(LOGS)/kmods-gpu.log \
	    $(PYTHON) scripts/kernel-module.py "$(KERNEL)" $(GPU_KMODS) $(GPU_MODULES)

$(SLOPNET_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                      $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                      $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(SLOPINIT_IDENTITY) \
                      $(SLOPINIT_SELFTEST_AUDIT) $(SLOPINIT_SERVICE_AUDIT) $(SLOPNET_AUDIT) \
                      $(NET_KMODS)/load-order scripts/make-slopinit-initramfs.sh \
                      scripts/mkcpio.py $(wildcard $(SLOPNET_CONFIG)/available/*.conf) \
                      $(wildcard $(SLOPNET_CONFIG)/enabled/*.conf) \
                      $(shell find $(SLOPNET_GUEST) $(SLOPNET_GUEST)-static -type f 2>/dev/null)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopnet.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=slopnet \
	    SLOPINIT_OVERLAY="$(SLOPNET_GUEST) $(SLOPNET_GUEST)-static" \
	    SLOPINIT_KMODS=$(NET_KMODS) \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPNET_CONFIG) $@ $(ROOTFS_SLOPNET)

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

slopnet-dhcp-initramfs: $(SLOPNET_DHCP_INITRAMFS)

$(SLOPNET_DHCP_INITRAMFS): $(SLOPINIT_AUDIT) $(SLOPCTL_AUDIT) $(SLOPLOGD_AUDIT) \
                      $(SLOPLOG_AUDIT) $(SLOPBOX_AUDIT) $(SLOPSH_AUDIT) $(SLOPSH_SMOKE) \
                      $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(SLOPINIT_IDENTITY) \
                      $(SLOPINIT_SELFTEST_AUDIT) $(SLOPINIT_SERVICE_AUDIT) $(SLOPNET_AUDIT) \
                      $(NET_KMODS)/load-order scripts/make-slopinit-initramfs.sh \
                      scripts/mkcpio.py $(wildcard $(SLOPNET_DHCP_CONFIG)/available/*.conf) \
                      $(wildcard $(SLOPNET_DHCP_CONFIG)/enabled/*.conf) \
                      $(shell find $(SLOPNET_GUEST) $(SLOPNET_GUEST)-dhcp -type f 2>/dev/null)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopnet-dhcp.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=slopnet \
	    SLOPINIT_OVERLAY="$(SLOPNET_GUEST) $(SLOPNET_GUEST)-dhcp" \
	    SLOPINIT_KMODS=$(NET_KMODS) \
	    scripts/make-slopinit-initramfs.sh $(BIN) $(SLOPNET_DHCP_CONFIG) $@ \
	    $(ROOTFS_SLOPNET_DHCP)

$(LIBC_TEST_UBSAN_INITRAMFS): $(LIBC_TEST_UBSAN_AUDIT) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-libc-test-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(LIBC_TEST_UBSAN) $@ $(ROOTFS_TEST_UBSAN)

# Boot slopinit with an interactive slopsh on the console. Quit with `slopctl poweroff`
# (or Ctrl-A X); a shell that exits is restarted by slopinit.
run: $(RUN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(RUN_INITRAMFS)" \
	    QEMU_NET="-nic user,model=virtio-net-pci" \
	    QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= scripts/run-qemu.sh run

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

run-slopsh: run

run-login: $(LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(LOGIN_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
	    scripts/run-qemu.sh run

# The console-login image with the UBSan binaries. Its own target: run-login's recipe
# sets INITRAMFS itself, so an inherited INITRAMFS cannot select this image (#101).
run-login-ubsan: $(LOGIN_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(LOGIN_UBSAN_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
	    scripts/run-qemu.sh run

run-login-survivor: $(LOGIN_SURVIVOR_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(LOGIN_SURVIVOR_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
	    scripts/run-qemu.sh run

run-slophello: $(INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(INITRAMFS)" \
	    QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= scripts/run-qemu.sh run

run-test: $(INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slophello)" scripts/run-qemu.sh test

run-test-libc: $(LIBC_TEST_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(LIBC_TEST_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" QEMU_SMP=2 LABEL="QEMU boot (libc-test)" BANNER="libc-test: PASS" \
	    scripts/run-qemu.sh test

run-test-slopinit: $(SLOPINIT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    scripts/run-qemu.sh test

run-test-slopinit-ubsan: $(SLOPINIT_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_UBSAN_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit UBSan)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    scripts/run-qemu.sh test

run-test-slopinit-reboot: $(SLOPINIT_REBOOT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_REBOOT_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit reboot)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    EXPECT=reboot scripts/run-qemu.sh test

run-test-slopinit-sigterm: $(SLOPINIT_SIGTERM_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_SIGTERM_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit SIGTERM)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    EXPECT=poweroff scripts/run-qemu.sh test

run-test-slopinit-sigint: $(SLOPINIT_SIGINT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_SIGINT_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,120)" LABEL="QEMU boot (slopinit SIGINT)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    EXPECT=reboot scripts/run-qemu.sh test

run-test-slopinit-nolog: $(SLOPINIT_NOLOG_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPINIT_NOLOG_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" LABEL="QEMU boot (slopinit without sloplogd)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    EXPECT=poweroff scripts/run-qemu.sh test

# Drive the actual default boot over its serial console.
run-test-slopsh: $(RUN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-slopsh: KERNEL is not set (make run-test-slopsh KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(RUN_INITRAMFS)" TIMEOUT="$(call qemu_timeout,120)" \
	    $(PYTHON) scripts/tests/slopsh-console-test.py "$(MAKE_COMMAND)"

$(SLOPBOX_FIND_RACE_INITRAMFS): $(SLOPBOX_FIND_RACE_TEST_AUDIT) $(SLOPBOX_AUDIT) \
                                scripts/tests/slopbox-find-race-test.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-slopbox-find-race.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/tests/slopbox-find-race-test.sh "$(BUILD)" $@

run-test-slopbox-find-race: $(SLOPBOX_FIND_RACE_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPBOX_FIND_RACE_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slopbox find race)" BANNER="slopbox-find-race: PASS" \
	    FAIL_PATTERN="slopbox-find-race: FAIL" scripts/run-qemu.sh test

run-test-libc-ubsan: $(LIBC_TEST_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(LIBC_TEST_UBSAN_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" QEMU_SMP=2 LABEL="QEMU boot (libc-test-ubsan)" BANNER="libc-test: PASS" \
	    scripts/run-qemu.sh test

# libc-test of the slopcc build (14i, D-145): sloplibc and the test built, assembled,
# archived and linked by slopcc, slopas, sloparc and slopld; default and debug allocator.
# slopcc does not optimise, so its build's suites have deadlines of their own where D-081's
# rule needs longer ones (README §17); the default build's suites keep theirs.
run-test-libc-slopcc: $(SLOPCC_LIBC_TEST_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LIBC_TEST_INITRAMFS)" TIMEOUT="$(call qemu_timeout,90)" \
	    QEMU_SMP=2 \
	    LABEL="QEMU boot (libc-test, slopcc build)" BANNER="libc-test: PASS" \
	    scripts/run-qemu.sh test

run-test-libc-slopcc-debug: $(SLOPCC_LIBC_TEST_DEBUG_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LIBC_TEST_DEBUG_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,870)" QEMU_SMP=2 \
	    LABEL="QEMU boot (libc-test-debug, slopcc build)" BANNER="libc-test: PASS" \
	    scripts/run-qemu.sh test

# 14j (D-149): the GCC suites' QEMU boots on images of the slopcc build (README §17).
run-test-slopcc: $(SLOPCC_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPCC_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" LABEL="QEMU boot (slophello, slopcc build)" scripts/run-qemu.sh test

run-test-slopinit-slopcc: $(SLOPCC_SLOPINIT_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_SLOPINIT_INITRAMFS)" TIMEOUT="$(call qemu_timeout,150)" \
	    LABEL="QEMU boot (slopinit, slopcc build)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    scripts/run-qemu.sh test

# The console-login image of the slopcc build; its own target, as run-login-ubsan (#101).
run-login-slopcc: $(SLOPCC_LOGIN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LOGIN_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
	    scripts/run-qemu.sh run

run-test-login-slopcc: $(SLOPCC_LOGIN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login-slopcc: KERNEL is not set (make run-test-login-slopcc KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(SLOPCC_LOGIN_INITRAMFS)" \
	    RUN_TARGET=run-login-slopcc TIMEOUT="$(call qemu_timeout,3480)" \
	    LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),360)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),360)" \
	    LABEL="console login on ttyS0, slopcc build (make run-test-login-slopcc)" \
	    $(PYTHON) scripts/tests/login-console-test.py "$(MAKE_COMMAND)"

run-test-slopnet-slopcc: $(SLOPCC_SLOPNET_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_SLOPNET_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slopnet, slopcc build)" $(PYTHON) scripts/tests/slopnet-qemu-test.py

run-test-stage6-system-slopcc: $(SLOPCC_STAGE6_ROOT_IMAGE)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-system-slopcc: KERNEL is not set (make run-test-stage6-system-slopcc KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(SLOPCC_STAGE6_ROOT_IMAGE)" \
	    TIMEOUT="$(call qemu_timeout,1980)" \
	    LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),360)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),360)" \
	    LABEL="Stage 6 #9 two-boot system integration (slopcc build)" \
	    $(PYTHON) scripts/tests/stage6-system-test.py

# The UBSan QEMU suites of the slopcc build (14k, D-150): the GCC build's four UBSan
# suites on images of the slopcc build's UBSan programs, with deadlines of their own by
# D-081's rule (README §16; run-test-images-test pins both).
run-test-libc-ubsan-slopcc: $(SLOPCC_LIBC_TEST_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LIBC_TEST_UBSAN_INITRAMFS)" TIMEOUT="$(call qemu_timeout,90)" QEMU_SMP=2 \
	    LABEL="QEMU boot (libc-test-ubsan, slopcc build)" BANNER="libc-test: PASS" \
	    scripts/run-qemu.sh test

run-test-slopinit-ubsan-slopcc: $(SLOPCC_SLOPINIT_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_SLOPINIT_UBSAN_INITRAMFS)" TIMEOUT="$(call qemu_timeout,150)" \
	    LABEL="QEMU boot (slopinit UBSan, slopcc build)" \
	    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
	    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
	    UNEXPECTED_PATTERN="slopinit: umount " \
	    scripts/run-qemu.sh test

# The UBSan console-login image of the slopcc build; its own target, as run-login-ubsan.
run-login-ubsan-slopcc: $(SLOPCC_LOGIN_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPCC_LOGIN_UBSAN_INITRAMFS)" QEMU_DISPLAY= QEMU_QMP= APPEND_EXTRA= \
	    scripts/run-qemu.sh run

run-test-login-ubsan-slopcc: $(SLOPCC_LOGIN_UBSAN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login-ubsan-slopcc: KERNEL is not set (make run-test-login-ubsan-slopcc KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(SLOPCC_LOGIN_UBSAN_INITRAMFS)" \
	    RUN_TARGET=run-login-ubsan-slopcc \
	    TIMEOUT="$(call qemu_timeout,3990)" LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),375)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),375)" \
	    LABEL="UBSan console login on ttyS0, slopcc build (make run-test-login-ubsan-slopcc)" \
	    $(PYTHON) scripts/tests/login-console-test.py "$(MAKE_COMMAND)"

run-test-stage6-system-ubsan-slopcc: $(SLOPCC_STAGE6_ROOT_IMAGE_UBSAN)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-system-ubsan-slopcc: KERNEL is not set (make run-test-stage6-system-ubsan-slopcc KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(SLOPCC_STAGE6_ROOT_IMAGE_UBSAN)" \
	    TIMEOUT="$(call qemu_timeout,2040)" LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),375)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),375)" \
	    LABEL="Stage 6 #9 two-boot system integration (UBSan binaries, slopcc build)" \
	    $(PYTHON) scripts/tests/stage6-system-test.py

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

# Drive the console login image: failed, locked and successful logins, the session
# environment, setuid passwd, logout back to the prompt and the failure journal.
run-test-login: $(LOGIN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login: KERNEL is not set (make run-test-login KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(LOGIN_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,360)" $(PYTHON) scripts/tests/login-console-test.py \
	    "$(MAKE_COMMAND)"

# Termios state survives logout and can lock out the next user (issue #135).
run-test-login-termios: $(LOGIN_SURVIVOR_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login-termios: KERNEL is not set (make run-test-login-termios KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(LOGIN_SURVIVOR_INITRAMFS)" RUN_TARGET=run-login-survivor \
	    TIMEOUT="$(call qemu_timeout,360)" $(PYTHON) scripts/tests/login-termios-test.py \
	    "$(MAKE_COMMAND)"

# Issue #119: the real setuid passwd protected from its caller while it holds the account
# lock (D-196), driven through the test-only passwd-lock-probe in
# QEMU with two CPUs.
run-test-passwd-lock: $(PASSWD_LOCK_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-passwd-lock: KERNEL is not set (make run-test-passwd-lock KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(PASSWD_LOCK_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,540)" \
	    $(PYTHON) scripts/tests/passwd-lock-console-test.py

run-test-login-ubsan: $(LOGIN_UBSAN_INITRAMFS)
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-login-ubsan: KERNEL is not set (make run-test-login-ubsan KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" INITRAMFS="$(LOGIN_UBSAN_INITRAMFS)" \
	    RUN_TARGET=run-login-ubsan \
	    TIMEOUT="$(call qemu_timeout,660)" LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),70)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),70)" \
	    LABEL="UBSan console login on ttyS0 (make run-test-login-ubsan)" \
	    $(PYTHON) scripts/tests/login-console-test.py "$(MAKE_COMMAND)"

# QEMU user networking with a virtio card; the runner serves TCP on the host side.
run-test-slopnet: $(SLOPNET_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPNET_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" $(PYTHON) scripts/tests/slopnet-qemu-test.py

# The same checks with eth0 configured by slopnet dhcp from QEMU's DHCP server.
run-test-slopnet-dhcp: $(SLOPNET_DHCP_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPNET_DHCP_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slopnet DHCP)" $(PYTHON) scripts/tests/slopnet-qemu-test.py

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

run-test-stage6-system-ubsan: stage6-root-image-ubsan
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-system-ubsan: KERNEL is not set (make run-test-stage6-system-ubsan KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE_UBSAN)" \
	    TIMEOUT="$(call qemu_timeout,270)" LOGIN_TIMEOUT="$(or $(LOGIN_TIMEOUT),70)" \
	    FAILED_LOGIN_TIMEOUT="$(or $(FAILED_LOGIN_TIMEOUT),70)" \
	    LABEL="Stage 6 #9 two-boot system integration (UBSan binaries)" \
	    $(PYTHON) scripts/tests/stage6-system-test.py

# Kill the VM mid-write on the journaled root, three times, and boot again (D-080).
run-test-stage6-crash: stage6-root-image
	@if [ -z "$(KERNEL)" ]; then \
	    echo "run-test-stage6-crash: KERNEL is not set (make run-test-stage6-crash KERNEL=...)" >&2; \
	    exit 1; \
	fi
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" IMAGE="$(STAGE6_ROOT_IMAGE)" \
	    TIMEOUT="$(call qemu_timeout,480)" $(PYTHON) scripts/tests/stage6-crash-test.py

# Every QEMU suite. Fails if any suite fails; new suites are added here. The suites are
# prerequisites, so `make -j4 run-tests` boots several guests at a time (D-189).
run-tests: run-test-slopbox-find-race run-test-login-termios run-test-passwd-lock run-test run-test-libc run-test-libc-ubsan run-test-slopinit \
           run-test-slopinit-reboot run-test-slopinit-sigterm run-test-slopinit-sigint \
           run-test-slopinit-nolog run-test-slopsh run-test-vga run-test-vga-shell \
           run-test-gfx run-test-login run-test-slopnet run-test-slopnet-dhcp \
           run-test-stage6-disk run-test-stage6-system run-test-stage6-crash \
           run-test-userdb-recovery run-test-rust run-test-spam-unit run-test-spam-core \
           run-test-spam-sandbox run-test-spam-build run-test-spam-repo \
           run-test-spam-http run-test-spam-https run-test-spam-publish \
           run-test-slopinit-ubsan run-test-login-ubsan run-test-stage6-system-ubsan \
           .WAIT run-test-libc-slopcc run-test-libc-slopcc-debug \
           run-test-slopcc run-test-slopinit-slopcc run-test-login-slopcc \
           run-test-slopnet-slopcc run-test-stage6-system-slopcc \
           run-test-libc-ubsan-slopcc run-test-slopinit-ubsan-slopcc \
           run-test-login-ubsan-slopcc run-test-stage6-system-ubsan-slopcc \
           run-test-slopcc-package

# ---------------------------------------------------------------------------
# Tests

slophello-test: $(SLOPHELLO)
	@BUILD="$(BUILD)" scripts/tests/slophello-test.sh

slopfetch-test: $(SLOPFETCH_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/slopfetch-test.py

initramfs-test: $(INITRAMFS) $(LIBC_TEST_INITRAMFS) $(LIBC_TEST_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" scripts/tests/initramfs-test.sh

run-qemu-test:
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" KERNEL_DEFAULT="$(KERNEL)" \
	    scripts/tests/run-qemu-test.sh

# Check kernel-specific network packaging without booting synthetic fixtures.
.PHONY: kernel-module-test rust-version-test run-network-test
kernel-module-test: $(SLOPSH_INITRAMFS) $(SLOPNET_AUDIT)
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" $(PYTHON) scripts/tests/kernel-module-test.py

# Check the supported Rust versions using scratch compiler executables.
rust-version-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/rust-version-test.py

# Check the default runner network options without booting a guest.
run-network-test:
	@BUILD="$(BUILD)" MAKE="$(MAKE_COMMAND)" $(PYTHON) scripts/tests/run-network-test.py

# The console suites through their real make targets, using a fake QEMU (#101).
console-image-test: $(LOGIN_INITRAMFS) $(LOGIN_UBSAN_INITRAMFS) $(LOGIN_SURVIVOR_INITRAMFS) \
                    $(SLOPSH_INITRAMFS) $(VGA_LOGIN_INITRAMFS) $(VGA_INITRAMFS)
	@BUILD="$(BUILD)" MAKE="$(MAKE)" scripts/tests/console-image-test.sh

# The generated maths constants must match their generator (D-018).
math-consts-check:
	@mkdir -p $(BUILD)/test
	@$(BUILD_STEP) $(LOGS)/math-consts-check.log \
	    sh -c '$(PYTHON) -I sloplibc/gen/gen-math-consts.py > $(BUILD)/test/math-consts.c'
	@if cmp -s $(BUILD)/test/math-consts.c sloplibc/src/math-consts.c; then \
	    echo "math-consts-check: PASS (sloplibc/src/math-consts.c matches its generator)"; \
	else \
	    echo "math-consts-check: FAIL: sloplibc/src/math-consts.c differs from gen-math-consts.py output" >&2; \
	    exit 1; \
	fi

repro-check:
	@BUILD="$(BUILD)" scripts/tests/repro-test.sh

analyze: clippy
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" CLIPPY_ROOTS="$(CLIPPY_ROOTS)" \
	    scripts/analyze.sh

analyze-test:
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" \
	    scripts/tests/analyze-test.sh

mkcpio-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/mkcpio-test.py

# Every $(BIN) initramfs must depend on each binary make-slopinit-initramfs.sh packs
# (a dry run against an empty build directory; the gfx image once missed getty).
initramfs-deps-test:
	@$(PYTHON) scripts/tests/initramfs-deps-test.py "$(MAKE)"

# Every run-* rule's INITRAMFS/IMAGE is made by one of its prerequisites (Stage 8 #14j).
run-test-images-test:
	@$(PYTHON) scripts/tests/run-test-images-test.py "$(MAKE)"

# The limits of the component suites, for GCC's build and slopcc's (Stage 8 #14j, D-149).
component-limits-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/component-limits-test.py "$(MAKE)"

# Whitespace-only build/archive selectors of the component suites must fail (#392).
component-selectors-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/component-selectors-test.py

# SLOPSH_LEFT_OUT applies only to D-149's three small-stack tests on the unoptimised
# slopcc build; another test, another build or an empty selection is refused (#393).
slopsh-left-out-test:
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/slopsh-left-out-test.py "$(MAKE)"

# The slopcc slopsh suites' SLOPSH_SPAM is absolute even with a relative BUILD (issue #394).
slopsh-spam-path-test:
	@$(PYTHON) scripts/tests/slopsh-spam-path-test.py "$(MAKE)"

# run-tests runs the slopcc build's QEMU suites after the default build's (Stage 8 #14j).
run-tests-order-test:
	@$(PYTHON) scripts/tests/run-tests-order-test.py

# Every C and assembly object's dependency file must be read, or a header change
# leaves the object stale (make's own database and a dry run; builds nothing).
object-deps-test:
	@$(PYTHON) scripts/tests/object-deps-test.py "$(MAKE)"

# The guard that keeps "refused without privilege" cases off a privileged host (#84).
hostcaps-test:
	@$(PYTHON) scripts/tests/hostcaps-test.py

# Decision records: unique numbers and an index that matches the headings (D-122).
decisions-check:
	@$(PYTHON) scripts/check-decisions.py docs

.PHONY: attribution-test
attribution-test:
	@BUILD="$(BUILD)" $(PYTHON) -B scripts/tests/attribution-test.py

decisions-check-test:
	@$(PYTHON) scripts/tests/decisions-check-test.py

# The SPAM test fixture's message helpers: an HTTP status, never a port that contains it.
httpfixture-test:
	@$(PYTHON) scripts/tests/httpfixture-test.py

slopinit-test-run: $(SLOPINIT_TEST_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/slopinit-test.sh

logfwd-test-run: $(LOGFWD_TEST_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/logfwd-test.py

slopbox-test: $(SLOPBOX_AUDIT) $(SLOPBOX_GUARD_TEST_AUDIT) $(SLOPBOX_PS_RACE_TEST_AUDIT) \
              $(SLOPBOX_FIND_RACE_TEST_AUDIT)
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" scripts/tests/slopbox-test.sh

# The completion hook tests (D-137) also run the real spam.
slopsh-test: $(SLOPSH_AUDIT) $(SLOPSH_FAULT_AUDIT) $(SLOPBOX_AUDIT) $(BUILD)/.audit-spam
	@BUILD="$(BUILD)" $(PYTHON) tests/slopsh/test_slopsh.py

slopsh-test-ubsan: slopsh-ubsan $(SLOPBOX_AUDIT) $(BUILD)/.audit-spam
	@BUILD="$(BUILD)" SLOPSH_UBSAN=1 $(PYTHON) tests/slopsh/test_slopsh.py

slopsh-fuzz: slopsh-ubsan
	@BUILD="$(BUILD)" $(PYTHON) tests/slopsh/fuzz_slopsh.py

# slopcc: directive and macro cases with exact expected output or diagnostics, run on
# slopcc and slopcc-ubsan; the token-by-token comparison with $(CC) -E on every C and
# assembly source the audited binaries compile; generated inputs (docs/slopcc/README.md).
slopcc-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" $(PYTHON) tests/slopcc/test_slopcc.py

slopcc-diff: $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/diff_gcc.py

slopcc-fuzz: $(BUILD)/.audit-slopcc-pp-fuzz $(BUILD)/.audit-slopcc
	@mkdir -p $(BUILD)/test/slopcc/fuzz
	@timeout $$($(PYTHON) tests/slopcc/limits.py slopcc-fuzz) $(SLOPCC_PP_FUZZ) $(SLOPCC_FUZZ_CASES) -w$(BUILD)/test/slopcc/fuzz \
	    -x$(SLOPCC_TOOLS)/slopcc -Isloplibc/include -Isloplibc/arch/x86_64 -Islopinit -Isloplog \
	    $(SLOPCC_FUZZ_SOURCES)

# The parser (14b): syntax-tree cases and malformed inputs with exact expected output,
# on slopcc and slopcc-ubsan; every C source of every component and test program parsed
# with its build's options, the declared types checked by $(CC); generated inputs.
slopcc-parse-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/test_parse.py

slopcc-parse: $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/parse_sources.py

# slopcc semantic analysis (14c, D-113): analysed-tree cases and constraint cases on
# slopcc and slopcc-ubsan.
slopcc-sema-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/test_sema.py

# Every C source of every component and test program analysed with its build's
# options; layouts, enumerators and declared types checked by $(CC); wrong programs.
slopcc-sema: $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/sema_sources.py

# Generated probe programs: expression types, constant values and layouts against $(CC).
slopcc-sema-diff: $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" CC="$(CC)" $(PYTHON) tests/slopcc/sema_diff.py

# Generated inputs through preprocessing, parsing, analysis and --dump-types (UBSan).
slopcc-sema-fuzz: $(BUILD)/.audit-slopcc-sema-fuzz
	@rm -rf $(BUILD)/test/slopcc/sema-fuzz
	@mkdir -p $(BUILD)/test/slopcc/sema-fuzz/gcc
	@timeout 900 $(SLOPCC_SEMA_FUZZ) $(SLOPCC_SEMA_FUZZ_CASES) \
	    -w$(BUILD)/test/slopcc/sema-fuzz -Isloplibc/include -Isloplibc/arch/x86_64 \
	    -Islopinit -Isloplog $(filter %.c,$(SLOPCC_FUZZ_SOURCES))
	@CC="$(CC)" $(PYTHON) tests/slopcc/sema_fuzz_gcc_check.py $(BUILD)/test/slopcc/sema-fuzz/gcc

# slopcc code generation (14d, D-140; docs/slopcc/README.md §10 "Tests").
# slopcc -S over every real C source: compiled and assembled, or refused by reason; and
# slopcc -c, whose object must be slopas's of that assembly.
slopcc-codegen-sources: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(BUILD)/.audit-slopas
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/codegen_sources.py

# The IR dumps, every refusal of the border, the driver's output handling and the
# limits, on slopcc and slopcc-ubsan.
slopcc-codegen-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(BUILD)/.audit-slopas
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/test_codegen.py

# Generated programs without undefined behaviour, built by slopcc and by GCC, the
# results compared; slopcc-ubsan must give the same assembly. The self-test first checks
# that a GCC -O2 disagreement outside the fuzzer's table of known ones fails.
slopcc-codegen-fuzz: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/codegen_fuzz_selftest.py
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/codegen_fuzz.py

# The transformations of -O1 on the IR and the emitted code, the cases they leave
# alone, the options and a table of folded expressions (14l, README §18).
slopcc-opt-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(BUILD)/.audit-slopas \
                 $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" LDFLAGS="$(LDFLAGS)" \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/test_opt.py

# Every slopcc suite again with -O1 (14l, README §18): SLOPCC_OPT adds the option to
# each slopcc compile the suites make, except those that pin unoptimised output. The
# plain runs are prerequisites, so the two never share a scratch directory under -j.
SLOPCC_OPT_SUITES := slopcc-run-test slopcc-abi-matrix slopcc-codegen-test \
                     slopcc-codegen-sources slopcc-float-consts slopcc-codegen-fuzz \
                     slopcc-ubsan-test slopcc-ubsan-fuzz slopcc-ubsan-sources \
                     slopcc-libc-math slopcc-ubsan-libc
slopcc-opt-suites: $(SLOPCC_OPT_SUITES)
	@for t in $(SLOPCC_OPT_SUITES); do \
	    echo "slopcc-opt-suites: $$t with SLOPCC_OPT=-O1"; \
	    SLOPCC_OPT=-O1 $(MAKE) --no-print-directory $$t || exit 1; \
	done
	@echo "slopcc-opt-suites: PASS ($(words $(SLOPCC_OPT_SUITES)) suites with -O1)"

# The instruction-counting QEMU plugin and its test (14l, README §18): a build-time
# tool for slopcc's measured gain. qemu-insn-count-check compiles the plugin with QEMU's
# installed qemu-plugin.h to check its own declarations of the API against it.
QEMU_INSN_COUNT := $(BUILD)/tools/qemu-insn-count.so
QEMU_PLUGIN_CFLAGS ?= -I/usr/include/glib-2.0 -I/usr/lib/glib-2.0/include
qemu-insn-count: $(QEMU_INSN_COUNT)
$(QEMU_INSN_COUNT): scripts/qemu-insn-count.c
	@mkdir -p $(dir $@)
	$(CC) -std=c17 -O2 -Wall -Wextra -Werror -fPIC -shared -fvisibility=hidden \
	    -fno-stack-protector -nostdlib -o $@ $<
qemu-insn-count-check: scripts/qemu-insn-count.c
	@$(CC) -std=c17 -Wall -Wextra -Werror -DQIC_CHECK_HEADER $(QEMU_PLUGIN_CFLAGS) \
	    -fsyntax-only $<
	@echo "qemu-insn-count-check: PASS (the plugin's API declarations match qemu-plugin.h)"
qemu-insn-count-test: $(QEMU_INSN_COUNT) qemu-insn-count-check $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" AS="$(AS)" LD="$(LD)" QEMU_INSN_COUNT="$(QEMU_INSN_COUNT)" \
	    $(PYTHON) tests/slopcc/insn_count_test.py

# The same generated programs built by slopcc -O1 and by slopcc unoptimised, the results
# compared (14l, README §18); slopcc-ubsan -O1 must give the same assembly as slopcc -O1.
slopcc-codegen-fuzz-opt: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" LDFLAGS="$(LDFLAGS)" FUZZ_OPT_DIFF=1 \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/codegen_fuzz.py

# Floating constants and constant expressions (14e, README §13): the bytes of generated
# static objects, slopcc's against GCC's.
slopcc-float-consts: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan
	@BUILD="$(BUILD)" CC="$(CC)" $(PYTHON) tests/slopcc/float_consts.py

# The run-test corpus tests/slopcc/run/: each program built by slopcc (assembled and
# linked by the GNU tools against sloplibc) and by GCC, both ELF-audited and run, their
# output and status compared with the expected ones; slopcc-ubsan must give the same
# assembly.
slopcc-run-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/test_run.py
	@$(PYTHON) tests/slopcc/test_run_selftest.py

# The ABI matrix (14f, README §14): generated calls covering every argument and
# return class, by value and variadic, between slopcc- and GCC-compiled code in both
# directions, the values checked at run time.
slopcc-abi-matrix: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/abi_matrix.py

# cc (slopcc-001, README §21): programs built with one command from an installed tree like
# the slopcc package's, the same bytes as with the separate commands; errors and options.
slopcc-cc-test: $(BUILD)/.audit-cc $(BUILD)/.audit-cc-ubsan $(BUILD)/.audit-slopcc \
                $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld $(BUILD)/.audit-sloparc \
                $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/test_cc.py

# 14k (README §16): the trap-on-undefined-behaviour instrumentation. The options, IR
# dumps, and one case program per check, built by slopcc with and without UBSAN_FLAGS
# and by GCC with them (the oracle), each case run and its outcome compared.
slopcc-ubsan-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" UBSAN_FLAGS="$(UBSAN_FLAGS)" \
	    LDFLAGS="$(LDFLAGS)" SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/test_ubsan.py

# 14k: every real C source compiled by slopcc with and without UBSAN_FLAGS, both
# assembled by GNU as; prints the size cost of the checks.
slopcc-ubsan-sources: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" UBSAN_FLAGS="$(UBSAN_FLAGS)" \
	    $(PYTHON) tests/slopcc/ubsan_sources.py

# 14k: libc-test's UBSan build compiled by slopcc, linked against GCC's UBSan sloplibc
# and against one whose C members are slopcc's too; run by scripts/tests/libc-test.sh
# beside GCC's UBSan builds, which it must behave like. The links need --wrap=free
# like $(LIBC_TEST)'s.
slopcc-ubsan-libc: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(LIBC_TEST_UBSAN_AUDIT) \
                   $(LIBC_TEST_UBSAN_DEBUG_AUDIT) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB) \
                   $(SLOPLIBC_UBSAN_DEBUG_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" AR="$(AR)" UBSAN_FLAGS="$(UBSAN_FLAGS)" LDFLAGS="$(LDFLAGS) -Wl,--wrap=free" \
	    SLOPLIBC_UBSAN_START="$(SLOPLIBC_UBSAN_START)" SLOPLIBC_UBSAN_LIB="$(SLOPLIBC_UBSAN_LIB)" \
	    SLOPLIBC_UBSAN_DEBUG_LIB="$(SLOPLIBC_UBSAN_DEBUG_LIB)" LIBC_TEST_SRCS="$(LIBC_TEST_SRCS)" \
	    $(PYTHON) tests/slopcc/ubsan_libc.py

# 14k's differential fuzzer: generated programs whose undefined behaviour is known by
# construction (or which have none), slopcc's trap or no trap compared with GCC's.
slopcc-ubsan-fuzz: $(BUILD)/.audit-slopcc $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" CFLAGS="$(CFLAGS)" UBSAN_FLAGS="$(UBSAN_FLAGS)" \
	    LDFLAGS="$(LDFLAGS)" SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    $(PYTHON) tests/slopcc/ubsan_fuzz.py

# 14e's second acceptance test, which needed 14f (README §13, §14): libc-test linked
# against sloplibc with its maths and printf compiled by slopcc, and run. The links need
# --wrap=free like $(LIBC_TEST)'s: libc-test-env.c defines __wrap_free.
slopcc-libc-math: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopcc-ubsan $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(LIBC_TEST_OBJS)
	@BUILD="$(BUILD)" CC="$(CC)" AR="$(AR)" LDFLAGS="$(LDFLAGS) -Wl,--wrap=free" \
	    SLOPLIBC_START="$(SLOPLIBC_START)" SLOPLIBC_LIB="$(SLOPLIBC_LIB)" \
	    LIBC_TEST_OBJS="$(LIBC_TEST_OBJS)" $(PYTHON) tests/slopcc/libc_math.py

# The slopcc build of sloplibc and libc-test (14i, D-145, README §15) and of every other
# C component (14j, D-149, README §17; variables SLOPB_*):
# scripts/slopcc-libc.mk run and checked by scripts/slopcc-build.py, which writes
# SLOPB_STAMP (SLOPB/.built, the hashes of the checked files) only when the check passes.
$(SLOPB_STAMP): $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                $(BUILD)/.audit-sloparc $(addprefix $(SLOPB_TOOLS)/,slopcc slopas sloparc slopld) \
                $(SLOPB_SRCS) $(SLOPB_HEADERS) Makefile \
                scripts/slopcc-libc.mk scripts/slopcc-build.py scripts/slopcc-record.sh
	@$(PYTHON) scripts/slopcc-build.py build $(SLOPB) scripts/slopcc-libc.mk all \
	    --name slopcc-libc --sources "$(SLOPB_SRCS)" --source-dirs "$(SLOPB_SOURCE_DIRS)" \
	    --outputs "$(SLOPB_START) $(SLOPB_LIB) $(SLOPB_DEBUG_LIB) $(SLOPB_LIBC_TEST) $(SLOPB_LIBC_TEST_DEBUG) $(SLOPB_CRYPTO_LIB) $(SLOPB_UBSAN_START) $(SLOPB_UBSAN_LIBS) $(addprefix $(SLOPB)/bin/,$(SLOPB_ALL_PROGRAMS))" \
	    $(foreach t,slopcc slopas sloparc slopld,--tool $(t)=$(SLOPB_TOOLS)/$(t)) \
	    SLOPB=$(SLOPB) SLOPB_OPT=$(SLOPB_OPT) \
	    SLOPB_CPPFLAGS="$(SLOPB_CPPFLAGS)" SLOPB_LIBC_OBJS="$(SLOPB_LIBC_OBJS)" \
	    SLOPB_LIBC_DEBUG_OBJS="$(SLOPB_LIBC_DEBUG_OBJS)" \
	    SLOPB_LIBC_TEST_OBJS="$(SLOPB_LIBC_TEST_OBJS)" \
	    SLOPB_LIBC_TEST_DEBUG_OBJS="$(SLOPB_LIBC_TEST_DEBUG_OBJS)" $(SLOPB_COMPONENT_VARS)

# The ELF audit of the two programs, outside the restricted build (it compiles nothing).
# A static pattern rule over the stamps, not a pattern rule: slopcc-diff and
# slopld-diff take every `.audit-*` target of `make -pq` as a stamp to build. The account
# tools' stamps have the rule below (14j), so they are left out here.
$(filter-out $(SLOPB_ACCOUNT_AUDITS),$(SLOPB_AUDITS)): $(BUILD)/.audit-slopb$(SLOPB_OPT)-%: \
        $(SLOPB_STAMP) scripts/elf-audit.py
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/audit-slopb$(SLOPB_OPT)-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPB)/bin/$*.map $(SLOPB)/bin/$*
	@touch $@
	@echo "slopcc-libc: $*: audited"

# The account tools that go into images (14j): the audit and, as in the GCC build, no
# test-only hook (D-083); both outside the restricted build (they compile nothing).
$(SLOPB_ACCOUNT_AUDITS): $(BUILD)/.audit-slopb$(SLOPB_OPT)-%: $(SLOPB_STAMP) scripts/elf-audit.py \
                         scripts/check-no-test-hooks.sh
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/audit-slopb$(SLOPB_OPT)-$*.log \
	    $(PYTHON) scripts/elf-audit.py --map $(SLOPB)/bin/$*.map $(SLOPB)/bin/$*
	@$(BUILD_STEP) $(LOGS)/test-hooks-slopb$(SLOPB_OPT)-$*.log \
	    scripts/check-no-test-hooks.sh $(SLOPB)/bin/$*
	@touch $@
	@echo "slopcc-libc: $*: audited, no test hooks"

slopcc-libc: $(SLOPB_STAMP) $(SLOPB_AUDITS)
	@$(SLOPB_VERIFY)

# libc-test of the slopcc build on the host, as libc-test-run runs the GCC build's.
slopcc-libc-test: $(SLOPB_AUDITS)
	@$(SLOPB_VERIFY)
	@BUILD="$(BUILD)" \
	    LIBC_TEST_SUITES="slopcc=$(SLOPB_LIBC_TEST) slopcc-debug=$(SLOPB_LIBC_TEST_DEBUG)" \
	    scripts/tests/libc-test.sh

# Every object, archive and program of the slopcc build (sloplibc and libc-test since
# 14i, every other C component since 14j) against the GCC build's: slopas against GNU as
# on the same assembly, symbols and data against GCC's objects, the archives' members,
# the programs' linked members and global symbols.
slopcc-libc-compare: $(SLOPB_AUDITS) $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(SLOPLIBC_DEBUG_LIB) \
                     $(LIBC_TEST_AUDIT) $(LIBC_TEST_DEBUG_AUDIT) $(SLOPCRYPTO_LIB) \
                     $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB) $(SLOPLIBC_UBSAN_DEBUG_LIB) \
                     $(SLOPCRYPTO_UBSAN_LIB) \
                     $(addprefix $(BUILD)/.audit-,$(filter-out thread-fault,$(SLOPB_ALL_PROGRAMS))) \
                     $(THREAD_FAULT)
	@$(SLOPB_VERIFY)
	@BUILD="$(BUILD)" SLOPB="$(SLOPB)" $(PYTHON) tests/slopcc/libc_compare.py

# The build check against small builds that try to get other tools' code in (14i).
slopcc-build-check-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                         $(BUILD)/.audit-sloparc
	@BUILD="$(BUILD)" CC="$(CC)" $(PYTHON) tests/slopcc/slopcc_build_check_test.py
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" $(PYTHON) tests/slopcc/slopcc_libc_target_test.py

# The comparison against pairs of small builds that differ in one property each (14i).
slopcc-libc-compare-test: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                          $(BUILD)/.audit-sloparc
	@BUILD="$(BUILD)" CC="$(CC)" AR="$(AR)" $(PYTHON) tests/slopcc/libc_compare_test.py

# Two clean slopcc builds of sloplibc byte-identical; apart from repro-check and last in
# make check, so that a failure of the slopcc build hides no default-build result (14i,
# D-145 choice 13).
slopcc-libc-repro:
	@BUILD="$(BUILD)" SLOPCC_REPRO_PROGRAMS="$(sort $(SLOPB_ALL_PROGRAMS))" \
	    scripts/tests/slopcc-repro-test.sh

slopcc-libc-initramfs: $(SLOPCC_LIBC_TEST_INITRAMFS) $(SLOPCC_LIBC_TEST_DEBUG_INITRAMFS)

$(SLOPCC_LIBC_TEST_INITRAMFS): $(SLOPB_AUDITS) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-libc-test.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(SLOPB_LIBC_TEST) $@ $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-libc-test

$(SLOPCC_LIBC_TEST_DEBUG_INITRAMFS): $(SLOPB_AUDITS) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-libc-test-debug.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(SLOPB_LIBC_TEST_DEBUG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-libc-test-debug

# 14l (D-151, README §18): the stage-2 compiler and assembler, slopcc and slopas compiled
# by slopcc with -O0 and with -O1 (and linked against a sloplibc built the same way),
# each in its own tree SLOPCC2-O0 and SLOPCC2-O1, made and checked by the same
# scripts/slopcc-build.py from scripts/slopcc-stage2.mk; make slopcc-opt-gain measures
# them. The sources: every C or assembly source of their objects and of libsloplibc.a.
# Since 14m (D-152, README §19) the trees also hold slopld and sloparc: the whole
# toolchain, stage 2 of the self-hosting check below.
SLOPCC2      := $(abspath $(BUILD))/slop-stage2
SLOPCC2_OBJS := $(sort $(SLOPLIBC_OBJS) $(SLOPLIBC_START) $(SLOPCC_OBJS) $(SLOPAS_OBJS) \
                  $(SLOPLD_OBJS) $(SLOPARC_OBJS) $(CC_COMMAND_OBJS))
SLOPCC2_SRCS := $(foreach o,$(patsubst $(OBJ)/%.o,%,$(SLOPCC2_OBJS)),\
                  $(firstword $(wildcard $(o).c $(o).S)))
SLOPCC2_HEADERS := $(sort $(wildcard sloplibc/include/*.h sloplibc/include/*/*.h \
                     sloplibc/arch/x86_64/*.h sloplibc/src/*.h slopcc/*.h))
# The directories the stage-2 builds read (D-151 choice 24), by 14j's rule: the top
# directories of their sources (slopcc, sloplibc) and of their -I options (sloplibc,
# slopinit, sloplog; no stage-2 source reads a header of the last two), and scripts
# for the makefile. The driver replays from a copy of them, so one left out fails the
# replay.
SLOPCC2_SOURCE_DIRS := slopcc sloplibc slopinit sloplog scripts
# The outputs and the make variables of a stage tree: $(call slopcc2_vars,DIR,LEVEL).
slopcc_tools = $(addprefix $(1)/bin/,slopcc slopas slopld sloparc cc)
slopcc2_vars = SLOPB=$(1) SLOPB_OPT=-$(2) SLOPB_CPPFLAGS="$(SLOPB_CPPFLAGS)" \
    SLOPB_LIBC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPLIBC_OBJS))" \
    SLOPB_SLOPCC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPCC_OBJS))" \
    SLOPB_SLOPAS_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPAS_OBJS))" \
    SLOPB_SLOPLD_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPLD_OBJS))" \
    SLOPB_SLOPARC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(SLOPARC_OBJS))" \
    SLOPB_CC_OBJS="$(patsubst $(OBJ)/%,$(1)/obj/%,$(CC_COMMAND_OBJS))"

$(SLOPCC2)-%/.built: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                     $(BUILD)/.audit-sloparc $(SLOPCC2_SRCS) $(SLOPCC2_HEADERS) Makefile \
                     scripts/slopcc-stage2.mk scripts/slopcc-build.py scripts/slopcc-record.sh
	@$(PYTHON) scripts/slopcc-build.py build $(SLOPCC2)-$* scripts/slopcc-stage2.mk all \
	    --name slopcc-stage2-$* --sources "$(SLOPCC2_SRCS)" \
	    --source-dirs "$(SLOPCC2_SOURCE_DIRS)" \
	    --outputs "$(call slopcc_tools,$(SLOPCC2)-$*)" \
	    --tool slopcc=$(SLOPCC) --tool slopas=$(SLOPAS) --tool sloparc=$(SLOPARC) \
	    --tool slopld=$(SLOPLD) $(call slopcc2_vars,$(SLOPCC2)-$*,$*)

slopcc-stage2: $(SLOPCC2)-O0/.built $(SLOPCC2)-O1/.built

# 14m (D-152, README §19): self-hosting. Stage 1 is the GCC build of slopcc, slopas,
# slopld and sloparc ($(BIN)); stage 2 the tree SLOPCC2-LEVEL above, made by stage 1;
# stage 3 the tree SLOPCC3-LEVEL, made by the same scripts/slopcc-stage2.mk and the same
# driver with stage 2's four tools (--tool), stage 2 verified first. Each stage's
# libsloplibc.a and start.o are compiled by the stage before it, as are its tools.
# slopcc-selfhost then audits every tool binary of stages 2 and 3 and compares the two
# trees byte for byte (slopcc-build.py compare --b-tools), for -O0 (the default)
# and -O1.
SLOPCC3 := $(abspath $(BUILD))/slop-stage3
$(SLOPCC3)-%/.built: $(SLOPCC2)-%/.built $(SLOPCC2_SRCS) $(SLOPCC2_HEADERS) Makefile \
                     scripts/slopcc-stage2.mk scripts/slopcc-build.py scripts/slopcc-record.sh
	@$(PYTHON) scripts/slopcc-build.py verify $(SLOPCC2)-$* --name slopcc-stage3-$*
	@$(PYTHON) scripts/slopcc-build.py build $(SLOPCC3)-$* scripts/slopcc-stage2.mk all \
	    --name slopcc-stage3-$* --sources "$(SLOPCC2_SRCS)" \
	    --source-dirs "$(SLOPCC2_SOURCE_DIRS)" \
	    --outputs "$(call slopcc_tools,$(SLOPCC3)-$*)" \
	    $(foreach t,slopcc slopas sloparc slopld,--tool $(t)=$(SLOPCC2)-$*/bin/$(t)) \
	    $(call slopcc2_vars,$(SLOPCC3)-$*,$*)

slopcc-stage3: $(SLOPCC3)-O0/.built $(SLOPCC3)-O1/.built

slopcc-selfhost: $(SLOPCC3)-O0/.built $(SLOPCC3)-O1/.built scripts/elf-audit.py
	@mkdir -p $(LOGS)
	@for d in $(foreach l,O0 O1,$(SLOPCC2)-$(l) $(SLOPCC3)-$(l)); do \
	    $(PYTHON) scripts/slopcc-build.py verify $$d --name slopcc-selfhost || exit 1; \
	    for t in slopcc slopas slopld sloparc cc; do \
	        $(PYTHON) scripts/elf-audit.py --map $$d/bin/$$t.map $$d/bin/$$t \
	            > $(LOGS)/audit-selfhost-$$(basename $$d)-$$t.log 2>&1 || \
	            { cat $(LOGS)/audit-selfhost-$$(basename $$d)-$$t.log; \
	              echo "slopcc-selfhost: FAIL: ELF audit of $$d/bin/$$t"; exit 1; }; \
	    done; \
	done
	@echo "slopcc-selfhost: ELF audit passed on the 20 tool binaries of stages 2 and 3"
	@for l in O0 O1; do \
	    $(PYTHON) scripts/slopcc-build.py compare $(SLOPCC2)-$$l $(SLOPCC3)-$$l \
	        --b-tools $(SLOPCC2)-$$l/bin --name slopcc-selfhost-$$l || exit 1; \
	done
	@echo "slopcc-selfhost: PASS (stage 2 = stage 3 byte for byte, -O0 and -O1)"

# 14n (D-219, README section 20): the compiler as SPAM packages. slopcc-packages puts
# together, below SLOPCC_PACKAGES, the trees a key holder signs with `spam package` (the
# starting package slopcc-bootstrap, slopcc and slophello) and the recipes of the last two.
# It signs nothing and reads no key. The tools are stage 2's, without optimisation, and
# slophello is the slopcc build's; all are audited here or by their own stamps.
.PHONY: slopcc-packages
SLOPCC_PACKAGES := $(BUILD)/slopcc-packages
SLOPCC_PACKAGES_OBJS = $(patsubst $(OBJ)/%,%,$(1))
ifneq ($(SLOPB_OPT),)
# The one published recipe has no -O1. Ask the default graph to check its
# own prerequisites, including when the image requests the manifest directly.
# Finish the shared stage-2 prerequisite before starting the nested make.
.PHONY: slopcc-package-default
$(SLOPCC_PACKAGES)/SHA256SUMS: slopcc-package-default
slopcc-package-default: $(SLOPCC2)-O0/.built
	@$(MAKE) --no-print-directory SLOPB_OPT= slopcc-packages
else
$(SLOPCC_PACKAGES)/SHA256SUMS: $(SLOPCC2)-O0/.built $(SLOPB_AUDITS) LICENSE \
        slophello/slophello.c scripts/elf-audit.py scripts/make-slopcc-packages.py \
        $(wildcard spam/recipes/*/*)
	@$(PYTHON) scripts/slopcc-build.py verify $(SLOPCC2)-O0 --name slopcc-packages
	@$(SLOPB_VERIFY)
	@mkdir -p $(LOGS)
	@for t in slopcc slopas slopld sloparc cc; do \
	    $(BUILD_STEP) $(LOGS)/audit-slopcc-packages-$$t.log \
	        $(PYTHON) scripts/elf-audit.py --map $(SLOPCC2)-O0/bin/$$t.map \
	            $(SLOPCC2)-O0/bin/$$t || exit 1; \
	done
	@$(PYTHON) scripts/make-slopcc-packages.py $(SLOPCC_PACKAGES) --stage2 $(SLOPCC2)-O0 \
	    --slophello $(SLOPB)/bin/slophello --sources "$(SLOPCC2_SRCS) $(SLOPCC2_HEADERS)" \
	    --sloplibc "$(call SLOPCC_PACKAGES_OBJS,$(SLOPLIBC_OBJS))" \
	    --slopcc "$(call SLOPCC_PACKAGES_OBJS,$(SLOPCC_OBJS))" \
	    --slopas "$(call SLOPCC_PACKAGES_OBJS,$(SLOPAS_OBJS))" \
	    --slopld "$(call SLOPCC_PACKAGES_OBJS,$(SLOPLD_OBJS))" \
	    --sloparc "$(call SLOPCC_PACKAGES_OBJS,$(SLOPARC_OBJS))" \
	    --cc "$(call SLOPCC_PACKAGES_OBJS,$(CC_COMMAND_OBJS))"
endif
slopcc-packages: $(SLOPCC_PACKAGES)/SHA256SUMS
	@$(PYTHON) scripts/make-slopcc-packages.py $(SLOPCC_PACKAGES) --verify \
	    --sources "$(SLOPCC2_SRCS) $(SLOPCC2_HEADERS)"

# Regression test for #402: the prepared-tree verifier must reject missing or changed
# payloads, unexpected paths and wrong modes, and pass again when they are restored.
slopcc-packages-test:
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" MAKE="$(MAKE)" \
	    $(PYTHON) tests/slopcc/slopcc_packages_test.py

# The whole chain inside Slopinux: the starting package in a test repository, spam build
# makes slopcc from source, slopcc is published there, and a second recipe builds slophello
# with it, which is installed and run; both results byte for byte those of slopcc-packages.
# Deadline: D-081's rule over the slowest measured TCG run (TESTING.md): 4 x 96 s -> 390 s.
.PHONY: slopcc-package-initramfs run-test-slopcc-package
SLOPCC_PACKAGE_INITRAMFS := $(BUILD)/slopcc-package-initramfs.cpio
$(SLOPCC_PACKAGE_INITRAMFS): $(SLOPCC_PACKAGES)/SHA256SUMS $(BUILD)/.audit-spam-build-selftest \
        $(BUILD)/.audit-spam $(SLOPSH_AUDIT) $(SLOPBOX_AUDIT) scripts/make-spam-build-initramfs.py \
        scripts/mkcpio.py
	@BUILD="$(BUILD)" $(PYTHON) scripts/make-spam-build-initramfs.py slopcc-package
slopcc-package-initramfs: $(SLOPCC_PACKAGE_INITRAMFS)
run-test-slopcc-package: $(SLOPCC_PACKAGE_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPCC_PACKAGE_INITRAMFS)" \
	    TIMEOUT="$(call qemu_timeout,390)" LABEL="QEMU boot (slopcc package)" \
	    BANNER="slopcc-package-selftest: PASS (" scripts/run-qemu.sh test

# The comparison of slopcc-selfhost against planted differences in copies of the -O0
# trees (14m): each must fail it, and pass again once taken out.
slopcc-selfhost-compare-test: $(SLOPCC3)-O0/.built
	@BUILD="$(BUILD)" SLOPCC2="$(SLOPCC2)" SLOPCC3="$(SLOPCC3)" PYTHON="$(PYTHON)" \
	    $(PYTHON) tests/slopcc/selfhost_compare_test.py

# 14m: "stage 2 passes every slopcc test" (D-152, README §19). The slopcc build of 14i to
# 14k made again by stage 2's tools (-O0) in its own tree SLOPB2, with the same SLOPB_OPT,
# which must equal SLOPB (build/slop) byte for byte: so every suite that runs on build/slop (slopcc-libc-test,
# slopcc-libc-compare, slopcc-libc-repro, the QEMU boots) has run on what stage 2 makes.
SLOPB2 := $(abspath $(BUILD))/slop$(SLOPB_OPT)-by-stage2
.PHONY: slopcc-stage-ir
slopcc-stage-ir: $(SLOPCC2)-O0/.built
	@mkdir -p $(LOGS)
	@set -e; n=1; for stage in $(BIN) $(SLOPCC2)-O0/bin; do \
	    $$stage/slopcc --dump-ir -fsanitize=undefined,float-cast-overflow \
	        -fsanitize-trap=all tests/slopcc/stage-ir.c.in > $(LOGS)/stage-$$n.ir; \
	    n=2; \
	done; cmp $(LOGS)/stage-1.ir $(LOGS)/stage-2.ir

slopcc-libc-stage2: $(SLOPB_STAMP) slopcc-selfhost slopcc-stage-ir
	@$(MAKE) --no-print-directory SLOPB=$(SLOPB2) SLOPB_OPT=$(SLOPB_OPT) SLOPB_TOOLS=$(SLOPCC2)-O0/bin \
	    $(SLOPB2)/.built
	@$(PYTHON) scripts/slopcc-build.py compare $(SLOPB) $(SLOPB2) \
	    --b-tools $(SLOPCC2)-O0/bin --name slopcc-libc-stage2

# The measured gain (Stage 8 criterion 12.6): the stage-2 builds compile every C source
# of libsloplibc.a, their instructions counted under qemu-x86_64; and slopcc's .text.
SLOPCC2_LIBC_C_SRCS := $(foreach o,$(patsubst $(OBJ)/%.o,%,$(SLOPLIBC_OBJS)),$(wildcard $(o).c))
slopcc-opt-gain: slopcc-stage2 $(QEMU_INSN_COUNT) $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas
	@BUILD="$(BUILD)" SLOPCC2="$(SLOPCC2)" LIBC_C_SRCS="$(SLOPCC2_LIBC_C_SRCS)" \
	    SLOPB_CPPFLAGS="$(SLOPB_CPPFLAGS)" QEMU_INSN_COUNT="$(QEMU_INSN_COUNT)" \
	    $(PYTHON) tests/slopcc/opt_gain.py

# 14j (D-149, README §17): each component's host suite, unchanged, on the slopcc build:
# BUILD is build/slop-run, whose bin/, lib/ and obj/ link to build/slop (the slop-built
# programs under their usual names), so the suites' own files stay out of the verified
# tree (D-149 choice 12).
# A suite that also runs a UBSan build or a Rust program is told the builds to run
# (JOURNAL_FUZZ_BINS, SLOPCRYPTO_TEST_BINS, SLOPUSER_AUTH_TEST_BUILDS; the UBSan builds
# run in the 14k targets below) or where the program is (SLOPSH_SPAM).
# slopnet-parser-test and resolv-test are UBSan builds in both builds since 14k (D-150;
# plain builds here before, D-149 choice 3).
# Six suites, and slopsh-fuzz among the UBSan ones (14k), get longer limits than on GCC's
# build, because slopcc's code is not optimised:
# D-081's rule on the slow D-070 host's times, measured again when 14l brings -O1 (D-149
# question C and D-150 have the numbers; component-limits-test pins them). NAME=N overrides
# each.
SLOPCC_HOST_SUITES := slophello-test-slopcc slopfetch-test-slopcc thread-fault-test-slopcc \
                      slopbox-test-slopcc slopsh-test-slopcc \
                      sloplog-test-slopcc slopinit-test-slopcc logfwd-test-slopcc \
                      journal-fuzz-slopcc slopcrypto-test-slopcc slopuser-test-slopcc \
                      slopuser-auth-test-slopcc passwd-test-slopcc slopnet-test-slopcc \
                      slopnet-unit-slopcc slopnet-fuzz-slopcc resolv-unit-slopcc \
                      resolv-fuzz-slopcc resolv-host-test-slopcc slopgfx-test-slopcc

# 14k (D-150 choice 16, README §16): the UBSan suites of the GCC build on the slopcc
# build's UBSan programs, each suite unchanged and told the slopcc build's programs as
# its GCC target tells it the GCC build's (MALLOC_DEBUG_BUILDS, USERDB_FUZZ_BINS and
# CONFIG_FUZZ_BINS are the variables 14k adds). They run with 14j's suites in
# slopcc-components-test and alone in slopcc-components-ubsan-test. Their BUILD is
# build/slop-ubsan, made like build/slop-run: a suite and its UBSan twin may use the same
# work files (journal-fuzz-test.sh removes its corpus) and run side by side.
# 14j's slopnet-unit-slopcc, slopnet-fuzz-slopcc, resolv-unit-slopcc, resolv-fuzz-slopcc,
# resolv-host-test-slopcc and slopnet-test-slopcc run the UBSan builds of
# slopnet-parser-test and resolv-test since 14k, as their GCC targets do.
SLOPCC_UBSAN_HOST_SUITES := ubsan-trap-slopcc libc-test-ubsan-slopcc malloc-debug-ubsan-slopcc \
                            sloplog-test-ubsan-slopcc slopbox-test-ubsan-slopcc \
                            slopsh-test-ubsan-slopcc slopuser-test-ubsan-slopcc \
                            passwd-test-ubsan-slopcc slopuser-auth-test-ubsan-slopcc \
                            slopcrypto-test-ubsan-slopcc journal-fuzz-ubsan-slopcc \
                            slopgfx-test-ubsan-slopcc slopsh-fuzz-ubsan-slopcc \
                            userdb-fuzz-ubsan-slopcc config-fuzz-ubsan-slopcc
SLOPCC_HOST_SUITES += $(SLOPCC_UBSAN_HOST_SUITES)
$(SLOPCC_UBSAN_HOST_SUITES): private SLOPB_RUN := $(abspath $(BUILD))/slop$(SLOPB_OPT)-ubsan

# The only tests left out of the unoptimised slopcc build's host suites (D-149 choice 1,
# the owners' decisions of 2026-12-19, questions 328.d and 329.b): three tests that run the shell with
# a 1 MiB stack. slopcc's unoptimised code gives every value its own frame slot, so the
# shell overflows that stack before it reaches its nesting limits (D-149 open question A).
# tests/slopsh/test_slopsh.py prints each one as LEFT OUT, and fails on a name it has
# not, a test outside these three, another build or a selection that leaves no test
# (#393; slopsh-left-out-test).
# With SLOPB_OPT=-O1 nothing is left out: slopcc-slopsh-opt-test (below) runs both
# slopsh suites whole on the -O1 build (the owners' decision 329.b, D-151).
SLOPSH_SLOPCC_LEFT_OUT := $(if $(SLOPB_OPT),,test_deep_recursion_through_nested_bodies \
                          test_eval_and_dot_nesting_with_a_small_stack \
                          test_nesting_limits_with_a_small_stack)
SLOPSH_SLOPCC_LEFT_OUT_REASON := runs on the -O1 build, slopcc-slopsh-opt-test

slopcc-components: slopcc-libc

# slopsh-test and its UBSan twin depend on timing and run after the others, as in make
# check. Each suite runs under scripts/tests/suite-time.sh, which prints its run time and
# result.
SLOPCC_LAST_SUITES := slopsh-test-slopcc slopsh-test-ubsan-slopcc
slopcc-components-test: $(filter-out $(SLOPCC_LAST_SUITES),$(SLOPCC_HOST_SUITES)) \
                        $(if $(SLOPB_OPT),,slopcc-libc-opt) .WAIT $(SLOPCC_LAST_SUITES) \
                        .WAIT $(if $(SLOPB_OPT),,slopcc-slopsh-opt-test)

# The owners' decision 329.b of 2026-12-19 (14l, D-151): the slopsh suites of the slopcc
# build, plain and UBSan, on the -O1 build (build/slop-O1) with no test left out.
# slopcc-libc-opt makes that build beside the other suites; the tools are prerequisites
# here so that the sub-make finds them built and shares no target with this make. (With
# SLOPB_OPT=-O1 slopcc-components-test already runs these suites on the -O1 build.)
slopcc-libc-opt: $(BUILD)/.audit-slopcc $(BUILD)/.audit-slopas $(BUILD)/.audit-slopld \
                 $(BUILD)/.audit-sloparc
	@$(MAKE) --no-print-directory SLOPB_OPT=-O1 slopcc-libc

slopcc-slopsh-opt-test: slopcc-libc-opt $(BUILD)/.audit-spam
	@$(MAKE) --no-print-directory SLOPB_OPT=-O1 $(SLOPCC_LAST_SUITES)

slopcc-components-ubsan-test: \
    $(filter-out $(SLOPCC_LAST_SUITES),$(SLOPCC_UBSAN_HOST_SUITES)) \
    .WAIT slopsh-test-ubsan-slopcc

slophello-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ scripts/tests/slophello-test.sh

slopfetch-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ $(PYTHON) scripts/tests/slopfetch-test.py

thread-fault-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@mkdir -p $(SLOPB_RUN)/test && cd "$$(mktemp -d $(SLOPB_RUN)/test/thread-fault.XXXXXX)" && \
	    $(CURDIR)/scripts/tests/suite-time.sh $@ timeout 10 $(SLOPB_RUN)/bin/thread-fault && \
	    echo "thread-fault: PASS (slopcc build)"

slopbox-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PYTHON="$(PYTHON)" scripts/tests/suite-time.sh $@ scripts/tests/slopbox-test.sh

slopsh-test-slopcc: $(SLOPB_AUDITS) $(BUILD)/.audit-spam
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPSH_SPAM="$(abspath $(BIN)/spam)" \
	    SLOPSH_LEFT_OUT="$(SLOPSH_SLOPCC_LEFT_OUT)" \
	    SLOPSH_LEFT_OUT_REASON="$(SLOPSH_SLOPCC_LEFT_OUT_REASON)" \
	    SLOPSH_TEST_RUN_LIMIT="$(or $(SLOPSH_TEST_RUN_LIMIT),15)" \
	    scripts/tests/suite-time.sh $@$(SLOPB_OPT) $(PYTHON) tests/slopsh/test_slopsh.py $(if $(SLOPB_OPT),,--unoptimised-slopcc)

sloplog-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPLOG_TEST_POLL_LIMIT="$(or $(SLOPLOG_TEST_POLL_LIMIT),20)" \
	    SLOPLOG_TEST_QUERY_LIMIT="$(or $(SLOPLOG_TEST_QUERY_LIMIT),10)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) scripts/tests/sloplog-test.py

slopinit-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ scripts/tests/slopinit-test.sh

logfwd-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ $(PYTHON) scripts/tests/logfwd-test.py

journal-fuzz-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PYTHON="$(PYTHON)" JOURNAL_FUZZ_BINS="journal-fuzz-debug journal-fuzz" \
	    JOURNAL_FUZZ_TIMEOUT="$(or $(JOURNAL_FUZZ_TIMEOUT),600)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/journal-fuzz-test.sh

slopcrypto-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPCRYPTO_TEST_BINS=slopcrypto-test \
	    SLOPCRYPTO_TEST_ARCHIVES=libslopcrypto.a \
	    SLOPCRYPTO_BRANCH_LIST=scripts/tests/slopcrypto-branches-slopcc.txt \
	    SLOPCRYPTO_TEST_TIMEOUT="$(or $(SLOPCRYPTO_TEST_TIMEOUT),1200)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/slopcrypto-test.sh

slopuser-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPUSER_TEST_STEP_LIMIT="$(or $(SLOPUSER_TEST_STEP_LIMIT),330)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/slopuser-test.sh

slopuser-auth-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPUSER_AUTH_TEST_BUILDS=regular scripts/tests/suite-time.sh $@ scripts/tests/slopuser-auth-test.sh

passwd-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PASSWD_TEST_STEP_LIMIT="$(or $(PASSWD_TEST_STEP_LIMIT),330)" \
	    PASSWD_TEST_STOP_LIMIT="$(or $(PASSWD_TEST_STOP_LIMIT),505)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/passwd-test.sh

slopnet-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ $(PYTHON) tests/slopnet/test_slopnet.py

slopnet-unit-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ $(SLOPB_RUN)/bin/slopnet-parser-test unit

slopnet-fuzz-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ timeout 600 $(SLOPB_RUN)/bin/slopnet-parser-test fuzz $(SLOPNET_FUZZ_CASES)

resolv-unit-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ $(SLOPB_RUN)/bin/resolv-test unit

resolv-fuzz-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ timeout 600 $(SLOPB_RUN)/bin/resolv-test fuzz $(SLOPNET_FUZZ_CASES)

resolv-host-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ $(PYTHON) tests/sloplibc/resolv_test.py

slopgfx-test-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ $(SLOPB_RUN)/bin/slopgfx-test

# The UBSan suites (SLOPCC_UBSAN_HOST_SUITES above).
ubsan-trap-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" scripts/tests/suite-time.sh $@ scripts/tests/ubsan-trap-test.sh

libc-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" \
	    LIBC_TEST_SUITES="slopcc-ubsan=$(SLOPB)/bin/libc-test-ubsan slopcc-ubsan-debug=$(SLOPB)/bin/libc-test-ubsan-debug" \
	    scripts/tests/suite-time.sh $@ scripts/tests/libc-test.sh

malloc-debug-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" MALLOC_DEBUG_BUILDS=ubsan scripts/tests/suite-time.sh $@ scripts/tests/malloc-debug-test.sh

sloplog-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPLOG_LOGD="$(SLOPB)/bin/sloplogd-ubsan" \
	    SLOPLOG_RATELIMIT_TEST="$(SLOPB)/bin/ratelimit-test-ubsan" \
	    SLOPLOG_TEST_POLL_LIMIT="$(or $(SLOPLOG_TEST_POLL_LIMIT),20)" \
	    SLOPLOG_TEST_QUERY_LIMIT="$(or $(SLOPLOG_TEST_QUERY_LIMIT),10)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) scripts/tests/sloplog-test.py

slopbox-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@mkdir -p $(SLOPB_RUN)/test/ubsan-bin
	@ln -sf $(SLOPB)/bin/slopbox-ubsan $(SLOPB_RUN)/test/ubsan-bin/slopbox
	@BUILD="$(SLOPB_RUN)" BOX="$(SLOPB_RUN)/test/ubsan-bin/slopbox" PYTHON="$(PYTHON)" \
	    SLOPBOX_TEST_WORK="$(SLOPB_RUN)/test/slopbox-ubsan" scripts/tests/suite-time.sh $@ scripts/tests/slopbox-test.sh

slopsh-test-ubsan-slopcc: $(SLOPB_AUDITS) $(BUILD)/.audit-spam
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPSH_UBSAN=1 SLOPSH_SPAM="$(abspath $(BIN)/spam)" \
	    SLOPSH_LEFT_OUT="$(SLOPSH_SLOPCC_LEFT_OUT)" \
	    SLOPSH_LEFT_OUT_REASON="$(SLOPSH_SLOPCC_LEFT_OUT_REASON)" \
	    SLOPSH_TEST_RUN_LIMIT="$(or $(SLOPSH_TEST_RUN_LIMIT),30)" \
	    scripts/tests/suite-time.sh $@$(SLOPB_OPT) $(PYTHON) tests/slopsh/test_slopsh.py $(if $(SLOPB_OPT),,--unoptimised-slopcc)

slopuser-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PROD="$(SLOPB)/bin/slopuser-ubsan" \
	    SLOPUSER_TEST_BIN="$(SLOPB)/bin/slopuser-test-ubsan" \
	    SLOPUSER_TEST_STEP_LIMIT="$(or $(SLOPUSER_TEST_STEP_LIMIT),355)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/slopuser-test.sh

passwd-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PROD="$(SLOPB)/bin/passwd-ubsan" \
	    PASSWD_TEST_BIN="$(SLOPB)/bin/passwd-test-ubsan" \
	    PASSWD_TEST_STEP_LIMIT="$(or $(PASSWD_TEST_STEP_LIMIT),355)" \
	    PASSWD_TEST_STOP_LIMIT="$(or $(PASSWD_TEST_STOP_LIMIT),695)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/passwd-test.sh

slopuser-auth-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPUSER_AUTH_TEST_BUILDS=ubsan scripts/tests/suite-time.sh $@ scripts/tests/slopuser-auth-test.sh

slopcrypto-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPCRYPTO_TEST_BINS=slopcrypto-test-ubsan \
	    SLOPCRYPTO_TEST_ARCHIVES=libslopcrypto-ubsan.a \
	    SLOPCRYPTO_BRANCH_LIST=scripts/tests/slopcrypto-branches-slopcc.txt \
	    SLOPCRYPTO_TEST_TIMEOUT="$(or $(SLOPCRYPTO_TEST_TIMEOUT),1950)" \
	    scripts/tests/suite-time.sh $@ scripts/tests/slopcrypto-test.sh

journal-fuzz-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PYTHON="$(PYTHON)" JOURNAL_FUZZ_BINS=journal-fuzz-ubsan \
	    scripts/tests/suite-time.sh $@ scripts/tests/journal-fuzz-test.sh

slopgfx-test-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@scripts/tests/suite-time.sh $@ $(SLOPB_RUN)/bin/slopgfx-test-ubsan

# slopsh-fuzz reads $(BUILD)/bin/slopsh-ubsan and $(BUILD)/obj/ubsan/slopsh/ (the
# slop-ubsan links); userdb-fuzz and config-fuzz run only the UBSan libc-test here
# (D-150 choice 20). Those two and journal-fuzz keep the GCC targets' limits, which hold
# for the slopcc build too (README §16 "The time limits").
slopsh-fuzz-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" SLOPSH_FUZZ_TOTAL_LIMIT="$(or $(SLOPSH_FUZZ_TOTAL_LIMIT),300)" \
	    scripts/tests/suite-time.sh $@ $(PYTHON) tests/slopsh/fuzz_slopsh.py

userdb-fuzz-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PYTHON="$(PYTHON)" USERDB_FUZZ_BINS=libc-test-ubsan \
	    scripts/tests/suite-time.sh $@ scripts/tests/userdb-fuzz-test.sh

config-fuzz-ubsan-slopcc: $(SLOPB_AUDITS)
	@$(SLOPB_RUN_SETUP)
	@BUILD="$(SLOPB_RUN)" PYTHON="$(PYTHON)" CONFIG_FUZZ_BINS=libc-test-ubsan \
	    scripts/tests/suite-time.sh $@ scripts/tests/config-fuzz-test.sh

# The images the QEMU suites of the components boot (run-test-*-slopcc), made from
# build/slop/bin by the GCC build's image scripts (D-149 choice 5); their variables are
# defined with the other slopcc images above, before the run-* rules that name them.

$(SLOPCC_INITRAMFS): $(SLOPB_AUDITS) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-slophello.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(SLOPB)/bin/slophello $@ $(BUILD)/rootfs-slopcc$(SLOPB_OPT)

$(SLOPCC_SLOPINIT_INITRAMFS): $(SLOPB_AUDITS) $(SLOPSH_SMOKE) scripts/make-slopinit-initramfs.sh \
                              $(SLOPINIT_IDENTITY) scripts/mkcpio.py \
                              $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                              $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-slopinit.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(SLOPB)/bin $(SLOPINIT_CONFIG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-slopinit

$(SLOPCC_LOGIN_INITRAMFS): $(SLOPB_AUDITS) $(SLOPSH_SMOKE) scripts/make-slopinit-initramfs.sh \
                           scripts/mkcpio.py $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                           $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                           $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-login.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(SLOPB)/bin $(LOGIN_CONFIG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-login

$(SLOPCC_SLOPNET_INITRAMFS): $(SLOPB_AUDITS) $(SLOPSH_SMOKE) $(SLOPINIT_IDENTITY) \
                             $(NET_KMODS)/load-order scripts/make-slopinit-initramfs.sh \
                             scripts/mkcpio.py $(wildcard $(SLOPNET_CONFIG)/available/*.conf) \
                             $(wildcard $(SLOPNET_CONFIG)/enabled/*.conf) \
                             $(shell find $(SLOPNET_GUEST) $(SLOPNET_GUEST)-static -type f 2>/dev/null)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-slopnet.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_EXTRA_BINS=slopnet \
	    SLOPINIT_OVERLAY="$(SLOPNET_GUEST) $(SLOPNET_GUEST)-static" \
	    SLOPINIT_KMODS=$(NET_KMODS) \
	    scripts/make-slopinit-initramfs.sh $(SLOPB)/bin $(SLOPNET_CONFIG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-slopnet

$(SLOPCC_STAGE6_ROOT_IMAGE): $(SLOPB_AUDITS) scripts/make-stage6-root-image.sh \
                             scripts/make-disk-image.sh \
                             $(wildcard $(STAGE6_CONFIG)/available/*.conf) \
                             $(wildcard $(STAGE6_CONFIG)/enabled/*.conf) \
                             $(shell find $(STAGE6_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image-slopcc.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-stage6-root-image.sh $(SLOPB)/bin $(STAGE6_CONFIG) \
	    $(STAGE6_OVERLAY) $@ $(BUILD)/rootfs-stage6-slopcc$(SLOPB_OPT)

slopcc-components-images: $(SLOPCC_INITRAMFS) $(SLOPCC_SLOPINIT_INITRAMFS) \
                          $(SLOPCC_LOGIN_INITRAMFS) $(SLOPCC_SLOPNET_INITRAMFS) \
                          $(SLOPCC_STAGE6_ROOT_IMAGE)

# 14k (D-150): the images of the UBSan QEMU suites, made by the GCC build's image
# scripts as its UBSan images are: libc-test-ubsan alone, and slopinit, login and the
# stage 6 root from SLOPB_UBSAN_BIN, which names the slopcc build's programs as
# UBSAN_BIN names the GCC build's (outside build/slop, which verify checks).
$(SLOPB_UBSAN_BIN_STAMP): $(SLOPB_AUDITS)
	@$(SLOPB_VERIFY)
	@rm -rf $(SLOPB_UBSAN_BIN)
	@mkdir -p $(SLOPB_UBSAN_BIN)
	@for p in slopinit slopctl sloplogd slopbox slopsh login passwd slopuser; do \
	    ln -s $(SLOPB)/bin/$$p-ubsan $(SLOPB_UBSAN_BIN)/$$p || exit 1; \
	done
	@for p in sloplog getty slopinit-selftest slopinit-test-service stage6-journal-record \
	          stage6-crash-writer; do \
	    ln -s $(SLOPB)/bin/$$p $(SLOPB_UBSAN_BIN)/$$p || exit 1; \
	done
	@touch $@

$(SLOPCC_LIBC_TEST_UBSAN_INITRAMFS): $(SLOPB_AUDITS) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-libc-test-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(SLOPB)/bin/libc-test-ubsan $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-libc-test-ubsan

$(SLOPCC_SLOPINIT_UBSAN_INITRAMFS): $(SLOPB_UBSAN_BIN_STAMP) $(SLOPSH_SMOKE) \
                                    scripts/make-slopinit-initramfs.sh $(SLOPINIT_IDENTITY) \
                                    scripts/mkcpio.py \
                                    $(wildcard $(SLOPINIT_CONFIG)/available/*.conf) \
                                    $(wildcard $(SLOPINIT_CONFIG)/enabled/*.conf)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-slopinit-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-slopinit-initramfs.sh $(SLOPB_UBSAN_BIN) $(SLOPINIT_CONFIG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-slopinit-ubsan

$(SLOPCC_LOGIN_UBSAN_INITRAMFS): $(SLOPB_UBSAN_BIN_STAMP) $(SLOPSH_SMOKE) \
                                 scripts/make-slopinit-initramfs.sh scripts/mkcpio.py \
                                 $(wildcard $(LOGIN_CONFIG)/available/*.conf) \
                                 $(wildcard $(LOGIN_CONFIG)/enabled/*.conf) \
                                 $(shell find $(LOGIN_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/initramfs-slopcc-login-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    SLOPINIT_OVERLAY="$(LOGIN_OVERLAY)" \
	    scripts/make-slopinit-initramfs.sh $(SLOPB_UBSAN_BIN) $(LOGIN_CONFIG) $@ \
	    $(BUILD)/rootfs-slopcc$(SLOPB_OPT)-login-ubsan

$(SLOPCC_STAGE6_ROOT_IMAGE_UBSAN): $(SLOPB_UBSAN_BIN_STAMP) scripts/make-stage6-root-image.sh \
                                   scripts/make-disk-image.sh \
                                   $(wildcard $(STAGE6_CONFIG)/available/*.conf) \
                                   $(wildcard $(STAGE6_CONFIG)/enabled/*.conf) \
                                   $(shell find $(STAGE6_OVERLAY) -type f 2>/dev/null | LC_ALL=C sort)
	@$(SLOPB_VERIFY)
	@$(BUILD_STEP) $(LOGS)/stage6-root-image-ubsan-slopcc.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) \
	    scripts/make-stage6-root-image.sh $(SLOPB_UBSAN_BIN) $(STAGE6_CONFIG) \
	    $(STAGE6_OVERLAY) $@ $(BUILD)/rootfs-stage6-ubsan-slopcc$(SLOPB_OPT)

slopcc-components-ubsan-images: $(SLOPCC_LIBC_TEST_UBSAN_INITRAMFS) \
                                $(SLOPCC_SLOPINIT_UBSAN_INITRAMFS) \
                                $(SLOPCC_LOGIN_UBSAN_INITRAMFS) $(SLOPCC_STAGE6_ROOT_IMAGE_UBSAN)

# slopld against GNU ld on every C link of the build (14h, D-141): both binaries audited,
# the same members, sections and symbols, every relocation checked against the psABI,
# harmless programs run from both. Every ELF-audit stamp is a prerequisite: a second make
# started by the test would build the same files beside this one (make -j check).
slopld-diff: all $(PROBE) \
             $(sort $(filter $(BUILD)/.audit-%,$(foreach v,$(filter %_AUDIT %_AUDITS,$(.VARIABLES)),$($(v)))))
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/ld_diff.py

# slopld (14h, D-141): the cases of tests/slopcc/ld/ with exact results (each relocation
# type at its limits, layout, map, symbol rules, archives, what is refused), malformed
# objects and archives, the command line, files and limits; on slopld and slopld-ubsan.
slopld-test: $(BUILD)/.audit-slopld $(BUILD)/.audit-slopld-ubsan $(BUILD)/.audit-sloparc \
             $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@BUILD="$(BUILD)" CC="$(CC)" $(PYTHON) tests/slopcc/test_ld.py

# Generated, mutated and garbage objects and archives through the UBSan builds of
# slopld's and sloparc's code (14h, D-141; tests/slopcc/ld-fuzz.c); the accepted links
# it saves are checked against the relocation model, readelf and the ELF audit.
slopld-fuzz: $(BUILD)/.audit-slopld-fuzz $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(SLOPCRYPTO_LIB) \
             $(SLOPLD_OBJS)
	@rm -rf $(BUILD)/test/slopld/fuzz
	@mkdir -p $(BUILD)/test/slopld/fuzz
	@timeout 900 $(SLOPLD_FUZZ) $(SLOPLD_FUZZ_CASES) -w$(BUILD)/test/slopld/fuzz \
	    $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(SLOPCRYPTO_LIB) $(SLOPLD_OBJS)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/ld_fuzz_check.py $(BUILD)/test/slopld/fuzz

# sloparc (14h, D-141): every archive of the build made again by sloparc and compared
# with `ar rcsD`; hand-made archives read by ar t, nm -s, GNU ld and slopld;
# determinism; every diagnostic; on sloparc and sloparc-ubsan. The archives are
# prerequisites: the test only reads them and never builds (make -j check).
SLOPARC_LIBS := $(SLOPLIBC_LIB) $(SLOPLIBC_DEBUG_LIB) $(SLOPLIBC_UBSAN_LIB) \
                $(SLOPLIBC_UBSAN_DEBUG_LIB) $(SLOPCRYPTO_LIB) $(SLOPCRYPTO_UBSAN_LIB)
sloparc-test: $(BUILD)/.audit-sloparc $(BUILD)/.audit-sloparc-ubsan $(BUILD)/.audit-slopld \
              $(SLOPARC_LIBS)
	@BUILD="$(BUILD)" AR="$(AR)" MAKE="$(MAKE)" SLOPARC_LIBS="$(SLOPARC_LIBS)" \
	    $(PYTHON) tests/slopcc/test_arc.py

# 14m: "stage 2 passes every slopcc test" (D-152 choices 6, 7 and 12, README §19). Every
# slopcc suite of make check that runs slopcc, slopas, slopld or sloparc, again with stage
# 2's (-O0) through SLOPCC_TOOLS, and then those of slopcc-opt-suites with SLOPCC_OPT=-O1
# on stage 2 too. CI jobs of their own run them, as 14j's slopcc-components-test: they do
# not fit into make check's time limit there, nor with a margin into one job, so two jobs
# share them: slopcc-stage2-suites has the plain runs, slopcc-stage2-opt-suites the -O1
# runs and one of the two long plain fuzzers (SLOPCC_STAGE2_SECOND), for about equal time.
# Each suite is a target, stage2-NAME or stage2-opt-NAME, so that they run side by side,
# one failure does not hide the others (-k) and each prints its time and result
# (suite-time.sh). The two runs of a suite share its scratch directory, so .WAIT separates
# them, the first job's target runs first when both are goals, and goals named beside
# these run before them.
# First, stage2-no-tools-NAME: each suite must fail when SLOPCC_TOOLS names no directory;
# stage2-NAME, which differs in nothing else, shows that the missing tools are why.
# make slopcc-stage2-suites-check (in make check) compares this list with make check's
# suites; the suites left out are there, each with its reason. slopcc-ubsan-libc is first
# because it is one long sequence of single programs.
SLOPCC_STAGE2_SUITES := slopcc-ubsan-libc slopcc-test slopcc-diff slopcc-fuzz \
    slopcc-parse-test slopcc-parse slopcc-sema-test slopcc-sema slopcc-sema-diff \
    slopcc-run-test slopcc-codegen-test slopcc-codegen-fuzz slopcc-codegen-sources \
    slopcc-float-consts slopcc-abi-matrix slopcc-libc-math slopas-test slopas-diff \
    slopas-fuzz slopld-diff slopld-test sloparc-test slopcc-cc-test slopcc-ubsan-test slopcc-ubsan-fuzz \
    slopcc-ubsan-sources slopcc-opt-test slopcc-codegen-fuzz-opt qemu-insn-count-test \
    slopcc-build-check-test slopcc-libc-compare-test
SLOPCC_STAGE2_SECOND   := stage2-slopcc-codegen-fuzz
SLOPCC_STAGE2_RUNS     := $(SLOPCC_STAGE2_SUITES:%=stage2-%)
SLOPCC_STAGE2_OPT_RUNS := $(SLOPCC_OPT_SUITES:%=stage2-opt-%)
SLOPCC_NO_TOOLS_RUNS   := $(SLOPCC_STAGE2_SUITES:%=stage2-no-tools-%)
# What the suites need, built before the first of them starts, so that two of their makes
# never build one file: all and every audit stamp (as slopld-diff), then the rest.
SLOPCC_STAGE2_NEEDS := all $(PROBE) \
    $(sort $(filter $(BUILD)/.audit-%,$(foreach v,$(filter %_AUDIT %_AUDITS,$(.VARIABLES)),$($(v))))) \
    $(SLOPARC_LIBS) $(SLOPLIBC_START) $(SLOPLIBC_LIB) $(LIBC_TEST_OBJS) $(SLOPLIBC_UBSAN_START) \
    $(SLOPLIBC_UBSAN_LIB) $(SLOPLIBC_UBSAN_DEBUG_LIB) $(QEMU_INSN_COUNT) qemu-insn-count-check \
    $(filter check slopcc-opt-suites $(SLOPCC_STAGE2_SUITES),$(MAKECMDGOALS))
.PHONY: slopcc-stage2-suites-check $(SLOPCC_NO_TOOLS_RUNS) $(SLOPCC_STAGE2_RUNS) \
        $(SLOPCC_STAGE2_OPT_RUNS)
slopcc-stage2-suites: slopcc-selfhost .WAIT $(SLOPCC_NO_TOOLS_RUNS) .WAIT \
                      $(filter-out $(SLOPCC_STAGE2_SECOND),$(SLOPCC_STAGE2_RUNS))
	@echo "$@: PASS ($(words $(filter stage2-slop% stage2-qemu%,$^)) suites on stage 2's tools; slopcc-stage2-opt-suites runs the rest)"

slopcc-stage2-opt-suites: $(SLOPCC_STAGE2_SECOND) .WAIT $(SLOPCC_STAGE2_OPT_RUNS)
	@echo "$@: PASS ($(words $(SLOPCC_STAGE2_OPT_RUNS)) suites with -O1 and $(words $(SLOPCC_STAGE2_SECOND)) more on stage 2's tools; slopcc-stage2-suites runs the rest)"
$(SLOPCC_STAGE2_SECOND) $(SLOPCC_STAGE2_OPT_RUNS): | $(filter slopcc-stage2-suites,$(MAKECMDGOALS))

$(SLOPCC_STAGE2_RUNS): stage2-%: $(SLOPCC2)-O0/.built $(SLOPCC_STAGE2_NEEDS)
	@SLOPCC_TOOLS=$(SLOPCC2)-O0/bin SLOPCC_LIMITS=stage2 scripts/tests/suite-time.sh $@ \
	    $(MAKE) --no-print-directory $*

$(SLOPCC_STAGE2_OPT_RUNS): stage2-opt-%: $(SLOPCC2)-O0/.built $(SLOPCC_STAGE2_NEEDS)
	@SLOPCC_TOOLS=$(SLOPCC2)-O0/bin SLOPCC_LIMITS=stage2 SLOPCC_OPT=-O1 \
	    scripts/tests/suite-time.sh $@ $(MAKE) --no-print-directory $*

$(SLOPCC_NO_TOOLS_RUNS): stage2-no-tools-%: $(SLOPCC_STAGE2_NEEDS)
	@if SLOPCC_TOOLS=$(BUILD)/no-such-tools $(MAKE) --no-print-directory $* \
	        > $(LOGS)/$@.log 2>&1; then \
	    echo "$@: FAIL: $* passes without the tools SLOPCC_TOOLS names"; exit 1; \
	fi
	@echo "$@: $* fails without its tools, as it must"

.PHONY: slopcc-limits-test
slopcc-limits-test:
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/limits_test.py

slopcc-stage2-suites-check:
	@$(PYTHON) scripts/tests/stage2-suites-check.py "$(MAKE_COMMAND)"

slopcc-parse-fuzz: $(BUILD)/.audit-slopcc-parse-fuzz
	@rm -rf $(BUILD)/test/slopcc/parse-fuzz
	@mkdir -p $(BUILD)/test/slopcc/parse-fuzz/gcc
	@timeout 900 $(SLOPCC_PARSE_FUZZ) $(SLOPCC_PARSE_FUZZ_CASES) \
	    -w$(BUILD)/test/slopcc/parse-fuzz -Isloplibc/include -Isloplibc/arch/x86_64 \
	    -Islopinit -Isloplog $(filter %.c,$(SLOPCC_FUZZ_SOURCES))
	@CC="$(CC)" $(PYTHON) tests/slopcc/fuzz_gcc_check.py $(BUILD)/test/slopcc/parse-fuzz/gcc

# slopas (14g, D-142): hand-written cases with exact expected bytes, objects,
# diagnostics and options, on slopas and slopas-ubsan.
slopas-test: $(SLOPAS_AUDITS)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopcc/test_slopas.py

# slopas: objects of slopas and GNU as compared for the assembly of every
# C source of every audited binary ($(CC) -S with its real options), sloplibc's .S files
# and the code generator's run-test programs (docs/slopcc/README.md §11).
slopas-diff: $(SLOPAS_AUDITS) $(BUILD)/.audit-slopcc
	@BUILD="$(BUILD)" CC="$(CC)" MAKE="$(MAKE)" $(PYTHON) tests/slopcc/slopas_diff.py

# slopas: grammar-directed programs from the instruction table compared with GNU as, then
# generated, mutated and garbage inputs through the UBSan build (docs/slopcc/README.md §11).
slopas-fuzz: $(SLOPAS_AUDITS)
	@timeout $$($(PYTHON) tests/slopcc/limits.py slopas-fuzz) env BUILD="$(BUILD)" \
	    $(PYTHON) tests/slopcc/slopas_fuzz_gas.py $(SLOPAS_FUZZ_GAS_CASES)
	@rm -rf $(BUILD)/test/slopas/fuzz
	@mkdir -p $(BUILD)/test/slopas/fuzz
	@timeout 900 $(SLOPAS_FUZZ) $(SLOPAS_FUZZ_CASES) -w$(BUILD)/test/slopas/fuzz \
	    -x$(SLOPCC_TOOLS)/slopas tests/slopcc/as/obj/*.s

userdb-fuzz: $(LIBC_TEST_AUDIT) $(LIBC_TEST_DEBUG_AUDIT) $(LIBC_TEST_UBSAN_AUDIT) \
             tests/sloplibc/gen/gen-userdb-fuzz.py scripts/tests/userdb-fuzz-test.sh
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" scripts/tests/userdb-fuzz-test.sh

config-fuzz: $(LIBC_TEST_AUDIT) $(LIBC_TEST_DEBUG_AUDIT) $(LIBC_TEST_UBSAN_AUDIT) \
             tests/sloplibc/gen/gen-config-fuzz.py scripts/tests/config-fuzz-test.sh
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" scripts/tests/config-fuzz-test.sh

slopsh-bench: $(SLOPSH_AUDIT) $(SLOPBOX_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopsh/bench_slopsh.py

slopnet-test: $(SLOPNET_AUDIT) $(SLOPNET_PARSER_TEST_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopnet/test_slopnet.py

resolv-unit: $(RESOLV_TEST_AUDIT)
	@$(RESOLV_TEST) unit

# At least 10,000 generated DNS replies (Stage 9 criterion 3); a hang fails by timeout.
resolv-fuzz: $(RESOLV_TEST_AUDIT)
	@timeout 600 $(RESOLV_TEST) fuzz $(SLOPNET_FUZZ_CASES)

# The resolver and TCP connect against a scripted DNS server and TCP servers on loopback.
resolv-host-test: $(RESOLV_TEST_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) tests/sloplibc/resolv_test.py

slopnet-unit: $(SLOPNET_PARSER_TEST_AUDIT)
	@$(SLOPNET_PARSER_TEST) unit

# At least 10,000 inputs per parser (Stage 9 criterion 3); a hang fails by timeout.
slopnet-fuzz: $(SLOPNET_PARSER_TEST_AUDIT)
	@timeout 600 $(SLOPNET_PARSER_TEST) fuzz $(SLOPNET_FUZZ_CASES)

sloplog-test: $(SLOPLOGD_AUDIT) $(SLOPLOG_AUDIT) $(JOURNAL_TEST_AUDIT) \
              $(RATELIMIT_TEST_AUDIT) $(LOGFWD_TEST_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/sloplog-test.py

slopinit-initramfs-test: $(SLOPINIT_INITRAMFS)
	@BUILD="$(BUILD)" $(PYTHON) scripts/tests/slopinit-initramfs-test.py \
	    $(SLOPINIT_INITRAMFS) $(SLOPINIT) $(SLOPINIT_CONFIG)

.PHONY: rust-linker-test
rust-linker-test: $(SLOPHELLO_AUDIT)
	@RUSTC="$(RUSTC)" $(PYTHON) scripts/tests/rust-linker.py "$(BUILD)"
	@$(PYTHON) scripts/tests/rust-package.py "$(BUILD)"
	@$(PYTHON) scripts/tests/rust-bootstrap.py "$(BUILD)"

# Every suite may run beside the others (make -j4 check, D-189), except those after the
# first .WAIT, which depend on timing and need a quiet machine: the slopsh suites give
# job control fixed 0.2 s pauses, and the HTTP suites bound wall-clock times tightly (for
# example 1.4 to 2.0 s). Add new suites before the first .WAIT.
.PHONY: stage6-journal-test
stage6-journal-test:
	@$(PYTHON) -B scripts/tests/stage6-journal-test.py

check: stage10-test stage6-journal-test rust-linker-test check-env rust-version-test kernel-module-test all toolchain-check slophello-test slopfetch-test libc-test-run malloc-debug-run \
       libc-test-parallel libc-test-limits malloc-test-run \
       ubsan-trap-run ubsan-components analyze analyze-test mkcpio-test initramfs-deps-test object-deps-test \
       run-test-images-test run-tests-order-test component-limits-test component-selectors-test slopsh-spam-path-test slopsh-left-out-test \
       hostcaps-test \
       slopinit-test-run \
       sloplog-test sloplog-test-ubsan slopbox-test slopbox-test-ubsan \
       slopgfx-test-run slopgfx-test-ubsan-run \
       slopsh-fuzz userdb-fuzz \
       slopnet-test slopnet-unit slopnet-fuzz resolv-unit resolv-fuzz resolv-host-test \
       config-fuzz journal-fuzz-run slopcrypto-test-run slopuser-test-run \
       slopuser-test-ubsan-run slopuser-auth-test-run passwd-test-run \
       passwd-test-ubsan-run logfwd-test-run slopinit-initramfs-test \
       libc-test-initramfs slopinit-initramfs libc-test-ubsan-initramfs \
       login-initramfs login-initramfs-test \
       initramfs-test run-qemu-test run-network-test console-image-test math-consts-check repro-check \
       rust-test-run rust-test-initramfs spam-unit-run spam-fuzz-run spam-codec-run spam-package-run spam-core-run spam-core-initramfs spam-unit-initramfs spam-repo-initramfs run-test-spam-repo spam-publish-initramfs run-test-spam-publish \
       spam-http-initramfs spam-https-initramfs spam-http-repo-run spam-https-repo-run spam-config-run sloptls-test-run sloptls-fuzz-run sloptls-loopback-run elf-audit-test decisions-check decisions-check-test attribution-test httpfixture-test \
       spam-sandbox-run spam-sandbox-initramfs spam-archive-run spam-build-run spam-build-initramfs \
       slopcc-test slopcc-diff slopcc-fuzz slopcc-parse-test slopcc-parse slopcc-parse-fuzz \
       slopcc-sema-test slopcc-sema slopcc-sema-diff slopcc-sema-fuzz \
       slopcc-run-test slopcc-codegen-test slopcc-codegen-fuzz slopcc-codegen-sources \
       slopcc-float-consts slopcc-abi-matrix slopcc-libc-math \
       slopas-test slopas-diff slopas-fuzz \
       slopld-diff slopld-test sloparc-test slopld-fuzz slopcc-cc-test \
       slopcc-libc slopcc-libc-test slopcc-libc-compare slopcc-build-check-test \
       slopcc-packages-test slopcc-libc-compare-test slopcc-libc-repro \
       slopcc-ubsan-test slopcc-ubsan-fuzz slopcc-ubsan-sources slopcc-ubsan-libc \
       slopcc-opt-test slopcc-codegen-fuzz-opt slopcc-opt-suites qemu-insn-count-test \
       slopcc-opt-gain slopcc-stage3 slopcc-selfhost slopcc-selfhost-compare-test \
       slopcc-libc-stage2 slopcc-stage2-suites-check slopcc-limits-test \
       .WAIT slopsh-test slopsh-test-ubsan .WAIT spam-http-run .WAIT spam-https-run
	@echo "check: PASS"

elf-audit-test: all toolchain-check
	@BUILD="$(BUILD)" CC="$(CC)" PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" \
	    RUST_SYSROOT="$(RUST_SYSROOT)" PROBE_RUSTFLAGS="$(RUSTFLAGS) $(RUSTLINK)" \
	    scripts/tests/elf-audit-test.sh

check-env:
	@CC="$(CC)" PYTHON="$(PYTHON)" RUSTC="$(RUSTC)" CLIPPY="$(CLIPPY)" LD="$(LD)" \
	    RUST_VERSION="$(RUST_VERSION)" RUST_TARGET="$(RUST_TARGET)" scripts/check-env.sh

clean:
	rm -rf $(BUILD)
	find scripts -type d -name __pycache__ -prune -exec rm -rf {} +

# Header dependencies generated by -MMD.
-include $(SLOPLIBC_OBJS:.o=.d) $(SLOPLIBC_DEBUG_MALLOC:.o=.d) \
         $(SLOPLIBC_START:.o=.d) $(SLOPHELLO_OBJ:.o=.d) $(SLOPFETCH_OBJS:.o=.d) \
         $(LIBC_TEST_OBJS:.o=.d) $(LIBC_TEST_DEBUG_OBJS:.o=.d) $(OBJ)/tests/sloplibc/thread-fault.d \
         $(MALLOC_DEBUG_OBJ:.o=.d) $(PROBE_OBJS:.o=.d) \
         $(SLOPLIBC_UBSAN_OBJS:.o=.d) $(SLOPLIBC_UBSAN_START:.o=.d) \
         $(LIBC_TEST_UBSAN_OBJS:.o=.d) $(UBSAN_TRAP_OBJ:.o=.d) \
         $(SLOPLIBC_UBSAN_DEBUG_MALLOC:.o=.d) $(LIBC_TEST_UBSAN_DEBUG_OBJS:.o=.d) \
         $(MALLOC_DEBUG_UBSAN_OBJ:.o=.d) $(STAGE6_DISK_TEST_OBJ:.o=.d) \
         $(MALLOC_TEST_IMPLS:.o=.d) $(MALLOC_TEST_OBJS:.o=.d)

-include $(SLOPGFX_OBJS:.o=.d) $(SLOPGFX_TEST_OBJ:.o=.d)
-include $(SLOPGFX_UBSAN_OBJS:.o=.d) $(SLOPGFX_TEST_UBSAN_OBJS:.o=.d)
-include $(SLOPSH_UBSAN_OBJS:.o=.d) $(SLOPSH_UBSAN_FAULT_OBJ:.o=.d)

-include $(SLOPINIT_OBJS:.o=.d) $(SLOPCTL_OBJ:.o=.d) \
         $(SLOPLOGD_OBJ:.o=.d) $(SLOPLOG_OBJ:.o=.d) \
         $(JOURNAL_TEST_OBJ:.o=.d) $(JOURNAL_TEST_IMPL:.o=.d) \
         $(SLOPINIT_TEST_OBJS:.o=.d) $(SLOPINIT_SELFTEST_OBJ:.o=.d) \
         $(SLOPINIT_SERVICE_OBJ:.o=.d) $(SLOPBOX_OBJS:.o=.d) \
         $(SLOPBOX_GUARD_TEST_OBJ:.o=.d) $(SLOPBOX_PS_RACE_TEST_OBJ:.o=.d) \
         $(SLOPBOX_FIND_RACE_TEST_OBJ:.o=.d) \
         $(SLOPSH_OBJS:.o=.d) $(SLOPSH_FAULT_OBJ:.o=.d) \
         $(LOGFWD_TEST_OBJ:.o=.d) $(LOGFWD_TEST_IMPL:.o=.d)

-include $(RATELIMIT_TEST_OBJS:.o=.d) $(RATELIMIT_TEST_UBSAN_OBJS:.o=.d) \
         $(SLOPLOGD_UBSAN_OBJS:.o=.d)

-include $(SLOPCRYPTO_OBJS:.o=.d) $(SLOPCRYPTO_TEST_OBJ:.o=.d) \
         $(SLOPCRYPTO_UBSAN_OBJS:.o=.d) $(SLOPCRYPTO_TEST_UBSAN_OBJ:.o=.d)

-include $(JOURNAL_FUZZ_OBJ:.o=.d) $(JOURNAL_FUZZ_DEBUG_OBJ:.o=.d) \
         $(JOURNAL_FUZZ_DEBUG_IMPL:.o=.d) $(JOURNAL_FUZZ_UBSAN_OBJ:.o=.d) \
         $(JOURNAL_FUZZ_UBSAN_IMPL:.o=.d)

-include $(SLOPUSER_OBJS:.o=.d) $(SLOPUSER_TEST_OBJS:.o=.d) \
         $(GETTY_OBJS:.o=.d) $(LOGIN_OBJS:.o=.d) $(PASSWD_OBJS:.o=.d) \
         $(PASSWD_TEST_OBJS:.o=.d) $(SLOPUSER_AUTH_TEST_OBJ:.o=.d)

-include $(SLOPINIT_UBSAN_OBJS:.o=.d) $(SLOPCTL_UBSAN_OBJ:.o=.d) \
         $(SLOPLOGD_UBSAN_OBJS:.o=.d) $(SLOPBOX_UBSAN_OBJS:.o=.d) \
         $(SLOPUSER_UBSAN_OBJS:.o=.d) $(SLOPUSER_TEST_UBSAN_OBJS:.o=.d) \
         $(LOGIN_UBSAN_OBJS:.o=.d) $(PASSWD_UBSAN_OBJS:.o=.d) \
         $(PASSWD_TEST_UBSAN_OBJS:.o=.d)

-include $(SLOPCC_OBJS:.o=.d) $(SLOPCC_UBSAN_OBJS:.o=.d) $(SLOPCC_PP_FUZZ_OBJS:.o=.d) \
         $(SLOPCC_PARSE_FUZZ_OBJS:.o=.d) $(SLOPCC_SEMA_FUZZ_OBJS:.o=.d) \
         $(SLOPAS_OBJS:.o=.d) $(SLOPAS_UBSAN_OBJS:.o=.d) $(SLOPAS_FUZZ_OBJS:.o=.d) \
         $(SLOPLD_OBJS:.o=.d) $(SLOPLD_UBSAN_OBJS:.o=.d) $(SLOPARC_OBJS:.o=.d) \
         $(SLOPARC_UBSAN_OBJS:.o=.d) $(SLOPLD_FUZZ_OBJS:.o=.d) \
         $(CC_COMMAND_OBJS:.o=.d) $(CC_COMMAND_UBSAN_OBJS:.o=.d)

-include $(SLOPNET_OBJS:.o=.d) $(SLOPNET_PARSER_TEST_OBJS:.o=.d) $(RESOLV_TEST_OBJ:.o=.d)

# make object-deps-test fails for a C or assembly object whose .d file is not read here.
-include $(STAGE6_JOURNAL_RECORD_OBJ:.o=.d) $(STAGE6_CRASH_WRITER_OBJ:.o=.d) \
         $(SANDBOX_PROBE_OBJ:.o=.d) $(OBJ)/tests/rust/native-init.d

-include $(LOGIN_SURVIVOR_OBJ:.o=.d)
-include $(PASSWD_LOCK_PROBE_OBJ:.o=.d)
