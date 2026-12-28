# Rules of slopuser, read by the top Makefile after every vars.mk. The images with the console login are
# in login-images/ (D-282).

.PHONY: slopuser slopuser-test slopuser-test-run getty login login-verify passwd \
    passwd-test slopuser-auth-test slopuser-ubsan slopuser-test-ubsan login-ubsan \
    login-verify-ubsan passwd-ubsan passwd-test-ubsan slopuser-test-ubsan-run \
    passwd-test-ubsan-run slopuser-auth-test-run passwd-test-run

ALL_TARGETS += $(SLOPUSER_AUDIT) $(SLOPUSER_TEST_AUDIT) $(GETTY_AUDIT) $(LOGIN_AUDIT) \
    $(PASSWD_AUDIT) $(PASSWD_TEST_AUDIT) $(SLOPUSER_AUTH_TEST_AUDIT) $(LOGIN_VERIFY_AUDIT)
CHECK_TARGETS += slopuser-test-run slopuser-test-ubsan-run slopuser-auth-test-run \
    passwd-test-run passwd-test-ubsan-run

$(ACCOUNT_TOOL_AUDITS): $(NO_TEST_HOOKS)

$(OBJ)/slopuser/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopuser -Islopauth/include -I$(SLOPCRYPTO_INCLUDE) -Isloplogd/include \
	    -c -o $@ $<

$(SLOPUSER): $(SLOPUSER_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPUSER_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPUSER_AUDIT): $(SLOPUSER)
	@$(BUILD_STEP) $(LOGS)/audit-slopuser.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(SLOPUSER).map $(SLOPUSER)
	$(no_test_hooks)
	@touch $@
	@echo "slopuser: audited"

$(OBJ)/slopuser-test/slopauth/%.o: slopauth/src/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-test-slopauth-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPUSER_TEST=1 -Islopauth/include -I$(SLOPCRYPTO_INCLUDE) -Isloplogd/include \
	    -c -o $@ $<

$(OBJ)/slopuser-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPUSER_TEST=1 -Islopuser -Islopauth/include -I$(SLOPCRYPTO_INCLUDE) \
	    -Isloplogd/include \
	    -c -o $@ $<

$(SLOPUSER_TEST): $(SLOPUSER_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPUSER_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(SLOPUSER_TEST_AUDIT): $(SLOPUSER_TEST)
	@$(BUILD_STEP) $(LOGS)/audit-slopuser-test.log \
	    $(PYTHON) $(ELF_AUDIT) --map $(SLOPUSER_TEST).map $(SLOPUSER_TEST)
	@touch $@
	@echo "slopuser-test: audited"

slopuser: $(SLOPUSER_AUDIT)

slopuser-test: $(SLOPUSER_TEST_AUDIT)

slopuser-test-run: slopuser-test $(SLOPUSER_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/slopuser-test.sh

# Stage 6 #5b: getty, login, the setuid passwd tool and their tests.

$(GETTY): $(GETTY_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-getty.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(GETTY_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGIN): $(LOGIN_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(LOGIN_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(LOGIN_VERIFY): $(LOGIN_VERIFY_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) \
                 $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-verify.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(PASSWD): $(PASSWD_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_OBJS) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(OBJ)/passwd-test/slopauth/%.o: slopauth/src/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-passwd-test-slopauth-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPPASSWD_TEST=1 -Islopauth/include -I$(SLOPCRYPTO_INCLUDE) -Isloplogd/include \
	    -c -o $@ $<

$(OBJ)/passwd-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-passwd-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -DSLOPPASSWD_TEST=1 -Islopuser -Islopauth/include -Islopauth/src \
	    -I$(SLOPCRYPTO_INCLUDE) -Isloplogd/include -I$(SLOPUSER_USERDB_INCLUDE) -c -o $@ $<

$(PASSWD_TEST): $(PASSWD_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(PASSWD_TEST_OBJS) $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(OBJ)/tests/slopuser/%.o: tests/slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-slopuser-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) -Islopuser -Islopauth/include -Islopauth/src -c -o $@ $<

$(SLOPUSER_AUTH_TEST): $(SLOPUSER_AUTH_TEST_OBJ) $(LOGIN_REQUEST_OBJ) $(SLOPAUTH_LIB) \
                        $(SLOPCRYPTO_LIB) $(SLOPLIBC_START) $(SLOPLIBC_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-auth-test.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ \
	    $(SLOPUSER_AUTH_TEST_OBJ) $(LOGIN_REQUEST_OBJ) $(SLOPAUTH_LIB) $(SLOPCRYPTO_LIB) \
	    $(SLOPLIBC_START) $(SLOPLIBC_LIB)

$(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) $(PASSWD_TEST_AUDIT) \
$(SLOPUSER_AUTH_TEST_AUDIT) $(LOGIN_VERIFY_AUDIT) $(SLOPUSER_UBSAN_AUDITS): \
    $(BUILD)/.audit-%: $(BIN)/% $(ELF_AUDIT)
	@$(BUILD_STEP) $(LOGS)/audit-$*.log \
	    $(PYTHON) $(ELF_AUDIT) --map $<.map $<
	$(no_test_hooks)
	@touch $@
	@echo "$*: audited"

getty: $(GETTY_AUDIT)
login: $(LOGIN_AUDIT)
login-verify: $(LOGIN_VERIFY_AUDIT)
passwd: $(PASSWD_AUDIT)
passwd-test: $(PASSWD_TEST_AUDIT)
slopuser-auth-test: $(SLOPUSER_AUTH_TEST_AUDIT)

# The wipe check (D-082) disassembles the tools that handle passwords.
slopuser-auth-test-run: $(SLOPUSER_AUTH_TEST_AUDIT) $(GETTY_AUDIT) $(LOGIN_AUDIT) $(PASSWD_AUDIT) \
                        $(SLOPUSER_AUDIT) $(LOGIN_UBSAN_AUDIT) $(PASSWD_UBSAN_AUDIT) \
                        $(SLOPUSER_UBSAN_AUDIT) $(SLOPUSER_TEST_AUDIT) \
                        $(PASSWD_TEST_AUDIT) $(SLOPUSER_TEST_UBSAN_AUDIT) \
                        $(PASSWD_TEST_UBSAN_AUDIT) $(LOGIN_VERIFY_AUDIT) \
                        $(LOGIN_VERIFY_UBSAN_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/slopuser-auth-test.sh

passwd-test-run: $(PASSWD_TEST_AUDIT) $(PASSWD_AUDIT) $(SLOPUSER_AUTH_TEST_AUDIT)
	@BUILD="$(BUILD)" scripts/tests/passwd-test.sh

$(OBJ)/ubsan/slopuser/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopuser-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -Islopuser -Islopauth/include -I$(SLOPCRYPTO_INCLUDE) \
	    -Isloplogd/include -c -o $@ $<

$(OBJ)/ubsan/slopuser-test/slopauth/%.o: slopauth/src/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopuser-test-slopauth-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPUSER_TEST=1 -Islopauth/include -I$(SLOPCRYPTO_INCLUDE) \
	    -Isloplogd/include \
	    -c -o $@ $<

$(OBJ)/ubsan/slopuser-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-slopuser-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPUSER_TEST=1 -Islopuser -Islopauth/include \
	    -I$(SLOPCRYPTO_INCLUDE) -Isloplogd/include -c -o $@ $<

$(OBJ)/ubsan/passwd-test/slopauth/%.o: slopauth/src/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-passwd-test-slopauth-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPPASSWD_TEST=1 -Islopauth/include -I$(SLOPCRYPTO_INCLUDE) \
	    -Isloplogd/include \
	    -c -o $@ $<

$(OBJ)/ubsan/passwd-test/%.o: slopuser/%.c
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/compile-ubsan-passwd-test-$(notdir $@).log \
	    $(CC) $(CFLAGS) $(UBSAN_FLAGS) -DSLOPPASSWD_TEST=1 -Islopuser -Islopauth/include \
	    -Islopauth/src \
	    -I$(SLOPCRYPTO_INCLUDE) -Isloplogd/include -I$(SLOPUSER_USERDB_INCLUDE) -c -o $@ $<

$(SLOPUSER_UBSAN): $(SLOPUSER_UBSAN_OBJS) $(SLOPAUTH_UBSAN_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
                   $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(SLOPUSER_TEST_UBSAN): $(SLOPUSER_TEST_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) \
                        $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-slopuser-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(LOGIN_UBSAN): $(LOGIN_UBSAN_OBJS) $(SLOPAUTH_UBSAN_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
                $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(LOGIN_VERIFY_UBSAN): $(LOGIN_VERIFY_UBSAN_OBJS) $(SLOPAUTH_UBSAN_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
                       $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-login-verify-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(PASSWD_UBSAN): $(PASSWD_UBSAN_OBJS) $(SLOPAUTH_UBSAN_LIB) $(SLOPCRYPTO_UBSAN_LIB) \
                 $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

$(PASSWD_TEST_UBSAN): $(PASSWD_TEST_UBSAN_OBJS) $(SLOPCRYPTO_UBSAN_LIB) \
                      $(SLOPLIBC_UBSAN_START) $(SLOPLIBC_UBSAN_LIB)
	@mkdir -p $(dir $@)
	@$(BUILD_STEP) $(LOGS)/link-passwd-test-ubsan.log \
	    $(CC) $(LDFLAGS) -Wl,-Map=$@.map -o $@ $^

slopuser-ubsan: $(SLOPUSER_UBSAN_AUDIT)
slopuser-test-ubsan: $(SLOPUSER_TEST_UBSAN_AUDIT)
login-ubsan: $(LOGIN_UBSAN_AUDIT)
login-verify-ubsan: $(LOGIN_VERIFY_UBSAN_AUDIT)
passwd-ubsan: $(PASSWD_UBSAN_AUDIT)
passwd-test-ubsan: $(PASSWD_TEST_UBSAN_AUDIT)

slopuser-test-ubsan-run: $(SLOPUSER_UBSAN_AUDIT) $(SLOPUSER_TEST_UBSAN_AUDIT)
	@BUILD="$(BUILD)" PROD="$(SLOPUSER_UBSAN)" \
	    SLOPUSER_TEST_BIN="$(SLOPUSER_TEST_UBSAN)" scripts/tests/slopuser-test.sh

passwd-test-ubsan-run: $(PASSWD_UBSAN_AUDIT) $(PASSWD_TEST_UBSAN_AUDIT) \
                       $(SLOPUSER_AUTH_TEST_AUDIT)
	@BUILD="$(BUILD)" PROD="$(PASSWD_UBSAN)" \
	    PASSWD_TEST_BIN="$(PASSWD_TEST_UBSAN)" scripts/tests/passwd-test.sh

# Header dependencies generated by -MMD.
-include $(SLOPUSER_OBJS:.o=.d) $(SLOPUSER_TEST_OBJS:.o=.d) $(GETTY_OBJS:.o=.d) \
    $(LOGIN_OBJS:.o=.d) $(LOGIN_VERIFY_OBJS:.o=.d) $(LOGIN_VERIFY_UBSAN_OBJS:.o=.d) \
    $(PASSWD_OBJS:.o=.d) $(PASSWD_TEST_OBJS:.o=.d) \
    $(SLOPUSER_AUTH_TEST_OBJ:.o=.d) $(SLOPUSER_UBSAN_OBJS:.o=.d) \
    $(SLOPUSER_TEST_UBSAN_OBJS:.o=.d) $(LOGIN_UBSAN_OBJS:.o=.d) $(PASSWD_UBSAN_OBJS:.o=.d) \
    $(PASSWD_TEST_UBSAN_OBJS:.o=.d)
