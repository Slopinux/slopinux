# The rules of the library itself: libslopcrypto.a, its UBSan build, the object with the test-only
# RSA entry and the Rust crate with the declarations. They need only vars.mk and this directory,
# which a release of slopcrypto holds, and the headers of sloplibc. A component whose repository
# has this file beside the SDK uses what these rules build, and nothing of the SDK's own
# slopcrypto (D-263).

.PHONY: clippy-slopcrypto

$(OBJ)/slopcrypto/%.o: slopcrypto/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopcrypto-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopcrypto/include -c -o $@ $<

$(SLOPCRYPTO_LIB): $(SLOPCRYPTO_OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(BUILD_STEP) $(LOGS)/archive-libslopcrypto.log \
	    $(AR) rcs $@ $(SLOPCRYPTO_OBJS)

# UBSan trap build, for test programs.
$(OBJ)/ubsan/slopcrypto/%.o: slopcrypto/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopcrypto-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopcrypto/include -c -o $@ $<

$(SLOPCRYPTO_UBSAN_LIB): $(SLOPCRYPTO_UBSAN_OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(BUILD_STEP) $(LOGS)/archive-libslopcrypto-ubsan.log \
	    $(AR) rcs $@ $(SLOPCRYPTO_UBSAN_OBJS)

# D-110: the test-only RSA entry (1024-bit minimum, for RFC 8448's key) is rsa.c compiled
# again with -DSLOPCRYPTO_RSA_TEST_ENTRY and linked only into the test binaries; the
# archive never contains it (slopcrypto-test.sh checks).
$(SLOPCRYPTO_RSA_TEST_ENTRY): slopcrypto/src/rsa.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopcrypto-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPCRYPTO_RSA_TEST_ENTRY -Islopcrypto/include -c -o $@ $<

$(SLOPCRYPTO_RLIB): $(wildcard slopcrypto/rust/*.rs)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@$(BUILD_STEP) $(LOGS)/rustc-slopcrypto.log \
	    $(RUSTC) $(RUSTFLAGS) --crate-type rlib --crate-name slopcrypto \
	    --out-dir $(dir $@) --emit=link,dep-info=$(RUST_DEPS)/slopcrypto.d \
	    slopcrypto/rust/lib.rs

clippy-slopcrypto:
	@mkdir -p $(BUILD)/test/clippy/slopcrypto
	@$(BUILD_STEP) $(LOGS)/clippy-slopcrypto.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type rlib --crate-name slopcrypto \
	    --out-dir $(BUILD)/test/clippy/slopcrypto --emit=metadata slopcrypto/rust/lib.rs
CLIPPY_TARGETS += clippy-slopcrypto
CLIPPY_ROOTS += slopcrypto/rust/lib.rs

-include $(RUST_DEPS)/slopcrypto.d

-include $(SLOPCRYPTO_OBJS:.o=.d) $(SLOPCRYPTO_UBSAN_OBJS:.o=.d) $(SLOPCRYPTO_RSA_TEST_ENTRY:.o=.d)
