# Rules of slopbox, read by the top Makefile after every vars.mk.

.PHONY: slopbox slopbox-test slopbox-guard-test slopbox-ps-race-test slopbox-find-race-test \
    run-test-slopbox-find-race slopbox-ubsan slopbox-test-ubsan

ALL_TARGETS += $(SLOPBOX_AUDIT)
CHECK_TARGETS += slopbox-test slopbox-test-ubsan
QEMU_SUITES += run-test-slopbox-find-race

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
	    $(PYTHON) $(ELF_AUDIT) --map $(SLOPBOX).map $(SLOPBOX)
	@touch $@
	@echo "slopbox: audited"

slopbox: $(SLOPBOX_AUDIT)

$(OBJ)/ubsan/slopbox/%.o: slopbox/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopbox-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopbox -c -o $@ $<

$(SLOPBOX_UBSAN): $(SLOPBOX_UBSAN_OBJS) $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopbox-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

slopbox-ubsan: $(SLOPBOX_UBSAN_AUDIT)

# Host suites run against the instrumented binaries where their path needs no root.
slopbox-test-ubsan: $(SLOPBOX_UBSAN_AUDIT) $(SLOPBOX_GUARD_TEST_AUDIT) \
                    $(SLOPBOX_PS_RACE_TEST_AUDIT) $(SLOPBOX_FIND_RACE_TEST_AUDIT)
	@mkdir -p $(BUILD)/test/ubsan-bin
	@ln -sf $(SLOPBOX_UBSAN) $(BUILD)/test/ubsan-bin/slopbox
	@BUILD="$(BUILD)" BOX="$(BUILD)/test/ubsan-bin/slopbox" PYTHON="$(PYTHON)" \
	    HOSTCAPS="$(CURDIR)/$(SCRIPTS)/hostcaps.py" \
	    SLOPBOX_TEST_WORK="$(BUILD)/test/slopbox-ubsan" scripts/tests/slopbox-test.sh

$(OBJ)/tests/slopbox/%.o: tests/slopbox/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopbox-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopbox -c -o $@ $<

$(SLOPBOX_GUARD_TEST): $(SLOPBOX_GUARD_TEST_OBJ) $(OBJ)/slopbox/common.o \
                        $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopbox-guard-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPBOX_GUARD_TEST_OBJ) $(OBJ)/slopbox/common.o \
	    $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPBOX_GUARD_TEST_AUDIT): $(SLOPBOX_GUARD_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopbox-guard-test.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(SLOPBOX_GUARD_TEST).map \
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
	    $(PYTHON) $(ELF_AUDIT) --map $(SLOPBOX_PS_RACE_TEST).map \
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
	    $(PYTHON) $(ELF_AUDIT) --map $(SLOPBOX_FIND_RACE_TEST).map \
	    $(SLOPBOX_FIND_RACE_TEST)
	@touch $@
	@echo "slopbox-find-race-test: audited"

slopbox-find-race-test: $(SLOPBOX_FIND_RACE_TEST_AUDIT)

$(SLOPBOX_FIND_RACE_INITRAMFS): $(SLOPBOX_FIND_RACE_TEST_AUDIT) $(SLOPBOX_AUDIT) \
                                scripts/tests/slopbox-find-race-test.sh $(SCRIPTS)/mkcpio.py
	@$(BUILD_STEP) $(LOGS)/initramfs-slopbox-find-race.log \
	    env SOURCE_DATE_EPOCH=$(SOURCE_DATE_EPOCH) PYTHON="$(PYTHON)" \
	    MKCPIO="$(SCRIPTS)/mkcpio.py" scripts/tests/slopbox-find-race-test.sh "$(BUILD)" $@

run-test-slopbox-find-race: $(SLOPBOX_FIND_RACE_INITRAMFS)
	@BUILD="$(BUILD)" KERNEL="$(KERNEL)" PYTHON="$(PYTHON)" \
	    INITRAMFS="$(SLOPBOX_FIND_RACE_INITRAMFS)" TIMEOUT="$(TIMEOUT)" \
	    LABEL="QEMU boot (slopbox find race)" BANNER="slopbox-find-race: PASS" \
	    FAIL_PATTERN="slopbox-find-race: FAIL" $(SCRIPTS)/run-qemu.sh test

slopbox-test: $(SLOPBOX_AUDIT) $(SLOPBOX_GUARD_TEST_AUDIT) $(SLOPBOX_PS_RACE_TEST_AUDIT) \
              $(SLOPBOX_FIND_RACE_TEST_AUDIT)
	@BUILD="$(BUILD)" PYTHON="$(PYTHON)" HOSTCAPS="$(CURDIR)/$(SCRIPTS)/hostcaps.py" \
	    scripts/tests/slopbox-test.sh

# Header dependencies generated by -MMD.
-include $(SLOPBOX_OBJS:.o=.d) $(SLOPBOX_GUARD_TEST_OBJ:.o=.d) \
    $(SLOPBOX_PS_RACE_TEST_OBJ:.o=.d) $(SLOPBOX_FIND_RACE_TEST_OBJ:.o=.d) \
    $(SLOPBOX_UBSAN_OBJS:.o=.d)
