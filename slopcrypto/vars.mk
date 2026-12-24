# Variables of slopcrypto. The top Makefile reads every vars.mk before any rules.mk.

# Stage 6 #5a: the first slopcrypto increment (SHA-256, HMAC, PBKDF2, getrandom).
SLOPCRYPTO_OBJS := $(OBJ)/slopcrypto/src/constant.o $(OBJ)/slopcrypto/src/hmac.o \
                   $(OBJ)/slopcrypto/src/pbkdf2.o $(OBJ)/slopcrypto/src/random.o \
                   $(OBJ)/slopcrypto/src/sha256.o $(OBJ)/slopcrypto/src/sha512.o \
                   $(OBJ)/slopcrypto/src/fe25519.o $(OBJ)/slopcrypto/src/ge25519.o \
                   $(OBJ)/slopcrypto/src/sc25519.o $(OBJ)/slopcrypto/src/ed25519.o \
                   $(OBJ)/slopcrypto/src/hkdf.o $(OBJ)/slopcrypto/src/chacha20.o \
                   $(OBJ)/slopcrypto/src/poly1305.o $(OBJ)/slopcrypto/src/chacha20poly1305.o \
                   $(OBJ)/slopcrypto/src/aes128.o $(OBJ)/slopcrypto/src/aes128gcm.o \
                   $(OBJ)/slopcrypto/src/x25519.o $(OBJ)/slopcrypto/src/bignum.o \
                   $(OBJ)/slopcrypto/src/ecp.o $(OBJ)/slopcrypto/src/p256.o \
                   $(OBJ)/slopcrypto/src/ecdsa.o $(OBJ)/slopcrypto/src/rsa.o
SLOPCRYPTO_LIB := $(LIBDIR)/libslopcrypto.a
# The Rust declarations of the functions, which sloptls and spam use (D-263).
SLOPCRYPTO_RLIB := $(LIBDIR)/libslopcrypto.rlib
# rsa.c with the test-only entry (D-110), which sloptls-trace links too.
SLOPCRYPTO_RSA_TEST_ENTRY := $(OBJ)/tests/slopcrypto/rsa-test-entry.o
SLOPCRYPTO_TEST := $(BIN)/slopcrypto-test
SLOPCRYPTO_TEST_OBJ := $(OBJ)/tests/slopcrypto/slopcrypto-test.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-ed25519.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls-hash.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls-chacha.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls-aes.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls-cross.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-tls-x25519.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-pubkey.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-pubkey-bignum.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-pubkey-ec.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-pubkey-ecdsa.o \
                       $(OBJ)/tests/slopcrypto/slopcrypto-test-pubkey-rsa.o \
                       $(SLOPCRYPTO_RSA_TEST_ENTRY)
SLOPCRYPTO_TEST_AUDIT := $(BUILD)/.audit-slopcrypto-test
SLOPCRYPTO_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPCRYPTO_OBJS))
SLOPCRYPTO_UBSAN_LIB := $(LIBDIR)/libslopcrypto-ubsan.a
SLOPCRYPTO_TEST_UBSAN := $(BIN)/slopcrypto-test-ubsan
SLOPCRYPTO_TEST_UBSAN_OBJ := $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-ed25519.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls-hash.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls-chacha.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls-aes.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls-cross.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-tls-x25519.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-pubkey.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-pubkey-bignum.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-pubkey-ec.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-pubkey-ecdsa.o \
                             $(OBJ)/ubsan/tests/slopcrypto/slopcrypto-test-pubkey-rsa.o \
                             $(OBJ)/ubsan/tests/slopcrypto/rsa-test-entry.o
SLOPCRYPTO_TEST_UBSAN_AUDIT := $(BUILD)/.audit-slopcrypto-test-ubsan
