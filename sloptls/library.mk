# The rule of the library sloptls (Stage 8 #13 part 3, D-115): X.509, chain validation, host
# names and the TLS 1.3 client. It needs only vars.mk and this directory, which a release of
# sloptls holds, so a program that links the library reads the two files too (D-254). What
# links it also links slopcrypto.

.PHONY: clippy-sloptls-library

$(SLOPTLS_RLIB): $(wildcard sloptls/src/*.rs sloptls/src/client/*.rs) $(SLOPLIBC_RLIB) \
                 $(SLOPCRYPTO_RLIB)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@$(BUILD_STEP) $(LOGS)/rustc-sloptls-library.log \
	    $(RUSTC) $(RUSTFLAGS) --crate-type rlib --crate-name sloptls --extern sloplibc=$(SLOPLIBC_RLIB) \
	    --extern slopcrypto=$(SLOPCRYPTO_RLIB) \
	    --out-dir $(dir $@) --emit=link,dep-info=$(RUST_DEPS)/sloptls-library.d sloptls/src/lib.rs
-include $(RUST_DEPS)/sloptls-library.d

clippy-sloptls-library: $(SLOPLIBC_RLIB) $(SLOPCRYPTO_RLIB)
	@mkdir -p $(BUILD)/test/clippy/sloptls-library
	@$(BUILD_STEP) $(LOGS)/clippy-sloptls-library.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type rlib --crate-name sloptls --extern sloplibc=$(SLOPLIBC_RLIB) \
	    --extern slopcrypto=$(SLOPCRYPTO_RLIB) \
	    --out-dir $(BUILD)/test/clippy/sloptls-library --emit=metadata sloptls/src/lib.rs
CLIPPY_TARGETS += clippy-sloptls-library
CLIPPY_ROOTS += sloptls/src/lib.rs
