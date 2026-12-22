# Rules of sloptls, read by the top Makefile after every vars.mk.

.PHONY: clippy-sloptls-library clippy-sloptls-hooks-library sloptls-hooks-probe \
    sloptls-test-run sloptls-fuzz-run sloptls-loopback-run

ALL_TARGETS += $(BUILD)/.audit-sloptls-test $(BUILD)/.audit-sloptls-test-ubsan \
    $(BUILD)/.audit-sloptls-fuzz $(BUILD)/.audit-sloptls-trace \
    $(BUILD)/.audit-sloptls-trace-ubsan $(BUILD)/.audit-sloptls-loopback
CHECK_TARGETS += sloptls-test-run sloptls-fuzz-run sloptls-loopback-run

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

clippy-sloptls-library: $(SLOPLIBC_RLIB)
	@mkdir -p $(BUILD)/test/clippy/sloptls-library
	@$(BUILD_STEP) $(LOGS)/clippy-sloptls-library.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type rlib --crate-name sloptls --extern sloplibc=$(SLOPLIBC_RLIB) \
	    --out-dir $(BUILD)/test/clippy/sloptls-library --emit=metadata sloptls/src/lib.rs
CLIPPY_TARGETS += clippy-sloptls-library
CLIPPY_ROOTS += sloptls/src/lib.rs
$(SLOPTLS_HOOKS_RLIB): $(wildcard sloptls/src/*.rs sloptls/src/client/*.rs) $(SLOPLIBC_RLIB)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@$(BUILD_STEP) $(LOGS)/rustc-sloptls-hooks-library.log \
	    $(RUSTC) $(RUSTFLAGS) --cfg sloptls_test_hooks --crate-type rlib --crate-name sloptls \
	    --extern sloplibc=$(SLOPLIBC_RLIB) \
	    --out-dir $(dir $@) --emit=link,dep-info=$(RUST_DEPS)/sloptls-hooks-library.d sloptls/src/lib.rs
-include $(RUST_DEPS)/sloptls-hooks-library.d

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
sloptls-hooks-probe: $(SLOPTLS_RLIB) $(SLOPTLS_HOOKS_RLIB)
	@RUSTC="$(RUSTC)" RUSTFLAGS="$(RUSTFLAGS)" $(PYTHON) -I scripts/tests/sloptls-hooks-probe.py \
	    "$(BUILD)" "$(SLOPTLS_RLIB)" "$(SLOPTLS_HOOKS_RLIB)" "$(SLOPLIBC_RLIB)" "$(LIBDIR)"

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
