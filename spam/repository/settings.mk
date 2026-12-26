# What sdk/component.mk has to know about spam.

# The version of the next release. `spam --version` prints it too, from spam/src/cli.rs: raise
# both. 0.1.0 was published from Slopinux/slopinux, so the first release here is 0.1.1. There are
# no RELEASE_SOURCES, because Slopinux has no Rust compiler to build a recipe with (D-167).
RELEASE_VERSION  := 0.1.0
RELEASE_PROGRAMS := spam
UBSAN_PROGRAMS   := spam-https-test-ubsan

$(eval $(call BOOT_TEST,spam,tests/spam/boot.sl,spam))

# These two bound wall-clock times tightly, so they run alone and after the others.
CHECK_TARGETS += .WAIT spam-http-run .WAIT spam-https-run .WAIT

# The programs of other components that the test images hold and the suites run: those of the
# SDK's test image, and slophello, which is built from the copy of its source. They are not
# in RELEASE_PROGRAMS.
IMAGE_PROGRAMS := slopsh slopbox slopnet
$(BUILD)/sdk-image/.done: sdk/image/base.cpio sdk/mkcpio.py
	@rm -rf $(@D)
	@mkdir -p $(@D)
	@$(PYTHON) sdk/mkcpio.py --extract $< $(@D)/root
	@touch $@

$(IMAGE_PROGRAMS:%=$(BUILD)/.audit-%): $(BUILD)/.audit-%: $(BUILD)/sdk-image/.done
	@mkdir -p $(BIN)
	@install -m 755 $(BUILD)/sdk-image/root/bin/$* $(BIN)/$*
	@touch $@

$(SLOPHELLO_AUDIT): slophello/slophello.c $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(OBJ)/slophello $(BIN)
	@$(BUILD_STEP) $(LOGS)/compile-slophello.log \
	    $(CC) $(CFLAGS) -c -o $(OBJ)/slophello/slophello.o $<
	@$(BUILD_STEP) $(LOGS)/link-slophello.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$(BIN)/slophello.map -o $(BIN)/slophello \
	    $(OBJ)/slophello/slophello.o $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@$(BUILD_STEP) $(LOGS)/audit-slophello.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(BIN)/slophello.map $(BIN)/slophello
	@touch $@

# The network modules of KERNEL for the images of the HTTP suites, chosen again when KERNEL
# names another kernel.
NET_MODULES := virtio_pci virtio_net
.PHONY: net-kernel-selection
$(NET_KMODS)/selected-kernel: net-kernel-selection
	@$(PYTHON) sdk/kernel-module.py --select "$(KERNEL)" $(NET_KMODS) $(NET_MODULES)

$(NET_KMODS)/load-order: $(NET_KMODS)/selected-kernel $(wildcard $(KERNEL))
	@$(BUILD_STEP) $(LOGS)/kmods-net.log \
	    $(PYTHON) sdk/kernel-module.py "$(KERNEL)" $(NET_KMODS) $(NET_MODULES)
