# The rules of the library itself: start.o, libsloplibc.a, its UBSan build and the Rust crate. They
# need only vars.mk, objects.mk and this directory, which a release of sloplibc holds. A
# component whose repository has this file beside the SDK links what these rules build, and
# nothing of the SDK's own sloplibc (D-260).

.PHONY: clippy-sloplibc

$(OBJ)/sloplibc/%.o: sloplibc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-sloplibc-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(SLOPLIBC_PRIVATE) -c -o $@ $<

$(OBJ)/sloplibc/%.o: sloplibc/%.S
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-sloplibc-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(SLOPLIBC_PRIVATE) -c -o $@ $<

$(SLOPLIBC_LIB): $(SLOPLIBC_OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(BUILD_STEP) $(LOGS)/archive-libsloplibc.log \
	    $(AR) rcs $@ $(SLOPLIBC_OBJS)

# A release has the startup object beside the library.
$(LIBDIR)/start.o: $(SLOPLIBC_START)
	@mkdir -p $(dir $@)
	@cp $< $@

# UBSan trap build (criterion 5a), for test programs.
$(OBJ)/ubsan/sloplibc/%.o: sloplibc/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-sloplibc-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(SLOPLIBC_PRIVATE) $(UBSAN_FLAGS) -c -o $@ $<

$(OBJ)/ubsan/sloplibc/%.o: sloplibc/%.S
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-sloplibc-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(SLOPLIBC_PRIVATE) $(UBSAN_FLAGS) -c -o $@ $<

$(SLOPLIBC_UBSAN_LIB): $(SLOPLIBC_UBSAN_OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(BUILD_STEP) $(LOGS)/archive-libsloplibc-ubsan.log \
	    $(AR) rcs $@ $(SLOPLIBC_UBSAN_OBJS)

$(SLOPLIBC_RLIB): $(wildcard sloplibc/rust/*.rs)
	@mkdir -p $(dir $@) $(RUST_DEPS)
	@$(BUILD_STEP) $(LOGS)/rustc-sloplibc.log \
	    $(RUSTC) $(RUSTFLAGS) --crate-type rlib --crate-name sloplibc \
	    --out-dir $(dir $@) --emit=link,dep-info=$(RUST_DEPS)/sloplibc.d \
	    sloplibc/rust/lib.rs

clippy-sloplibc:
	@mkdir -p $(BUILD)/test/clippy/sloplibc
	@$(BUILD_STEP) $(LOGS)/clippy-sloplibc.log \
	    $(CLIPPY) $(CLIPPYFLAGS) --crate-type rlib --crate-name sloplibc \
	    --out-dir $(BUILD)/test/clippy/sloplibc --emit=metadata sloplibc/rust/lib.rs
CLIPPY_TARGETS += clippy-sloplibc
CLIPPY_ROOTS += sloplibc/rust/lib.rs

-include $(RUST_DEPS)/sloplibc.d

-include $(SLOPLIBC_OBJS:.o=.d) $(SLOPLIBC_START:.o=.d) $(SLOPLIBC_UBSAN_OBJS:.o=.d) \
    $(SLOPLIBC_UBSAN_START:.o=.d)
