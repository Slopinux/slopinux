# What sdk/component.mk has to know about slopsh.

# The version of the next release, only here: `slopsh --version` prints the language's version.
RELEASE_VERSION  := 0.1.0
RELEASE_PROGRAMS := slopsh
RELEASE_SOURCES  := LICENSE $(wildcard slopsh/*.[ch])
UBSAN_PROGRAMS   := slopsh-ubsan slopsh-fault-test-ubsan

# The host suites depend on timing, so nothing runs beside them with make -j.
CHECK_TARGETS += .WAIT slopsh-test slopsh-test-ubsan .WAIT

$(eval $(call BOOT_TEST,slopsh,tests/slopsh/boot.sl,slopsh))

# The host suites also run slopbox and spam (slopsh-001). Both are the SDK's, which has
# slopbox in its test image. They were audited where they were built, and the SDK's
# SHA256SUMS covers them.
export SLOPSH_SPAM := $(CURDIR)/$(SDK)/bin/spam
slopsh-test-tools: $(BIN)/slopbox

$(BIN)/slopbox: $(SDK)/image/base.cpio
	@rm -rf $(BUILD)/test/sdk-image
	@mkdir -p $(dir $@) $(BUILD)/test
	@$(PYTHON) $(SDK)/mkcpio.py --extract $< $(BUILD)/test/sdk-image
	@cp $(BUILD)/test/sdk-image/bin/slopbox $@
