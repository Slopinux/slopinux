# Rules of slopnet, read by the top Makefile after every vars.mk.

.PHONY: slopnet slopnet-test slopnet-parser-test slopnet-unit slopnet-fuzz slopnet-initramfs \
    slopnet-dhcp-initramfs run-test-slopnet run-test-slopnet-dhcp net-kernel-selection-force

ALL_TARGETS += $(SLOPNET_AUDIT)
CHECK_TARGETS += slopnet-test slopnet-unit slopnet-fuzz
QEMU_SUITES += run-test-slopnet run-test-slopnet-dhcp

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

slopnet-initramfs: $(SLOPNET_INITRAMFS)

# Track the selection by content, not the selected kernel's mtime alone. An
# older-dated kernel must invalidate modules and all images that contain them.
net-kernel-selection-force:

$(NET_KMODS)/selected-kernel: net-kernel-selection-force scripts/kernel-module.py
	@$(PYTHON) scripts/kernel-module.py --select "$(KERNEL)" $(NET_KMODS) $(NET_MODULES)

$(NET_KMODS)/load-order: scripts/kernel-module.py scripts/kernel-version.py \
                         $(NET_KMODS)/selected-kernel $(wildcard $(KERNEL))
	@$(BUILD_STEP) $(LOGS)/kmods-net.log \
	    $(PYTHON) scripts/kernel-module.py "$(KERNEL)" $(NET_KMODS) $(NET_MODULES)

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

# QEMU user networking with a virtio card; the runner serves TCP on the host side.
run-test-slopnet: $(SLOPNET_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" INITRAMFS="$(SLOPNET_INITRAMFS)" \
	    TIMEOUT="$(TIMEOUT)" $(PYTHON) scripts/tests/slopnet-qemu-test.py

# The same checks with eth0 configured by slopnet dhcp from QEMU's DHCP server.
run-test-slopnet-dhcp: $(SLOPNET_DHCP_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPNET_DHCP_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slopnet DHCP)" $(PYTHON) scripts/tests/slopnet-qemu-test.py

slopnet-test: $(SLOPNET_AUDIT) $(SLOPNET_PARSER_TEST_AUDIT)
	@BUILD="$(BUILD)" $(PYTHON) tests/slopnet/test_slopnet.py

slopnet-unit: $(SLOPNET_PARSER_TEST_AUDIT)
	@$(SLOPNET_PARSER_TEST) unit

# At least 10,000 inputs per parser (Stage 9 criterion 3); a hang fails by timeout.
slopnet-fuzz: $(SLOPNET_PARSER_TEST_AUDIT)
	@timeout 600 $(SLOPNET_PARSER_TEST) fuzz $(SLOPNET_FUZZ_CASES)

# Header dependencies generated by -MMD.
-include $(SLOPNET_OBJS:.o=.d) $(SLOPNET_PARSER_TEST_OBJS:.o=.d)
