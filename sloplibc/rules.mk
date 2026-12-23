# Rules of sloplibc, read by the top Makefile after every vars.mk.

.PHONY: resolv-test resolv-unit resolv-fuzz resolv-host-test libc-test-run libc-test-debug \
    libc-test-ubsan libc-test-ubsan-debug malloc-debug-ubsan ubsan-trap ubsan-trap-run \
    malloc-debug malloc-debug-run malloc-test malloc-test-run userdb-fuzz libc-test-initramfs \
    libc-test-ubsan-initramfs run-test-libc run-test-libc-ubsan math-consts-check rust-test \
    rust-test-run rust-test-initramfs run-test-rust clippy-sloplibc thread-fault-test \
    libc-test-parallel libc-test-limits

ALL_TARGETS += $(RUST_TEST_AUDIT)
CHECK_TARGETS += libc-test-run malloc-debug-run libc-test-parallel libc-test-limits \
    malloc-test-run ubsan-trap-run userdb-fuzz resolv-unit resolv-fuzz resolv-host-test \
    config-fuzz libc-test-initramfs libc-test-ubsan-initramfs math-consts-check rust-test-run \
    rust-test-initramfs
QEMU_SUITES += run-test-libc run-test-libc-ubsan run-test-rust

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

$(SLOPLIBC_RLIB): $(wildcard sloplibc/rust/*.rs)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@$(BUILD_STEP) $(LOGS)/rustc-sloplibc.log \
	    $(RUSTC) $(RUSTFLAGS) --crate-type rlib --crate-name sloplibc \
	    --out-dir $(dir $@) --emit=link,dep-info=$(RUST_DEPS)/sloplibc.d \
	    sloplibc/rust/lib.rs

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

clippy-sloplibc:
	@mkdir -p $(BUILD)/test/clippy/sloplibc
	@$(BUILD_STEP) $(LOGS)/clippy-sloplibc.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type rlib --crate-name sloplibc \
	    --out-dir $(BUILD)/test/clippy/sloplibc --emit=metadata sloplibc/rust/lib.rs
CLIPPY_TARGETS += clippy-sloplibc
CLIPPY_ROOTS += sloplibc/rust/lib.rs

-include $(RUST_DEPS)/sloplibc.d

rust-test: $(RUST_TEST_AUDIT)

rust-test-run: $(RUST_TEST_AUDIT)
	@BUILD="$(BUILD)" RUST_SYSROOT="$(RUST_SYSROOT)" scripts/tests/rust-test.sh

$(RUST_TEST_INITRAMFS): $(RUST_TEST_AUDIT) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-rust-test.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(RUST_TEST) $@ $(ROOTFS_RUST_TEST)

rust-test-initramfs: $(RUST_TEST_INITRAMFS)

run-test-rust: $(RUST_TEST_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(RUST_TEST_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" QEMU_SMP=2 LABEL="QEMU boot (rust-test)" BANNER="rust-test: PASS" \
	    scripts/run-qemu.sh test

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

thread-fault-test: $(THREAD_FAULT)
	@$(PYTHON) scripts/elf-audit.py --map $<.map $<
	@dir=$$(mktemp -d "$(BUILD)/thread-fault.XXXXXX") || exit 1; \
	    trap 'rm -rf "$$dir"' EXIT; cd "$$dir" && timeout 10 "$<"

# D-191: each libc-test build has its own measured per-run limit (debug and
# UBSan-debug are much slower on the D-070 host); RUN_TIMEOUT=N overrides every run.
libc-test-run: thread-fault-test $(LIBC_TEST_AUDIT) $(LIBC_TEST_DEBUG_AUDIT) $(LIBC_TEST_UBSAN_AUDIT) \
               $(LIBC_TEST_UBSAN_DEBUG_AUDIT)
	@BUILD="$(BUILD)" RUN_TIMEOUT="$(RUN_TIMEOUT)" scripts/tests/libc-test.sh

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

libc-test-initramfs: $(LIBC_TEST_INITRAMFS)

$(LIBC_TEST_INITRAMFS): $(LIBC_TEST_AUDIT) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-libc-test.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(LIBC_TEST) $@ $(ROOTFS_TEST)

libc-test-ubsan-initramfs: $(LIBC_TEST_UBSAN_INITRAMFS)

$(LIBC_TEST_UBSAN_INITRAMFS): $(LIBC_TEST_UBSAN_AUDIT) scripts/make-initramfs.sh scripts/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-libc-test-ubsan.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    scripts/make-initramfs.sh $(LIBC_TEST_UBSAN) $@ $(ROOTFS_TEST_UBSAN)

run-test-libc: $(LIBC_TEST_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(LIBC_TEST_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" QEMU_SMP=2 LABEL="QEMU boot (libc-test)" BANNER="libc-test: PASS" \
	    scripts/run-qemu.sh test

run-test-libc-ubsan: $(LIBC_TEST_UBSAN_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(LIBC_TEST_UBSAN_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" QEMU_SMP=2 LABEL="QEMU boot (libc-test-ubsan)" BANNER="libc-test: PASS" \
	    scripts/run-qemu.sh test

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

userdb-fuzz: $(LIBC_TEST_AUDIT) $(LIBC_TEST_DEBUG_AUDIT) $(LIBC_TEST_UBSAN_AUDIT) \
             tests/sloplibc/gen/gen-userdb-fuzz.py scripts/tests/userdb-fuzz-test.sh
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" scripts/tests/userdb-fuzz-test.sh

config-fuzz: $(LIBC_TEST_AUDIT) $(LIBC_TEST_DEBUG_AUDIT) $(LIBC_TEST_UBSAN_AUDIT) \
             tests/sloplibc/gen/gen-config-fuzz.py scripts/tests/config-fuzz-test.sh
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" scripts/tests/config-fuzz-test.sh

resolv-unit: $(RESOLV_TEST_AUDIT)
	@$(RESOLV_TEST) unit

# At least 10,000 generated DNS replies (Stage 9 criterion 3); a hang fails by timeout.
resolv-fuzz: $(RESOLV_TEST_AUDIT)
	@timeout 600 $(RESOLV_TEST) fuzz $(SLOPNET_FUZZ_CASES)

# The resolver and TCP connect against a scripted DNS server and TCP servers on loopback.
resolv-host-test: $(RESOLV_TEST_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) tests/sloplibc/resolv_test.py

# Header dependencies generated by -MMD.
-include $(SLOPLIBC_OBJS:.o=.d) $(SLOPLIBC_DEBUG_MALLOC:.o=.d) $(SLOPLIBC_START:.o=.d) \
    $(LIBC_TEST_OBJS:.o=.d) $(LIBC_TEST_DEBUG_OBJS:.o=.d) $(OBJ)/tests/sloplibc/thread-fault.d \
    $(MALLOC_DEBUG_OBJ:.o=.d) $(SLOPLIBC_UBSAN_OBJS:.o=.d) $(SLOPLIBC_UBSAN_START:.o=.d) \
    $(LIBC_TEST_UBSAN_OBJS:.o=.d) $(UBSAN_TRAP_OBJ:.o=.d) $(SLOPLIBC_UBSAN_DEBUG_MALLOC:.o=.d) \
    $(LIBC_TEST_UBSAN_DEBUG_OBJS:.o=.d) $(MALLOC_DEBUG_UBSAN_OBJ:.o=.d) \
    $(MALLOC_TEST_IMPLS:.o=.d) $(MALLOC_TEST_OBJS:.o=.d) $(RESOLV_TEST_OBJ:.o=.d)
