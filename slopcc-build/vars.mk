# Variables of the slopcc build: the C components of this repository compiled by slopcc, their
# suites and their images. slopcc/ has the compiler and its own suites, and moves to a
# repository of its own; these files stay here (D-253).

# These two suites also run on stage 2's tools (14m, slopcc/rules.mk).
SLOPCC_STAGE2_SUITES += slopcc-build-check-test slopcc-libc-compare-test

# The release of slopcc that slopcc.lock pins (D-278), unpacked by scripts/slopcc-pin.py. A make
# that a test starts with a BUILD of its own takes the downloaded file from the first one's.
SLOPCC_LOCK      := slopcc-build/slopcc.lock
export SLOPCC_DOWNLOADS ?= $(BUILD)/downloads
SLOPCC_PINNED    := $(BUILD)/slopcc-pinned
# slophello's package and recipe, made with that slopcc (D-219), in release/.
SLOPHELLO_PACKAGE         := $(BUILD)/slophello-package
SLOPHELLO_PACKAGE_VERSION := 0.1.0

# The slopcc build (Stage 8 #14i, D-145, docs/slopcc/README.md §15): sloplibc's
# start.o and libsloplibc.a (default and debug allocator) and libc-test built by
# slopcc, slopas, sloparc and slopld alone, in their own tree SLOPB beside the GCC
# build, which is unchanged. `make slopcc-libc` runs scripts/slopcc-libc.mk through
# scripts/slopcc-build.py (an empty environment whose PATH holds mkdir and those four
# tools, every command recorded and held to fixed forms, every file reproduced by a
# replay of the recorded commands). The same -I/-D/-U options as the GCC build.
# SLOPB_OPT=-O1 (14l, D-151) makes the same build with slopcc -O1 in its own tree
# build/slop-O1, with its own run tree, audit stamps and images (each name gets -O1);
# empty, the default, is the unoptimised build of 14i and 14j.
# SLOPB_TOOLS is the slopcc to use: the directory of slopcc, slopas, sloparc and slopld. It
# is the only place where these files name the compiler (D-253): bin/ of the pinned package by
# default, or of any other one, for example a candidate. Then every tool has to be there.
SLOPB_PINNED_TOOLS := $(SLOPCC_PINNED)/packages/slopcc/payload/bin
SLOPB_TOOLS    ?= $(SLOPB_PINNED_TOOLS)
SLOPB_TOOLS_READY := $(if $(filter $(SLOPB_PINNED_TOOLS),$(abspath $(SLOPB_TOOLS))),\
    $(SLOPCC_PINNED)/SHA256SUMS,$(addprefix $(SLOPB_TOOLS)/,slopcc slopas sloparc slopld))
SLOPB_OPT      ?=
ifneq ($(filter-out -O1,$(SLOPB_OPT)),)
$(error SLOPB_OPT is empty or -O1, not $(SLOPB_OPT))
endif
SLOPB          := $(abspath $(BUILD))/slop$(SLOPB_OPT)
SLOPB_OBJ      := $(SLOPB)/obj
SLOPB_STAMP    := $(SLOPB)/.built
# The SHA-256 of the tools SLOPB was made with. An installed package's files can be older
# than SLOPB, so their times do not show that the compiler is another one.
SLOPB_TOOLS_RECORD := $(SLOPB).tools
SLOPB_CPPFLAGS := $(filter -I% -D% -U%,$(CFLAGS))
# The directories the slopcc build reads (its sources, headers and makefile); the check
# hashes them before and after the build and fails on a read anywhere else (D-145).
SLOPB_SOURCE_DIRS := sloplibc slopinit sloplogd tests/sloplibc scripts
SLOPB_HEADERS  := $(sort $(wildcard sloplibc/include/*.h sloplibc/include/*/*.h \
                    sloplibc/arch/x86_64/*.h sloplibc/src/*.h slopinit/*.h sloplogd/*.h \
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
SLOPB_COMPONENT_DIRS := slopcrypto/src tests/slopcrypto slopauth/src slopuser tests/slopuser \
                        tests/login slophello tests/stage6 stage6-crash-writer stage6-journal-record \
                        slopinit slopctl sloplogd sloplog tests/sloplogd tests/slopinit \
                        tests/slopinit-selftest tests/slopctl \
                        slopbox tests/slopbox slopgfx tests/slopgfx slopnet tests/slopnet slopsh \
                        tests/slopsh
# 14j (D-149): the components' sources, the headers their -I options reach and their
# test programs' sources (the directories the recorded commands read: every source's
# directory and every -I directory, by top directory; slopcrypto, as slopauth, for src/ and
# include/). The driver copies them for its replay, so one left out fails the replay.
SLOPB_SOURCE_DIRS += slophello slopcrypto slopauth slopuser slopctl sloplog slopbox slopgfx \
                     slopnet slopsh stage6-crash-writer stage6-journal-record \
                     tests/slopcrypto tests/slopuser tests/login tests/stage6 tests/slopinit \
                     tests/slopinit-selftest tests/slopctl \
                     tests/sloplogd tests/slopbox tests/slopgfx tests/slopnet tests/slopsh
SLOPB_HEADERS  += $(sort $(foreach d,$(SLOPB_COMPONENT_DIRS) slopcrypto/include \
                    slopauth/include slopinit/include sloplogd/include,$(wildcard $(d)/*.h)))
# rust-abi.c is the C half of a program in Rust, which slopcc does not build (nor sloplibc's).
SLOPB_SRCS     += $(filter-out tests/slopcrypto/rust-abi.c,\
                      $(sort $(foreach d,$(SLOPB_COMPONENT_DIRS),$(wildcard $(d)/*.c)))) \
                  tests/sloplibc/resolv-test.c tests/sloplibc/thread-fault.c
SLOPB_CRYPTO_LIB := $(SLOPB)/lib/libslopcrypto.a
SLOPB_AUTH_LIB   := $(SLOPB)/lib/libslopauth.a
# The C test programs the GCC build builds only with UBSan traps (slopnet-parser-test,
# resolv-test) were built here from plain objects of the same sources until 14k (D-149
# choice 3); since 14k they are the GCC build's UBSan programs, as below (D-150).
# The programs of the 14j part, by name (each has a GCC-built twin with the stamp
# $(BUILD)/.audit-NAME; thread-fault has the twin without a stamp), and for each its link
# inputs: the GCC build's in its order, mapped by slopb. Recursive
# variables: some of the lists they name are defined later.
SLOPB_COMPONENT_PROGRAMS := slophello slopcrypto-test slopuser slopuser-test getty login login-verify \
    login-tty-survivor passwd passwd-test passwd-lock-probe slopuser-auth-test stage6-disk-test stage6-journal-record \
    stage6-crash-writer slopinit slopctl sloplogd sloplog journal-test ratelimit-test \
    journal-fuzz journal-fuzz-debug slopinit-test logfwd-test slopinit-selftest \
    slopinit-test-service slopinit-control-test slopctl-at-path slopbox slopbox-guard-test slopbox-ps-race-test \
    slopbox-find-race-test slopgfx slopgfx-test slopnet slopnet-parser-test resolv-test \
    slopsh slopsh-fault-test thread-fault
SLOPB_SL  = $(SLOPLIBC_START) $(SLOPLIBC_LIB)
SLOPB_CSL = $(SLOPCRYPTO_LIB) $(SLOPB_SL)
SLOPB_ASL = $(SLOPAUTH_LIB) $(SLOPB_CSL)
SLOPB_LINK_slophello = $(SLOPHELLO_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopcrypto_test = $(SLOPCRYPTO_TEST_OBJ) $(SLOPB_CSL)
SLOPB_LINK_slopuser = $(SLOPUSER_OBJS) $(SLOPB_ASL)
SLOPB_LINK_slopuser_test = $(SLOPUSER_TEST_OBJS) $(SLOPB_CSL)
SLOPB_LINK_getty = $(GETTY_OBJS) $(SLOPB_ASL)
SLOPB_LINK_login = $(LOGIN_OBJS) $(SLOPB_ASL)
SLOPB_LINK_login_verify = $(LOGIN_VERIFY_OBJS) $(SLOPB_ASL)
SLOPB_LINK_login_tty_survivor = $(LOGIN_SURVIVOR_OBJ) $(SLOPB_SL)
SLOPB_LINK_passwd = $(PASSWD_OBJS) $(SLOPB_ASL)
SLOPB_LINK_passwd_test = $(PASSWD_TEST_OBJS) $(SLOPB_CSL)
SLOPB_LINK_passwd_lock_probe = $(PASSWD_LOCK_PROBE_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopuser_auth_test = $(SLOPUSER_AUTH_TEST_OBJ) $(LOGIN_REQUEST_OBJ) $(SLOPB_ASL)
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
SLOPB_LINK_slopinit_selftest = $(SLOPINIT_SELFTEST_OBJ) $(SLOPINIT_CONTROL_MESSAGES) $(SLOPB_SL)
SLOPB_LINK_slopinit_control_test = $(SLOPINIT_CONTROL_TEST_OBJS) $(SLOPB_SL)
SLOPB_LINK_slopctl_at_path = $(SLOPCTL_AT_PATH_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopinit_test_service = $(SLOPINIT_SERVICE_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopbox = $(SLOPBOX_OBJS) $(SLOPB_SL)
SLOPB_LINK_slopbox_guard_test = $(SLOPBOX_GUARD_TEST_OBJ) $(OBJ)/slopbox/common.o $(SLOPB_SL)
SLOPB_LINK_slopbox_ps_race_test = $(SLOPBOX_PS_RACE_TEST_OBJ) $(OBJ)/slopbox/proc.o \
                                  $(OBJ)/slopbox/common.o $(SLOPB_SL)
SLOPB_LINK_slopbox_find_race_test = $(SLOPBOX_FIND_RACE_TEST_OBJ) $(SLOPB_SL)
SLOPB_LINK_slopgfx = $(SLOPGFX_OBJS) $(SLOPB_SL)
SLOPB_LINK_slopgfx_test = $(SLOPGFX_TEST_OBJ) \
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
SLOPB_WRAP_slopsh_fault_test := $(SLOPSH_FAULT_WRAPS)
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
                         $(SLOPB)/lib/libslopcrypto-ubsan.a $(SLOPB)/lib/libslopauth-ubsan.a
SLOPB_UBSAN_PROGRAMS  := libc-test-ubsan libc-test-ubsan-debug malloc-debug-ubsan ubsan-trap \
    slopcrypto-test-ubsan ratelimit-test-ubsan journal-fuzz-ubsan slopgfx-ubsan \
    slopgfx-test-ubsan slopsh-ubsan slopsh-fault-test-ubsan slopinit-ubsan slopctl-ubsan \
    slopctl-at-path-ubsan \
    sloplogd-ubsan slopbox-ubsan slopuser-ubsan slopuser-test-ubsan login-ubsan login-verify-ubsan \
    passwd-ubsan passwd-test-ubsan
SLOPB_USL  = $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
SLOPB_UDSL = $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_DEBUG_LIB)
SLOPB_UCSL = $(SLOPCRYPTO_UBSAN_LIB) $(SLOPB_USL)
SLOPB_UASL = $(SLOPAUTH_UBSAN_LIB) $(SLOPB_UCSL)
SLOPB_LINK_libc_test_ubsan = $(LIBC_TEST_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_libc_test_ubsan_debug = $(LIBC_TEST_UBSAN_DEBUG_OBJS) $(SLOPB_UDSL)
SLOPB_LINK_malloc_debug_ubsan = $(MALLOC_DEBUG_UBSAN_OBJ) $(SLOPB_UDSL)
SLOPB_LINK_ubsan_trap = $(UBSAN_TRAP_OBJ) $(SLOPB_USL)
SLOPB_LINK_slopcrypto_test_ubsan = $(SLOPCRYPTO_TEST_UBSAN_OBJ) $(SLOPB_UCSL)
SLOPB_LINK_ratelimit_test_ubsan = $(RATELIMIT_TEST_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_journal_fuzz_ubsan = $(JOURNAL_FUZZ_UBSAN_OBJ) $(JOURNAL_FUZZ_UBSAN_IMPL) $(SLOPB_USL)
SLOPB_LINK_slopgfx_ubsan = $(SLOPGFX_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_slopgfx_test_ubsan = $(SLOPGFX_TEST_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_slopsh_ubsan = $(SLOPSH_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_slopsh_fault_test_ubsan = $(SLOPSH_UBSAN_OBJS) $(SLOPSH_UBSAN_FAULT_OBJ) $(SLOPB_USL)
SLOPB_LINK_slopinit_ubsan = $(SLOPINIT_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_slopctl_ubsan = $(SLOPCTL_UBSAN_OBJ) $(SLOPB_USL)
SLOPB_LINK_slopctl_at_path_ubsan = $(SLOPCTL_AT_PATH_UBSAN_OBJ) $(SLOPB_USL)
SLOPB_LINK_sloplogd_ubsan = $(SLOPLOGD_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_slopbox_ubsan = $(SLOPBOX_UBSAN_OBJS) $(SLOPB_USL)
SLOPB_LINK_slopuser_ubsan = $(SLOPUSER_UBSAN_OBJS) $(SLOPB_UASL)
SLOPB_LINK_slopuser_test_ubsan = $(SLOPUSER_TEST_UBSAN_OBJS) $(SLOPB_UCSL)
SLOPB_LINK_login_ubsan = $(LOGIN_UBSAN_OBJS) $(SLOPB_UASL)
SLOPB_LINK_login_verify_ubsan = $(LOGIN_VERIFY_UBSAN_OBJS) $(SLOPB_UASL)
SLOPB_LINK_passwd_ubsan = $(PASSWD_UBSAN_OBJS) $(SLOPB_UASL)
SLOPB_LINK_passwd_test_ubsan = $(PASSWD_TEST_UBSAN_OBJS) $(SLOPB_UCSL)
SLOPB_WRAP_slopsh_fault_test_ubsan := $(SLOPSH_FAULT_WRAPS)
SLOPB_WRAP_libc_test_ubsan := free
SLOPB_WRAP_libc_test_ubsan_debug := free
SLOPB_ALL_PROGRAMS = $(SLOPB_COMPONENT_PROGRAMS) $(SLOPB_UBSAN_PROGRAMS)
slopb_var = SLOPB_LINK_$(subst -,_,$(1))
# What slopcc-libc.mk gets for the components: the programs, each one's inputs, the
# objects of libslopcrypto.a and libslopauth.a; for 14k the objects of the UBSan archives and
# UBSAN_FLAGS.
SLOPB_COMPONENT_VARS = SLOPB_PROGRAMS="$(SLOPB_ALL_PROGRAMS)" \
    SLOPB_CRYPTO_OBJS='$(call slopb,$(SLOPCRYPTO_OBJS))' \
    SLOPB_AUTH_OBJS='$(call slopb,$(SLOPAUTH_OBJS))' \
    $(foreach p,$(SLOPB_ALL_PROGRAMS),$(call slopb_var,$(p))='$(call slopb,$($(call slopb_var,$(p))))') \
    $(foreach p,$(subst -,_,$(SLOPB_ALL_PROGRAMS)),$(if $(SLOPB_WRAP_$(p)),SLOPB_WRAP_$(p)="$(SLOPB_WRAP_$(p))")) \
    SLOPB_UBSAN_FLAGS="$(UBSAN_FLAGS)" \
    SLOPB_LIBC_UBSAN_OBJS='$(call slopb,$(SLOPLIBC_UBSAN_OBJS))' \
    SLOPB_LIBC_UBSAN_DEBUG_OBJS='$(call slopb,$(SLOPLIBC_UBSAN_DEBUG_OBJS))' \
    SLOPB_CRYPTO_UBSAN_OBJS='$(call slopb,$(SLOPCRYPTO_UBSAN_OBJS))' \
    SLOPB_AUTH_UBSAN_OBJS='$(call slopb,$(SLOPAUTH_UBSAN_OBJS))'
SLOPB_AUDITS   += $(addprefix $(BUILD)/.audit-slopb$(SLOPB_OPT)-,$(SLOPB_ALL_PROGRAMS))
SLOPB_ACCOUNT_AUDITS := $(addprefix $(BUILD)/.audit-slopb$(SLOPB_OPT)-,slopuser login passwd \
                          slopuser-ubsan login-ubsan passwd-ubsan login-verify login-verify-ubsan)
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
